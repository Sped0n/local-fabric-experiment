#include "runner.h"
#include "esp_timer.h"
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "private/alloc.h"
#if CONFIG_FABRIC_AUTOMATION_TIMING
#include "esp_log.h"
#endif

typedef enum { READY, DELAYED, WAITING_REPLY, REPLIED, FINISHED } phase_t;
typedef struct action_run {
    struct action_run *next;
    automation_runner_t *runner;
    automation_step_t *step;
    automation_trace_start_t trace;
    int64_t deadline, end_us;
    unsigned slot, position;
    phase_t phase;
    esp_err_t result;
    bool cancelled;
} action_run_t;
struct automation_runner {
    fabric_manager_handle_t manager;
    action_run_t *runs;
    SemaphoreHandle_t lock, stopped;
    TaskHandle_t worker;
    void (*notify)(void *);
    automation_runner_done_fn done;
    void *context;
    bool stop;
};

void automation_steps_free(automation_step_t *p)
{
    while (p) {
        automation_step_t *next = p->next;
        free(p->args);
        free(p);
        p = next;
    }
}
static void free_run(action_run_t *run)
{
    automation_steps_free(run->step);
    free(run);
}
// The Matter callback may run before submit returns. Only the worker advances the step cursor.
static void completed(void *ctx, esp_err_t error)
{
    action_run_t *run = ctx;
    automation_runner_t *r = run->runner;
    xSemaphoreTake(r->lock, portMAX_DELAY);
    run->result = error;
    run->phase = REPLIED;
    xTaskNotifyGive(r->worker);
    xSemaphoreGive(r->lock);
}
static void advance(action_run_t *run)
{
    automation_step_t *step = run->step;
    run->step = step->next;
    step->next = NULL;
    automation_steps_free(step);
    ++run->position;
    run->phase = READY;
}
// Called with the list locked. A run selected for external submission cannot be freed by cancellation.
static void process(automation_runner_t *r, action_run_t *run)
{
    automation_step_t *p = run->step;
    if (run->phase == DELAYED || run->phase == REPLIED) {
        if (run->result == ESP_OK)
            advance(run);
    } else if (p->kind == STEP_DELAY) {
        run->deadline = esp_timer_get_time() + INT64_C(1000000) * p->delay_seconds;
        run->phase = DELAYED;
        return;
    } else {
        run->phase = WAITING_REPLY;
        xSemaphoreGive(r->lock);
        esp_err_t err = p->kind == STEP_LOCAL
            ? p->local_action->try_enqueue(p->local_action->context, p->args)
            : fabric_manager_invoke_action(r->manager, p->device.id, p->device.endpoint, p->cluster, p->device.action,
                                           p->args, completed, run);
        xSemaphoreTake(r->lock, portMAX_DELAY);
        if (p->kind == STEP_DEVICE && err == ESP_OK)
            return; // Callback owns the transition to REPLIED, including an inline completion.
        run->result = err;
        if (err == ESP_OK)
            advance(run);
    }
    if (!run->step || run->result != ESP_OK) {
        run->end_us = esp_timer_get_time();
        run->phase = FINISHED;
        if (!run->cancelled)
            r->notify(r->context);
    }
}
static void action_worker(void *ctx)
{
    automation_runner_t *r = ctx;
    for (;;) {
        xSemaphoreTake(r->lock, portMAX_DELAY);
        int64_t earliest = INT64_MAX;
        action_run_t **link = &r->runs;
#if CONFIG_FABRIC_AUTOMATION_TIMING
        unsigned resumed = 0;
        int64_t max_late = 0;
#endif
        while (*link) {
            action_run_t *run = *link;
            if (run->cancelled && run->phase != WAITING_REPLY) {
                *link = run->next;
                free_run(run);
                continue;
            }
            while (!run->cancelled && run->phase != FINISHED && run->phase != WAITING_REPLY) {
                int64_t now = esp_timer_get_time();
                if (run->phase == DELAYED && now < run->deadline) {
                    if (earliest > run->deadline)
                        earliest = run->deadline;
                    break;
                }
#if CONFIG_FABRIC_AUTOMATION_TIMING
                if (run->phase == DELAYED) {
                    ++resumed;
                    if (now - run->deadline > max_late)
                        max_late = now - run->deadline;
                }
#endif
                process(r, run);
            }
            // process may have unlocked. The current run survives until we next unlock; its predecessor may not.
            link = &run->next;
        }
        bool stop = r->stop && !r->runs;
        xSemaphoreGive(r->lock);
#if CONFIG_FABRIC_AUTOMATION_TIMING
        if (resumed)
            ESP_LOGI("rule_timing", "resumed=%u max_late_us=%lld", resumed, (long long)max_late);
#endif
        if (stop)
            break;
        int64_t left = earliest == INT64_MAX ? INT64_MAX : earliest - esp_timer_get_time();
        TickType_t ticks = left == INT64_MAX ? portMAX_DELAY : left <= 0 ? 0 : pdMS_TO_TICKS((left + 999) / 1000) + 1;
        ulTaskNotifyTake(pdTRUE, ticks);
    }
    xSemaphoreGive(r->stopped);
    vTaskDelete(NULL);
}
automation_runner_t *automation_runner_create(fabric_manager_handle_t manager, void (*notify)(void *),
                                              automation_runner_done_fn done, void *ctx)
{
    automation_runner_t *r = calloc(1, sizeof(*r));
    if (!r)
        return NULL;
    r->manager = manager;
    r->notify = notify;
    r->done = done;
    r->context = ctx;
    r->lock = xSemaphoreCreateMutex();
    r->stopped = xSemaphoreCreateBinary();
    if (!r->lock || !r->stopped || xTaskCreate(action_worker, "fabric_actions", 4096, r, 4, &r->worker) != pdPASS) {
        automation_runner_delete(r);
        return NULL;
    }
    return r;
}
void automation_runner_delete(automation_runner_t *r)
{
    if (!r)
        return;
    if (r->worker) {
        xSemaphoreTake(r->lock, portMAX_DELAY);
        r->stop = true;
        for (action_run_t *run = r->runs; run; run = run->next) run->cancelled = true;
        xTaskNotifyGive(r->worker);
        xSemaphoreGive(r->lock);
        xSemaphoreTake(r->stopped, portMAX_DELAY);
    }
    if (r->stopped)
        vSemaphoreDelete(r->stopped);
    if (r->lock)
        vSemaphoreDelete(r->lock);
    free(r);
}
esp_err_t automation_runner_start(automation_runner_t *r, unsigned slot, const automation_trace_start_t *trace,
                                  automation_step_t *steps)
{
    action_run_t *run = fabric_calloc(1, sizeof(*run));
    if (!run)
        return ESP_ERR_NO_MEM;
    run->runner = r;
    run->slot = slot;
    run->position = 1;
    run->step = steps;
    run->trace = *trace;
    xSemaphoreTake(r->lock, portMAX_DELAY);
    action_run_t **tail = &r->runs;
    while (*tail) tail = &(*tail)->next;
    *tail = run;
    xTaskNotifyGive(r->worker);
    xSemaphoreGive(r->lock);
    return ESP_OK;
}
static void publish(action_run_t *run)
{
    run->runner->done(run->runner->context, run->slot, &run->trace, run->end_us, run->result, run->position, run->step);
    free_run(run);
}
// Retire terminal work before the engine reuses the slot, including completions racing an edit.
static bool check_slot(automation_runner_t *r, unsigned slot, automation_trace_start_t *cancel)
{
    xSemaphoreTake(r->lock, portMAX_DELAY);
    for (action_run_t **link = &r->runs; *link; link = &(*link)->next) {
        action_run_t *run = *link;
        if (run->slot != slot)
            continue;
        if (run->cancelled) {
            xSemaphoreGive(r->lock);
            return cancel == NULL; // A claimed submission still belongs to the old run.
        }
        if (run->phase == FINISHED) {
            *link = run->next;
            xSemaphoreGive(r->lock);
            publish(run);
            return false;
        }
        if (cancel) {
            *cancel = run->trace;
            if (run->phase == DELAYED || run->phase == READY) {
                *link = run->next;
                xSemaphoreGive(r->lock);
                free_run(run);
                return true;
            }
            run->cancelled = true;
            xTaskNotifyGive(r->worker);
        }
        xSemaphoreGive(r->lock);
        return true;
    }
    xSemaphoreGive(r->lock);
    return false;
}
bool automation_runner_busy(automation_runner_t *r, unsigned slot)
{
    return check_slot(r, slot, NULL);
}
bool automation_runner_cancel(automation_runner_t *r, unsigned slot, automation_trace_start_t *trace)
{
    return check_slot(r, slot, trace);
}
void automation_runner_collect(automation_runner_t *r)
{
    xSemaphoreTake(r->lock, portMAX_DELAY);
    action_run_t **link = &r->runs;
    while (*link) {
        action_run_t *run = *link;
        if (run->phase != FINISHED || run->cancelled) {
            link = &run->next;
            continue;
        }
        *link = run->next;
        xSemaphoreGive(r->lock);
        publish(run);
        xSemaphoreTake(r->lock, portMAX_DELAY);
        link = &r->runs;
    }
    xSemaphoreGive(r->lock);
}
