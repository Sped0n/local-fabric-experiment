#include "clock.h"
#include "engine.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include <stdlib.h>
#include <time.h>

static void time_synced(void *service, esp_event_base_t base, int32_t id, void *event)
{
    fabric_automation_clock_synchronized(service);
    ESP_LOGI("automation", "Rule clock synchronized");
}
esp_err_t automation_clock_start(fabric_automation_t service, const char *timezone, const char *server)
{
    if (!service || !timezone || !server)
        return ESP_ERR_INVALID_ARG;
    if (setenv("TZ", timezone, 1) != 0)
        return ESP_ERR_NO_MEM;
    tzset();
    esp_err_t err = esp_event_handler_register(NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, time_synced, service);
    if (err != ESP_OK)
        return err;
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(server);
    config.wait_for_sync = false; // Non-clock rules never wait for the network clock.
    err = esp_netif_sntp_init(&config);
    if (err != ESP_OK)
        esp_event_handler_unregister(NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, time_synced);
    return err;
}
void automation_clock_stop(void)
{
    esp_netif_sntp_deinit();
    esp_event_handler_unregister(NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, time_synced);
}
