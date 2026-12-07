#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_idf_version.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "fabric_http.h"
#include "web_routes.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"

static fabric_handle_t fabric;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
typedef struct {
    enum { IDLE, PENDING, FINISHED } phase;
    esp_err_t result;

} operation_t;
static operation_t membership, control;

static const char *state(operation_t op)
{
    return op.phase == IDLE ? "idle" : op.phase == PENDING ? "pending" : esp_err_to_name(op.result);
}

char *http_status_json(void)
{
    char *body = NULL;
    portENTER_CRITICAL(&lock);
    operation_t m = membership, c = control;
    portEXIT_CRITICAL(&lock);
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    char build_id[13];
    esp_app_get_elf_sha256(build_id, sizeof(build_id));
    const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const uint32_t external = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    if (asprintf(&body,
                 "{\"uptime_s\":%" PRId64 ",\"free_internal_bytes\":%zu,\"total_internal_bytes\":%zu,"
                 "\"min_free_internal_bytes\":%zu,\"free_psram_bytes\":%zu,\"total_psram_bytes\":%zu,"
                 "\"target\":\"%s\",\"cores\":%u,\"revision\":%u,\"sdk\":\"%d.%d.%d\","
                 "\"build_id\":\"%s\",\"membership\":\"%s\",\"control\":\"%s\"}",
                 (esp_timer_get_time() / 1000000), heap_caps_get_free_size(internal),
                 heap_caps_get_total_size(internal), heap_caps_get_minimum_free_size(internal),
                 heap_caps_get_free_size(external), heap_caps_get_total_size(external), CONFIG_IDF_TARGET, chip.cores,
                 chip.revision, ESP_IDF_VERSION_MAJOR, ESP_IDF_VERSION_MINOR, ESP_IDF_VERSION_PATCH, build_id, state(m),
                 state(c)) < 0) {
        return NULL;
    }
    return body;
}

static void completed(void *ctx, esp_err_t error)
{
    operation_t *op = ctx;
    portENTER_CRITICAL(&lock);
    op->phase = FINISHED;
    op->result = error;
    portEXIT_CRITICAL(&lock);
    fabric_http_status_changed();
}

static void commissioned(void *ctx, esp_err_t error, uint64_t matter_node_id)
{
    (void)matter_node_id;
    completed(ctx, error);
}

static uint32_t number(const cJSON *obj, const char *name, uint32_t max, bool *valid)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, name);
    if (!cJSON_IsNumber(v) || !(v->valuedouble >= 0 && v->valuedouble <= max) ||
        v->valuedouble != trunc(v->valuedouble)) {
        *valid = false;
        return 0;
    }
    return (uint32_t)v->valuedouble;
}

esp_err_t http_submit_control(const char *route, const cJSON *obj)
{
    if (!strcmp(route, "/cancel")) {
        return fabric_matter_commissioning_cancel(fabric);
    }
    operation_t *op = strcmp(route, "/invoke") == 0 ? &control : &membership;
    portENTER_CRITICAL(&lock);
    bool busy = op->phase == PENDING;
    if (!busy) {
        op->phase = PENDING;
    }
    portEXIT_CRITICAL(&lock);
    if (busy) {
        return ESP_ERR_INVALID_STATE;
    }
    fabric_http_status_changed();
    esp_err_t err = ESP_ERR_INVALID_ARG;
    bool valid = true;
    if (!strcmp(route, "/commission")) {
        const char *code = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, "code"));
        if (code) {
            err = fabric_matter_commissioning_start(fabric, code, commissioned, op);
        }
    } else if (!strcmp(route, "/remove")) {
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, "matter_node_id"));
        if (id && !strncmp(id, "0x", 2)) {
            size_t digits = strspn(id + 2, "0123456789abcdefABCDEF");
            if (digits && digits <= 16 && !id[2 + digits]) {
                err = fabric_matter_node_remove(fabric, strtoull(id + 2, NULL, 16), completed, op);
            }
        }
    } else if (op == &control) {
        uint32_t id = number(obj, "device_id", UINT32_MAX, &valid);
        uint16_t ep = number(obj, "endpoint_id", UINT16_MAX, &valid);
        const char *cluster = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, "cluster"));
        const char *action = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, "action"));
        cJSON *args = cJSON_GetObjectItemCaseSensitive(obj, "arguments");
        if (valid && cluster && action && cJSON_IsObject(args)) {
            char *payload = cJSON_PrintUnformatted(args);
            err = payload ? fabric_device_action_invoke(fabric, id, ep, cluster, action, payload, completed, op)
                          : ESP_ERR_NO_MEM;
            cJSON_free(payload);
        }
    }
    if (err != ESP_OK) {
        completed(op, err);
        return err;
    }
    return ESP_OK;
}

esp_err_t fabric_http_start(fabric_handle_t handle, fabric_automation_handle_t automation)
{
    fabric = handle;
    ESP_RETURN_ON_ERROR(fabric_http_access_init(), "http", "load board access token");
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 16384;
    config.max_uri_handlers = 9;
    config.lru_purge_enable = true;
    config.max_open_sockets = 10;
    config.uri_match_fn = httpd_uri_match_wildcard;
    httpd_handle_t server;
    ESP_RETURN_ON_ERROR(httpd_start(&server, &config), "http", "start");
    esp_err_t err = fabric_http_web_start(server, automation != NULL);
    if (err == ESP_OK) {
        err = fabric_http_settings_start(server);
    }
    if (err == ESP_OK) {
        err = fabric_http_mcp_start(server, fabric, automation);
    }
    if (err != ESP_OK) {
        httpd_stop(server);
        return err;
    }
    return ESP_OK;
}
