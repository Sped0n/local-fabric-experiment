// Emulator-only: measure authenticated requests against the real MCP handler and a TLV-populated manager.
#include "mcp_heap.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "fabric_http.h"
#include <assert.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static _Atomic(TaskHandle_t) measured_task;
static _Atomic(uint32_t) calls, requested;

// The IDF hook can run in an ISR. Never allocate, lock, or log here.
void esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps)
{
    TaskHandle_t task = atomic_load_explicit(&measured_task, memory_order_relaxed);
    if (task && !xPortInIsrContext() && task == xTaskGetCurrentTaskHandle()) {
        atomic_fetch_add_explicit(&calls, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&requested, size, memory_order_relaxed);
    }
}

static char response[12288];
static size_t length;
static esp_err_t received(esp_http_client_event_t *event)
{
    if (event->event_id == HTTP_EVENT_ON_DATA) {
        assert(length + event->data_len < sizeof(response));
        memcpy(response + length, event->data, event->data_len);
        length += event->data_len;
    }
    return ESP_OK;
}
static void measure(esp_http_client_handle_t client, const char *uri)
{
    char body[460];
    int size =
        snprintf(body, sizeof(body),
                 "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"resources/read\",\"params\":{\"uri\":\"%s\","
                 "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/"
                 "clientInfo\":{\"name\":\"heap\",\"version\":\"1\"},"
                 "\"io.modelcontextprotocol/clientCapabilities\":{}}}}",
                 uri);
    assert(size > 0 && size < sizeof(body));
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Mcp-Name", uri));
    ESP_ERROR_CHECK(esp_http_client_set_post_field(client, body, size));
    // Warm the persistent connection first. Validate the complete nested JSON outside the measured interval.
    uint32_t sum_calls = 0, sum_bytes = 0, hash = 0;
    size_t peak = 0, internal_peak = 0;
    int64_t sum_us = 0;
    for (uint32_t i = 0; i <= 8; ++i) {
        length = 0;
        uint32_t start_calls = calls, start_bytes = requested;
        ESP_ERROR_CHECK(heap_caps_monitor_local_minimum_free_size_start());
        const size_t start = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        const uint32_t internal_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
        const size_t internal = heap_caps_get_free_size(internal_caps);
        const int64_t begin = esp_timer_get_time();
        ESP_ERROR_CHECK(esp_http_client_perform(client));
        int64_t us = esp_timer_get_time() - begin;
        size_t low = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
        size_t internal_low = heap_caps_get_minimum_free_size(internal_caps);
        ESP_ERROR_CHECK(heap_caps_monitor_local_minimum_free_size_stop());
        assert(esp_http_client_get_status_code(client) == 200);
        response[length] = 0;
        cJSON *msg = cJSON_ParseWithOpts(response, NULL, true);
        const cJSON *result = cJSON_GetObjectItem(msg, "result");
        const cJSON *item = cJSON_GetArrayItem(cJSON_GetObjectItem(result, "contents"), 0);
        const char *text = cJSON_GetStringValue(cJSON_GetObjectItem(item, "text"));
        assert(text && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(item, "uri")), uri));
        cJSON *payload = cJSON_ParseWithOpts(text, NULL, true);
        assert(payload);
        uint32_t fingerprint = 2166136261u;
        for (const uint8_t *p = (const uint8_t *)text; *p; ++p) {
            fingerprint = (fingerprint ^ *p) * 16777619u;
        }
        cJSON_Delete(payload);
        cJSON_Delete(msg);
        if (i) {
            assert(fingerprint == hash);
            sum_calls += calls - start_calls;
            sum_bytes += requested - start_bytes;
            sum_us += us;
            if (start > low && start - low > peak) {
                peak = start - low;
            }
            if (internal > internal_low && internal - internal_low > internal_peak) {
                internal_peak = internal - internal_low;
            }
        }
        hash = fingerprint;
    }
    ESP_LOGI("heap", "%s: calls=%" PRIu32 " bytes=%" PRIu32 " peak_psram=%zu peak_internal=%zu time_us=%" PRId64 " payload_hash=%08" PRIx32, uri,
             sum_calls / 8, sum_bytes / 8, peak, internal_peak, (sum_us / 8), hash);
}
// Exercise the heap fallback for long request IDs and a tool reply with nested, escaped text.
static void check_tool_reply(esp_http_client_handle_t client, fabric_handle_t manager, uint32_t device)
{
    const char *name = "Office \"A\" \\ 光";
    ESP_ERROR_CHECK(fabric_device_identity_set(manager, device, name, "Office"));
    const char *id = "heap-check-0123456789abcdefghijklmnopqrstuvwxyz-0123456789abcdefghijklmnopqrstuvwxyz";
    char body[512];
    int size = snprintf(
        body, sizeof(body),
        "{\"jsonrpc\":\"2.0\",\"id\":\"%s\",\"method\":\"tools/call\",\"params\":{"
        "\"name\":\"device.get\",\"arguments\":{\"device_id\":%" PRIu32
        "},\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\","
        "\"io.modelcontextprotocol/clientInfo\":{\"name\":\"heap\",\"version\":\"1\"},\"io.modelcontextprotocol/"
        "clientCapabilities\":{}}}}",
        id, device);
    assert(size > 0 && size < sizeof(body));
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Mcp-Method", "tools/call"));
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Mcp-Name", "device.get"));
    ESP_ERROR_CHECK(esp_http_client_set_post_field(client, body, size));
    length = 0;
    ESP_ERROR_CHECK(esp_http_client_perform(client));
    assert(esp_http_client_get_status_code(client) == 200);
    response[length] = 0;
    cJSON *msg = cJSON_ParseWithOpts(response, NULL, true);
    assert(msg && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(msg, "id")), id));
    const cJSON *result = cJSON_GetObjectItem(msg, "result");
    assert(cJSON_IsFalse(cJSON_GetObjectItem(result, "isError")));
    const cJSON *item = cJSON_GetArrayItem(cJSON_GetObjectItem(result, "content"), 0);
    cJSON *detail = cJSON_ParseWithOpts(cJSON_GetStringValue(cJSON_GetObjectItem(item, "text")), NULL, true);
    assert(detail && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(detail, "name")), name));
    cJSON_Delete(detail);
    cJSON_Delete(msg);
}

