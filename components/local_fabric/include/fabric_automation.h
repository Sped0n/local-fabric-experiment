#pragma once
#include "fabric.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
// One owner serializes configuration calls. Evaluation does not submit Matter commands.
typedef struct fabric_automation *fabric_automation_handle_t;
/** Runs on the action worker. Copy any retained arguments before returning.
 * Return ESP_OK on acceptance, or an error (e.g. ESP_ERR_TIMEOUT if full).
 * Never wait for queue capacity, I/O or agent completion. */
typedef esp_err_t (*fabric_automation_enqueue_fn)(void *ctx, const char *arguments_json);
typedef enum {
    FABRIC_AUTOMATION_ARG_STRING,
    FABRIC_AUTOMATION_ARG_BOOLEAN,
    FABRIC_AUTOMATION_ARG_INTEGER,
    FABRIC_AUTOMATION_ARG_FLOAT
} fabric_automation_arg_type_t;
typedef struct {
    const char *name;
    fabric_automation_arg_type_t type;
} fabric_automation_arg_t;
typedef struct {
    const char *name, *description;
    const fabric_automation_arg_t *arguments; // Exact required scalar fields; NULL for no arguments.
    size_t argument_count;
    fabric_automation_enqueue_fn try_enqueue;
    void *context;
} fabric_automation_hook_t;
// Create the default IDF event loop before init. Start application SNTP afterwards so the engine observes first sync.
// The registration table, metadata and contexts remain valid for the lifetime of the service.
esp_err_t fabric_automation_init(fabric_handle_t fabric, const fabric_automation_hook_t *hooks, size_t count,
                                 fabric_automation_handle_t *automation_handle);
#define FABRIC_AUTOMATION_SLOTS 32
// Update and remove require the last observed revision.
typedef struct {
    uint32_t id, revision;
} fabric_automation_rule_version_t;
esp_err_t fabric_automation_rule_create(fabric_automation_handle_t automation, const char *definition,
                                        fabric_automation_rule_version_t *committed, char *diagnostic, size_t capacity);
esp_err_t fabric_automation_rule_update(fabric_automation_handle_t automation, fabric_automation_rule_version_t expected,
                                        const char *definition, fabric_automation_rule_version_t *committed,
                                        char *diagnostic, size_t capacity);
esp_err_t fabric_automation_rule_remove(fabric_automation_handle_t automation, fabric_automation_rule_version_t expected);
esp_err_t fabric_automation_rule_list(fabric_automation_handle_t automation, char **owned_json);
// Immutable hook catalog: names, descriptions and arguments.
esp_err_t fabric_automation_hook_list(fabric_automation_handle_t automation, char **owned_json);
// Index and detail of retained traces.
esp_err_t fabric_automation_trace_list(fabric_automation_handle_t automation, char **out_json);
esp_err_t fabric_automation_trace_read(fabric_automation_handle_t automation, uint32_t trace_id, char **owned_json);
// Read the cached weather resource (no network I/O). Caller frees the JSON.
esp_err_t fabric_automation_weather_read(fabric_automation_handle_t automation, char **owned_json);
typedef struct {
    char name[96];
    double latitude, longitude;
} fabric_automation_weather_location_t;
// Pass NULL to clear the saved location.
esp_err_t fabric_automation_weather_location_set(fabric_automation_handle_t automation,
                                                 const fabric_automation_weather_location_t *location);
typedef enum { FABRIC_AUTOMATION_RULES, FABRIC_AUTOMATION_TRACES, FABRIC_AUTOMATION_WEATHER } fabric_automation_view_t;
/** Optional nonblocking invalidation callback, installed by the configuration owner. */
typedef void (*fabric_automation_listener_cb_t)(void *user_ctx, fabric_automation_view_t view);
void fabric_automation_listener_set(fabric_automation_handle_t automation, fabric_automation_listener_cb_t notify,
                                    void *user_ctx);
void fabric_automation_deinit(fabric_automation_handle_t automation);
#ifdef __cplusplus
}
#endif
