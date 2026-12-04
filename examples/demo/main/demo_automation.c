#include "demo_automation.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

ESP_EVENT_DEFINE_BASE(DEMO_NOTE);
static void log_note(void *ctx, esp_event_base_t base, int32_t id, void *data)
{
    ESP_LOGI("demo.note", "%s", (const char *)data);
}
static esp_err_t enqueue_note(void *ctx, const char *args)
{
    // The event loop copies the payload. A full queue fails the rule step immediately.
    return esp_event_post(DEMO_NOTE, 0, args, strlen(args) + 1, 0);
}
esp_err_t demo_start_automation(fabric_handle_t fabric, fabric_automation_handle_t *out)
{
    static const fabric_automation_arg_t fields[] = {{"text", FABRIC_AUTOMATION_ARG_STRING}};
    static const fabric_automation_hook_t hooks[] = {{.name = "demo.enqueue_note",
                                                     .description = "Queue a text note for the board console.",
                                                     .arguments = fields,
                                                     .argument_count = 1,
                                                     .try_enqueue = enqueue_note}};
    esp_err_t err = esp_event_handler_register(DEMO_NOTE, 0, log_note, NULL);
    if (err != ESP_OK) {
        return err;
    }
    err = fabric_automation_init(fabric, hooks, 1, out);
    if (err != ESP_OK) {
        esp_event_handler_unregister(DEMO_NOTE, 0, log_note);
        return err;
    }
    if (setenv("TZ", CONFIG_DEMO_TIMEZONE, 1) != 0) {
        err = ESP_ERR_NO_MEM;
    } else {
        tzset();
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_DEMO_NTP_SERVER);
        config.wait_for_sync = false;
        err = esp_netif_sntp_init(&config);
    }
    if (err != ESP_OK) {
        ESP_LOGW("demo", "Rule clock unavailable: %s", esp_err_to_name(err));
    }
    return ESP_OK;
}
