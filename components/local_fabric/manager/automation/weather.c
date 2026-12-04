#include "weather.h"
#include <inttypes.h>
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "nvs.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define REFRESH_MS (10 * 60 * 1000)
#define MAX_AGE (2 * 60 * 60)
const char *const weather_keys[] = {"temperature_c", "humidity_percent", "us_aqi"};
struct weather_service {
    weather_snapshot_t cache;
    portMUX_TYPE lock;
    uint32_t generation;
    SemaphoreHandle_t settings_lock, done;
    TaskHandle_t worker;
    void (*changed)(void *);
    void *ctx;
    bool stop;
};
bool weather_fresh(const weather_reading_t *r, time_t now)
{
    return r->observed > 0 && r->observed <= now + 600 && now - r->observed < MAX_AGE;
}
void weather_snapshot(weather_t w, weather_snapshot_t *out)
{
    portENTER_CRITICAL(&w->lock);
    *out = w->cache;
    portEXIT_CRITICAL(&w->lock);
}
static bool valid(const fabric_automation_weather_location_t *loc)
{
    return loc && loc->name[0] && memchr(loc->name, 0, sizeof(loc->name)) && fabs(loc->latitude) <= 90 &&
        fabs(loc->longitude) <= 180;
}
esp_err_t weather_set_location(weather_t w, const fabric_automation_weather_location_t *loc)
{
    if (loc && !valid(loc)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!w) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(w->settings_lock, portMAX_DELAY);
    const fabric_automation_weather_location_t *current = &w->cache.location; // Only settings writers modify this field.
    if ((!loc && !current->name[0]) ||
        (loc && !strcmp(loc->name, current->name) && loc->latitude == current->latitude &&
         loc->longitude == current->longitude)) {
        xSemaphoreGive(w->settings_lock);
        return ESP_OK;
    }
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("weather", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = loc ? nvs_set_blob(nvs, "location", loc, sizeof(*loc)) : nvs_erase_key(nvs, "location");
        if (!loc && err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;
        }
        if (err == ESP_OK) {
            err = nvs_commit(nvs);
        }
        nvs_close(nvs);
    }
    if (err == ESP_OK) {
        portENTER_CRITICAL(&w->lock);
        bool moved = !loc || !w->cache.location.name[0] || w->cache.location.latitude != loc->latitude ||
            w->cache.location.longitude != loc->longitude;
        w->cache.location = loc ? *loc : (fabric_automation_weather_location_t){0};
        if (moved) {
            ++w->generation;
            for (uint32_t i = 0; i < WEATHER_COUNT; i++) {
                w->cache.readings[i].observed = 0;
                w->cache.readings[i].baseline_id++;
            }
        }
        portEXIT_CRITICAL(&w->lock);
        if (moved) {
            xTaskNotifyGive(w->worker);
        }
    }
    xSemaphoreGive(w->settings_lock);
    if (err == ESP_OK) {
        w->changed(w->ctx);
    }
    return err;
}
// Only current fields are requested; never buffer a forecast or an unbounded error page.
static cJSON *fetch(const char *url)
{
    esp_http_client_config_t cfg = {
        .url = url, .crt_bundle_attach = esp_crt_bundle_attach, .timeout_ms = 8000, .disable_auto_redirect = true};
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    if (!http) {
        return NULL;
    }
    char buf[2048];
    cJSON *doc = NULL;
    if (esp_http_client_open(http, 0) == ESP_OK && esp_http_client_fetch_headers(http) >= 0 &&
        esp_http_client_get_status_code(http) == 200) {
        int n = esp_http_client_read_response(http, buf, sizeof(buf) - 1);
        if (n > 0 && n < sizeof(buf) - 1 && esp_http_client_is_complete_data_received(http)) {
            buf[n] = 0;
            doc = cJSON_Parse(buf);
        }
    }
    if (!doc) {
        ESP_LOGW("weather", "HTTP %d, length %" PRId64, esp_http_client_get_status_code(http),
                 esp_http_client_get_content_length(http));
    }
    esp_http_client_cleanup(http);
    return doc;
}
static void refresh(weather_t w, const fabric_automation_weather_location_t *loc, uint32_t gen, bool air)
{
    const char *const keys[] = {"temperature_2m", "relative_humidity_2m", "us_aqi"};
    char url[256];
    snprintf(url, sizeof(url), "https://%s?latitude=%.4f&longitude=%.4f&timeformat=unixtime&current=%s",
             air ? "air-quality-api.open-meteo.com/v1/air-quality" : "api.open-meteo.com/v1/forecast", loc->latitude,
             loc->longitude, air ? keys[WEATHER_AQI] : "temperature_2m,relative_humidity_2m");
    cJSON *doc = fetch(url);
    const cJSON *current = cJSON_GetObjectItemCaseSensitive(doc, "current");
    double timestamp = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(current, "time"));
    time_t now = time(NULL);
    // Keep the provider timestamp even before SNTP. Once wall time is valid, reject future outliers.
    if (timestamp > 0 && timestamp < 4102444800.0 && (now < 1577836800 || timestamp <= now + 600)) {
        for (uint32_t i = air ? WEATHER_AQI : WEATHER_TEMPERATURE; i < (air ? WEATHER_COUNT : WEATHER_AQI); i++) {
            double v = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(current, keys[i]));
            if (!isfinite(v)) {
                continue;
            }
            portENTER_CRITICAL(&w->lock);
            weather_reading_t *r = &w->cache.readings[i];
            if (gen == w->generation && timestamp >= r->observed) {
                if (!weather_fresh(r, now) || timestamp - r->observed >= MAX_AGE) {
                    r->baseline_id++;
                }
                r->value = v;
                r->observed = (time_t)timestamp;
            }
            portEXIT_CRITICAL(&w->lock);
        }
    } else {
        ESP_LOGW("weather", "%s observation unavailable", air ? "AQI" : "Weather");
    }
    cJSON_Delete(doc);
}
static void poll_weather(void *ctx)
{
    weather_t w = ctx;
    for (;;) {
        portENTER_CRITICAL(&w->lock);
        fabric_automation_weather_location_t loc = w->cache.location;
        uint32_t gen = w->generation;
        bool stop = w->stop;
        portEXIT_CRITICAL(&w->lock);
        if (stop) {
            break;
        }
        if (loc.name[0]) {
            refresh(w, &loc, gen, false);
            refresh(w, &loc, gen, true);
            w->changed(w->ctx);
        }
        ulTaskNotifyTake(pdTRUE, loc.name[0] ? pdMS_TO_TICKS(REFRESH_MS) : portMAX_DELAY);
    }
    xSemaphoreGive(w->done);
    vTaskDelete(NULL);
}
esp_err_t weather_start(void (*changed)(void *), void *ctx, weather_t *out)
{
    fabric_automation_weather_location_t loc = {0};
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("weather", NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        size_t n = sizeof(loc);
        err = nvs_get_blob(nvs, "location", &loc, &n);
        nvs_close(nvs);
        if (err == ESP_OK && (n != sizeof(loc) || !valid(&loc))) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        return err;
    }
    weather_t w = calloc(1, sizeof(*w));
    if (!w) {
        return ESP_ERR_NO_MEM;
    }
    w->changed = changed;
    w->ctx = ctx;
    portMUX_INITIALIZE(&w->lock);
    if (err == ESP_OK) {
        w->cache.location = loc;
    }
    w->done = xSemaphoreCreateBinary();
    w->settings_lock = xSemaphoreCreateMutex();
    *out = w; // The worker can notify its owner as soon as it starts.
    if (!w->done || !w->settings_lock || xTaskCreate(poll_weather, "weather", 8192, w, 3, &w->worker) != pdPASS) {
        if (w->settings_lock) {
            vSemaphoreDelete(w->settings_lock);
        }
        if (w->done) {
            vSemaphoreDelete(w->done);
        }
        free(w);
        *out = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
void weather_stop(weather_t w)
{
    if (!w) {
        return;
    }
    portENTER_CRITICAL(&w->lock);
    w->stop = true;
    portEXIT_CRITICAL(&w->lock);
    xTaskNotifyGive(w->worker);
    xSemaphoreTake(w->done, portMAX_DELAY);
    vSemaphoreDelete(w->done);
    vSemaphoreDelete(w->settings_lock);
    free(w);
}
char *weather_json(weather_t w)
{
    weather_snapshot_t s;
    weather_snapshot(w, &s);
    cJSON *root = cJSON_CreateObject();
    bool ok = root != NULL;
    if (ok && s.location.name[0]) {
        cJSON *loc = cJSON_AddObjectToObject(root, "location");
        ok = loc && cJSON_AddStringToObject(loc, "name", s.location.name) &&
            cJSON_AddNumberToObject(loc, "latitude", s.location.latitude) &&
            cJSON_AddNumberToObject(loc, "longitude", s.location.longitude);
    }
    for (uint32_t i = 0; ok && i < WEATHER_COUNT; i++) {
        if (!s.readings[i].observed) {
            continue;
        }
        cJSON *v = cJSON_AddObjectToObject(root, weather_keys[i]);
        ok = v && cJSON_AddNumberToObject(v, "value", s.readings[i].value) &&
            cJSON_AddNumberToObject(v, "observed", s.readings[i].observed);
    }
    char *json = ok ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(root);
    return json;
}
