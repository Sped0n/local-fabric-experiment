#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

typedef enum { WEATHER_TEMPERATURE, WEATHER_HUMIDITY, WEATHER_AQI, WEATHER_COUNT } weather_field_t;
extern const char *const weather_keys[WEATHER_COUNT];
typedef struct {
    char name[96];
    double latitude, longitude;
} weather_location_t;
typedef struct {
    double value;
    time_t observed;
    uint32_t baseline_id; // New location or gap in observations: do not compare across it.
} weather_reading_t;
typedef struct {
    weather_location_t location;
    weather_reading_t readings[WEATHER_COUNT];
} weather_snapshot_t;
typedef struct weather_service *weather_t;
esp_err_t weather_start(void (*changed)(void *), void *ctx, weather_t *out);
void weather_stop(weather_t service);
char *weather_json(weather_t service);
// NULL clears the saved location and stops polling.
esp_err_t weather_set_location(weather_t service, const weather_location_t *location);
void weather_snapshot(weather_t service, weather_snapshot_t *out);
bool weather_fresh(const weather_reading_t *reading, time_t now);
