#pragma once
#include "fabric_automation.h"
#include "trace.h"

#define RULE_MAX_STEPS 8
#define RULE_MAX_DELAY_SECONDS 86400

typedef enum { STEP_DEVICE, STEP_HOOK, STEP_DELAY } step_type_t;
typedef struct automation_step {
    struct automation_step *next;
    step_type_t type;
    char *args;
    union {
        uint32_t delay_seconds;
        const fabric_automation_hook_t *hook;
        struct {
            fabric_manager_device_id_t id;
            uint16_t endpoint;
            char *action;
        } device;
    };
    char cluster[]; // Device steps own both names here; device.action points just past the cluster name.
} automation_step_t;

void automation_steps_free(automation_step_t *steps);
typedef struct automation_runner automation_runner_t;
// The engine serializes start/collect/cancel and keeps at most one outstanding run per rule.
// Completion takes place on the collecting task. The failed step is borrowed during the call only.
typedef void (*automation_runner_done_fn)(void *ctx, uint32_t slot, const automation_trace_start_t *trace,
                                          int64_t end_us, esp_err_t error, uint32_t position,
                                          const automation_step_t *failed);
automation_runner_t *automation_runner_create(fabric_manager_handle_t manager, void (*notify)(void *),
                                              automation_runner_done_fn done, void *ctx);
void automation_runner_delete(automation_runner_t *runner);
bool automation_runner_busy(automation_runner_t *runner, uint32_t slot);
// Takes ownership of steps only on success.
esp_err_t automation_runner_start(automation_runner_t *runner, uint32_t slot, const automation_trace_start_t *trace,
                                  automation_step_t *steps);
// Finish an already terminal run or cancel its unstarted steps. Cannot recall a claimed submission.
bool automation_runner_cancel(automation_runner_t *runner, uint32_t slot, automation_trace_start_t *trace);
void automation_runner_collect(automation_runner_t *runner);
