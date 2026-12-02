#pragma once
#include "fabric_automation.h"
#include "trace.h"

#define RULE_MAX_STEPS 8
#define RULE_MAX_DELAY_SECONDS 86400

typedef enum { STEP_DEVICE, STEP_LOCAL, STEP_DELAY } step_kind_t;
typedef struct automation_step {
    struct automation_step *next;
    step_kind_t kind;
    char *args;
    union {
        unsigned delay_seconds;
        const fabric_local_action_t *local_action;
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
typedef void (*automation_runner_done_fn)(void *ctx, unsigned slot, const automation_trace_start_t *trace,
                                          int64_t end_us, esp_err_t error, unsigned position,
                                          const automation_step_t *failed);
automation_runner_t *automation_runner_create(fabric_manager_handle_t manager, void (*notify)(void *),
                                              automation_runner_done_fn done, void *ctx);
void automation_runner_delete(automation_runner_t *runner);
bool automation_runner_busy(automation_runner_t *runner, unsigned slot);
// Takes ownership of steps only on success.
esp_err_t automation_runner_start(automation_runner_t *runner, unsigned slot, const automation_trace_start_t *trace,
                                  automation_step_t *steps);
// Finish an already terminal run or cancel its unstarted steps. Cannot recall a claimed submission.
bool automation_runner_cancel(automation_runner_t *runner, unsigned slot, automation_trace_start_t *trace);
void automation_runner_collect(automation_runner_t *runner);
