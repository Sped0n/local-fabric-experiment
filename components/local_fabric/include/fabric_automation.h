#pragma once
#include "fabric_manager.h"
#ifdef __cplusplus
extern "C" {
#endif
// One owner serializes configuration calls. Evaluation does not submit Matter commands.
typedef struct fabric_automation *fabric_automation_t;
/** Runs on the action worker. Copy any retained arguments before returning.
 * Return ESP_OK on acceptance, or an error (e.g. ESP_ERR_TIMEOUT if full).
 * Never wait for queue capacity, I/O or agent completion. */
typedef esp_err_t (*fabric_automation_enqueue_fn)(void *ctx, const char *arguments_json);
typedef enum {
    FABRIC_AUTOMATION_ARG_STRING,
    FABRIC_AUTOMATION_ARG_BOOLEAN,
    FABRIC_AUTOMATION_ARG_INTEGER,
    FABRIC_AUTOMATION_ARG_NUMBER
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
} fabric_local_action_t;
// Create the default IDF event loop before init. Start application SNTP afterwards so the engine observes first sync.
// The registration table, metadata and contexts remain valid for the lifetime of the service.
esp_err_t fabric_automation_init(fabric_manager_handle_t manager, const fabric_local_action_t *actions, size_t count,
                                 fabric_automation_t *out);
#define FABRIC_AUTOMATION_SLOTS 32
// Create with {0,0}; replace or remove (NULL definition) with the last observed version.
// A successful write returns the committed ID and revision. Conflicts change nothing.
typedef struct {
    uint32_t id, revision;
} fabric_rule_version_t;
esp_err_t fabric_automation_write(fabric_automation_t service, fabric_rule_version_t expected, const char *definition,
                                  fabric_rule_version_t *committed, char *diagnostic, size_t size);
esp_err_t fabric_automation_list(fabric_automation_t service, char **owned_json);
/** Immutable local action catalog (name, description and arguments); caller frees the JSON with free(). */
esp_err_t fabric_automation_list_actions(fabric_automation_t service, char **owned_json);
/** Zero returns the trace index; a run ID returns one retained, finished trace. Caller frees JSON. */
esp_err_t fabric_automation_runs(fabric_automation_t service, uint32_t id, char **owned_json);
// Read the cached weather resource (no network I/O). Caller frees the JSON.
esp_err_t fabric_automation_weather_json(fabric_automation_t service, char **owned_json);
// NULL name clears the location.
esp_err_t fabric_automation_set_location(fabric_automation_t service, const char *name, double latitude,
                                         double longitude);
typedef enum { FABRIC_AUTOMATION_RULES, FABRIC_AUTOMATION_RUNS, FABRIC_AUTOMATION_WEATHER } fabric_automation_view_t;
/** Optional nonblocking invalidation callback, installed by the configuration owner. */
void fabric_automation_set_changed_handler(fabric_automation_t service, void (*changed)(fabric_automation_view_t view));
void fabric_automation_close(fabric_automation_t service);
#ifdef __cplusplus
}
#endif