static SemaphoreHandle_t finished;
static void changed(void *ctx, fabric_automation_view_t view)
{
    if (view == FABRIC_AUTOMATION_TRACES) {
        xSemaphoreGive(finished);
    }
}

static void measure_rule(fabric_handle_t manager, fabric_automation_handle_t automation, uint32_t device,
                         void (*report_pressure)(fabric_handle_t, int16_t))
{
    finished = xSemaphoreCreateBinary();
    assert(finished);
    fabric_automation_listener_set(automation, changed, NULL);
    char def[480], why[100];
    snprintf(def, sizeof(def),
             "{\"enabled\":true,\"when\":{\"device\":%" PRIu32
             ",\"endpoint\":1,\"cluster\":\"pressure_measurement\",\"property\":\"pressure_hpa\"},\"source\":\"if "
             "matter.get_property(%" PRIu32
             ",1,'thermostat','local_temperature_c') then automation.call('record',{}) end\"}",
             device, device);
    fabric_automation_rule_version_t v;
    ESP_ERROR_CHECK(fabric_automation_rule_create(automation, def, &v, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(100));
    measured_task = xTaskGetHandle("fabric_rules");
    assert(measured_task);
    uint32_t start_calls = calls, start_bytes = requested;
    size_t peak = 0;
    for (uint32_t i = 0; i < 8; i++) {
        ESP_ERROR_CHECK(heap_caps_monitor_local_minimum_free_size_start());
        size_t before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        report_pressure(manager, 1010 + (i % 2));
        assert(xSemaphoreTake(finished, pdMS_TO_TICKS(1500)));
        size_t low = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
        ESP_ERROR_CHECK(heap_caps_monitor_local_minimum_free_size_stop());
        if (before > low && before - low > peak) {
            peak = before - low;
        }
    }
    ESP_LOGI("heap", "report to hook: eval_calls=%" PRIu32 " eval_bytes=%" PRIu32 " peak_psram=%zu", (calls - start_calls) / 8,
             (requested - start_bytes) / 8, peak);
    measured_task = NULL;
    char *json = NULL;
    ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &json));
    cJSON *history = cJSON_Parse(json);
    fabric_json_free(json);
    const cJSON *rows = cJSON_GetObjectItem(history, "finished");
    for (uint32_t i = 0; i < 8; i++) {
        const cJSON *row = cJSON_GetArrayItem(rows, i);
        assert(row && cJSON_GetNumberValue(cJSON_GetObjectItem(row, "rule_id")) == v.id &&
               !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(row, "outcome")), "completed"));
    }
    cJSON_Delete(history);
    ESP_ERROR_CHECK(fabric_automation_rule_remove(automation, v));
    fabric_automation_listener_set(automation, NULL, NULL);
    vSemaphoreDelete(finished);
}
void mcp_heap_profile(fabric_handle_t manager, fabric_automation_handle_t automation, uint32_t device,
                      void (*report_pressure)(fabric_handle_t, int16_t))
{
    ESP_ERROR_CHECK(esp_netif_init());
    // This fixture only brings up loopback; no commissioning, Wi-Fi, or external peers.
    ESP_ERROR_CHECK(fabric_http_start(manager, automation));
    measured_task = xTaskGetHandle("httpd");
    assert(measured_task);
    esp_http_client_config_t config = {
        .url = "http://127.0.0.1/ui/mcp", .method = HTTP_METHOD_POST, .timeout_ms = 3000, .event_handler = received};
    esp_http_client_handle_t client = esp_http_client_init(&config);
    assert(client);
    char auth[FABRIC_HTTP_AUTHORIZATION_SIZE];
    fabric_http_authorization_copy(auth);
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Authorization", auth));
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Content-Type", "application/json"));
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "Mcp-Method", "resources/read"));
    ESP_ERROR_CHECK(esp_http_client_set_header(client, "MCP-Protocol-Version", "2026-07-28"));
    char property[120];
    snprintf(property, sizeof(property),
             "fabric://devices/%" PRIu32 "/endpoints/1/clusters/thermostat/properties/local_temperature_c", device);
    const char *uris[] = {"fabric://devices/metadata", "fabric://devices/state", property, "fabric://devices/activity",
                          "fabric://automation/rules"};
    for (uint32_t i = 0; i < sizeof(uris) / sizeof(*uris); i++) {
        measure(client, uris[i]);
    }
    check_tool_reply(client, manager, device);
    ESP_ERROR_CHECK(esp_http_client_cleanup(client));
    measure_rule(manager, automation, device, report_pressure);
    // NVS keeps the full rule definition. How much PSRAM remains occupied while rules are disabled?
    char rule[1700] =
        "{\"enabled\":false,\"when\":[{\"name\":\"clock\",\"clock\":\"minute\"}],\"source\":\"return nil --";
    size_t prefix = strlen(rule);
    memset(rule + prefix, 'x', 1500);
    strcpy(rule + prefix + 1500, "\"}");
    fabric_automation_rule_version_t versions[8];
    char why[100];
    vTaskDelay(pdMS_TO_TICKS(100));
    size_t before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    for (size_t i = 0; i < 8; ++i) {
        ESP_ERROR_CHECK(fabric_automation_rule_create(automation, rule, &versions[i], why, sizeof(why)));
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_LOGI("heap", "8 disabled rules: retained PSRAM %" PRId64 " B",
             (int64_t)before - heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    for (size_t i = 0; i < 8; ++i) {
        ESP_ERROR_CHECK(fabric_automation_rule_remove(automation, versions[i]));
    }
    assert(calls > 0);
    ESP_LOGI("heap", "PASS: MCP heap profile");
    for (;;) {
        vTaskDelay(portMAX_DELAY); // Server callbacks still refer to the fixture on app_main's stack.
    }
}
