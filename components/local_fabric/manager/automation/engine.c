#include "esp_event.h"
#include <inttypes.h>
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "fabric_automation.h"
#include "lauxlib.h"
#include "hooks.h"
#include "lua.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "runner.h"
#include "trace.h"
#include "weather.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "manager/properties.h"
#include "private/alloc.h"
#include "private/json.h"
#include "private/utf8.h"
#include "private/wall_time.h"
#define SLOT_COUNT FABRIC_AUTOMATION_SLOTS
#define LUA_BYTES (64 * 1024)
#define RULE_BYTES_MAX 3072
typedef enum { INPUT_PROPERTY, INPUT_CLOCK, INPUT_WEATHER } input_type_t;
typedef struct {
    input_type_t type;
    union {
        fabric_property_path_t path;
        uint32_t weather;
    };
    char name[24];
} input_t;
typedef struct {
    uint32_t count;
    uint32_t id;
    char title[65];
    bool named, clock, weather, independent;
    uint32_t device_mask;
    bool enabled;
    char *body;
    uint32_t baseline_ids[MANAGER_PROPERTY_BATCH_MAX];
    cJSON *previous;

    input_t inputs[];
} rule_t;
struct fabric_automation {
    fabric_handle_t manager;
    const fabric_automation_hook_t *hooks;
    size_t hook_count;
    nvs_handle_t storage;
    rule_t *slots[SLOT_COUNT];
    automation_runner_t *runner;
    automation_trace_ring_t *trace;
    uint32_t revisions[SLOT_COUNT];
    TaskHandle_t worker;
    SemaphoreHandle_t mutex, done;
    // Serializes lists and writers. Only writers replace slots; take this lock before the worker mutex.
    SemaphoreHandle_t storage_mutex;
    bool stop, clock_synced;
    esp_event_handler_instance_t clock_handler;
    weather_t weather;
    fabric_automation_listener_cb_t changed;
    void *listener_ctx;
};
typedef struct {
    fabric_automation_handle_t service;
    size_t allocated;
    automation_step_t *first, *last;
    uint32_t step_count;
    bool blocked;
    cJSON *scratch;
    const cJSON *before, *current;
    uint32_t changed;
    const rule_t *rule;
    char diagnostic[160];
} invocation_t;
static const cJSON *field(const cJSON *obj, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}
static const char *string(const cJSON *obj, const char *key)
{
    return cJSON_GetStringValue(field(obj, key));
}
static bool valid_name(const char *s, size_t capacity)
{
    return s && *s && strlen(s) < capacity;
}
static bool key(char *out, size_t capacity, const char *s)
{
    if (!valid_name(s, capacity)) {
        return false;
    }
    strcpy(out, s);
    return true;
}
static bool integer(const cJSON *item, uint32_t min, uint32_t max)
{
    return cJSON_IsNumber(item) && item->valuedouble >= min && item->valuedouble <= max &&
        trunc(item->valuedouble) == item->valuedouble;
}
static bool selector(fabric_property_path_t *out, const cJSON *obj)
{
    const cJSON *device = field(obj, "device"), *ep = field(obj, "endpoint");
    if (!integer(device, 1, UINT32_MAX) || !integer(ep, 0, UINT16_MAX) ||
        !key(out->cluster, sizeof(out->cluster), string(obj, "cluster")) ||
        !key(out->property, sizeof(out->property), string(obj, "property"))) {
        return false;
    }
    out->device = (uint32_t)device->valuedouble;
    out->endpoint = (uint16_t)ep->valueint;
    return true;
}
static void *vm_alloc(void *ctx, void *ptr, size_t old, size_t size)
{
    invocation_t *r = ctx;
    if (!ptr) {
        old = 0;
    }
    if (!size) {
        free(ptr);
        r->allocated -= old;
        return NULL;
    }
    if (size > LUA_BYTES - (r->allocated - old)) {
        return NULL;
    }
    // A rule may grow its VM to 64 KiB. Fail within the Lua budget rather than consuming the system heap.
    void *p = heap_caps_realloc(ptr, size, FABRIC_EXTERNAL_CAPS);
    if (p) {
        r->allocated = r->allocated - old + size;
    }
    return p;
}
static void limit(lua_State *L, lua_Debug *ar)
{
    (void)ar;
    luaL_error(L, "rule instruction budget exceeded");
}
static void push(lua_State *L, const cJSON *v)
{
    if (cJSON_IsBool(v)) {
        lua_pushboolean(L, cJSON_IsTrue(v));
    } else if (cJSON_IsNumber(v)) {
        lua_pushnumber(L, v->valuedouble);
    } else if (cJSON_IsString(v)) {
        lua_pushstring(L, v->valuestring);
    } else {
        lua_pushnil(L);
    }
}
static invocation_t *context(lua_State *L)
{
    void *ctx;
    lua_getallocf(L, &ctx);
    return ctx;
}
static uint32_t coordinate(lua_State *L, int index, uint32_t min, uint32_t max)
{
    lua_Integer n = luaL_checkinteger(L, index);
    if (n < 0 || (uint64_t)n < min || (uint64_t)n > max) {
        luaL_argerror(L, index, "coordinate out of range");
    }
    return (uint32_t)n;
}
static const char *name_arg(lua_State *L, int index, size_t cap)
{
    size_t n;
    luaL_checktype(L, index, LUA_TSTRING);
    const char *s = lua_tolstring(L, index, &n);
    if (!n || n >= cap || strlen(s) != n) {
        luaL_argerror(L, index, "invalid name");
    }
    return s;
}
static fabric_property_path_t lua_selector(lua_State *L)
{
    fabric_property_path_t s = {.device = coordinate(L, 1, 1, UINT32_MAX)};
    s.endpoint = coordinate(L, 2, 0, UINT16_MAX);
    strcpy(s.cluster, name_arg(L, 3, sizeof(s.cluster)));
    strcpy(s.property, name_arg(L, 4, sizeof(s.property)));
    return s;
}
static int get_property(lua_State *L)
{
    invocation_t *call = context(L);
    fabric_property_path_t path = lua_selector(L);
    const fabric_property_path_t *selector = &path;
    if (manager_read_values(call->service->manager, &selector, 1, &call->scratch, NULL) != ESP_OK) {
        return luaL_error(L, "property read failed");
    }
    push(L, call->scratch);
    cJSON_Delete(call->scratch);
    call->scratch = NULL;
    return 1;
}
static bool clock_ready(fabric_automation_handle_t a)
{
    return a->clock_synced;
} // VM execution is serialized by service mutex.
// Advertised action arguments are flat named scalars. Do not recursively walk
// arbitrary Lua tables or retain pointers to VM-managed strings after the call.
static char *action_args(lua_State *L, int index, const fabric_automation_hook_t *hook)
{
    luaL_checktype(L, index, LUA_TTABLE);
    cJSON *obj = cJSON_CreateObject();
    bool ok = obj != NULL;
    uint32_t count = 0;
    lua_pushnil(L);
    while (ok && lua_next(L, index)) {
        size_t n = 0;
        const char *k = lua_type(L, -2) == LUA_TSTRING ? lua_tolstring(L, -2, &n) : NULL;
        ok = k && n && n < 64 && strlen(k) == n && ++count <= 16;
        if (ok) {
            switch (lua_type(L, -1)) {
            case LUA_TBOOLEAN:
                ok = cJSON_AddBoolToObject(obj, k, lua_toboolean(L, -1));
                break;
            case LUA_TNUMBER: {
                double v = lua_tonumber(L, -1);
                ok = isfinite(v) && cJSON_AddNumberToObject(obj, k, v);
                break;
            }
            case LUA_TSTRING: {
                const char *v = lua_tolstring(L, -1, &n);
                ok = n <= 512 && strlen(v) == n && cJSON_AddStringToObject(obj, k, v);
                break;
            }
            default:
                ok = false;
            }
        }
        lua_pop(L, 1);
    }
    char *args = ok && (!hook || hook_args_valid(hook, obj)) ? cJSON_PrintUnformatted(obj) : NULL;
    cJSON_Delete(obj);
    return args;
}
static automation_step_t *append_step(lua_State *L, step_type_t type, size_t extra)
{
    invocation_t *c = context(L);
    if (!c || c->step_count >= RULE_MAX_STEPS) {
        luaL_error(L, "at most eight action steps");
    }
    automation_step_t *p = fabric_calloc(1, sizeof(*p) + extra);
    if (!p) {
        luaL_error(L, "out of memory");
    }
    p->type = type;
    if (c->last) {
        c->last->next = p;
    } else {
        c->first = p;
    }
    c->last = p;
    c->step_count++;
    return p;
}
static int delay(lua_State *L)
{
    uint32_t seconds = coordinate(L, 1, 1, RULE_MAX_DELAY_SECONDS);
    automation_step_t *p = append_step(L, STEP_DELAY, 0);
    p->delay_seconds = seconds;
    return 0;
}
static int call_hook(lua_State *L)
{
    fabric_automation_handle_t service = context(L)->service;
    const char *name = name_arg(L, 1, 48);
    const fabric_automation_hook_t *hook = hook_find(service->hooks, service->hook_count, name);
    if (!hook) {
        return luaL_error(L, "unknown hook");
    }
    automation_step_t *p = append_step(L, STEP_HOOK, 0);
    p->hook = hook;
    p->args = action_args(L, 2, hook);
    return p->args ? 0 : luaL_error(L, "invalid action arguments");
}
static int invoke_device(lua_State *L)
{
    uint32_t device = coordinate(L, 1, 1, UINT32_MAX);
    uint16_t endpoint = coordinate(L, 2, 0, UINT16_MAX);
    const char *cluster = name_arg(L, 3, 48), *action = name_arg(L, 4, 48);
    size_t cluster_bytes = strlen(cluster) + 1;
    automation_step_t *p = append_step(L, STEP_DEVICE, cluster_bytes + strlen(action) + 1);
    p->device.id = device;
    p->device.endpoint = endpoint;
    p->device.action = p->cluster + cluster_bytes;
    memcpy(p->cluster, cluster, cluster_bytes);
    strcpy(p->device.action, action);
    p->args = action_args(L, 5, NULL);
    return p->args ? 0 : luaL_error(L, "invalid action arguments");
}
static int push_time(lua_State *L, time_t now)
{
    struct tm t;
    if (now == (time_t)-1 || !localtime_r(&now, &t)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 3);
    lua_pushinteger(L, t.tm_wday ? t.tm_wday : 7);
    lua_setfield(L, -2, "weekday");
    lua_pushinteger(L, t.tm_hour);
    lua_setfield(L, -2, "hour");
    lua_pushinteger(L, t.tm_min);
    lua_setfield(L, -2, "minute");
    return 1;
}

static int local_time(lua_State *L)
{
    return push_time(L, clock_ready(context(L)->service) ? time(NULL) : (time_t)-1);
}
static uint32_t weather_index(const char *key)
{
    for (uint32_t i = 0; key && i < WEATHER_COUNT; i++) {
        if (!strcmp(key, weather_keys[i])) {
            return i + 1;
        }
    }
    return 0;
}
static int get_weather(lua_State *L)
{
    uint32_t i = weather_index(luaL_checkstring(L, 1));
    if (!i) {
        return luaL_error(L, "unknown weather field");
    }
    weather_snapshot_t s;
    weather_snapshot(context(L)->service->weather, &s);
    if (weather_fresh(&s.readings[i - 1], time(NULL))) {
        lua_pushnumber(L, s.readings[i - 1].value);
    } else {
        lua_pushnil(L);
    }
    return 1;
}
static void push_inputs(lua_State *L, const rule_t *r, const cJSON *values, uint32_t mask)
{
    if (!r->named) {
        push(L, values);
        return;
    }
    lua_createtable(L, 0, r->count);
    for (uint32_t i = 0; i < r->count; i++) {
        const input_t *in = &r->inputs[i];
        const cJSON *v = field(values, in->name);
        if (!v || !(mask & (1u << i))) {
            continue;
        }
        if (in->type != INPUT_CLOCK) {
            push(L, v);
        } else {
            push_time(L, (time_t)v->valuedouble * 60);
        }
        lua_setfield(L, -2, in->name);
    }
}
// Terminate the invocation and discard all its queued actions.
static int skip_run(lua_State *L)
{
    invocation_t *c = context(L);
    size_t len;
    const char *reason = luaL_checklstring(L, 1, &len);
    if (!len) {
        return luaL_error(L, "expected a skip reason");
    }
    if (lua_gettop(L) > 1) {
        const char *observed = lua_isboolean(L, 2) ? (lua_toboolean(L, 2) ? "true" : "false") : lua_tostring(L, 2);
        lua_pushfstring(L, "%s: observed %s", reason, observed ? observed : "unavailable");
    } else {
        lua_settop(L, 1);
    }
    c->blocked = true;
    return lua_error(L);
}
static int run_body(lua_State *L)
{
    invocation_t *c = context(L);
    const char *body = lua_touserdata(L, 1);
    lua_newtable(L);
    lua_pushcfunction(L, skip_run);
    lua_setfield(L, -2, "skip");
    lua_pushcfunction(L, delay);
    lua_setfield(L, -2, "delay");
    lua_pushcfunction(L, get_weather);
    lua_setfield(L, -2, "weather");
    lua_pushcfunction(L, local_time);
    lua_setfield(L, -2, "local_time");
    lua_pushcfunction(L, call_hook);
    lua_setfield(L, -2, "call");
    lua_pushcfunction(L, call_hook);
    lua_setfield(L, -2, "invoke_local"); // Saved Lua rules from before the hook rename.
    lua_setglobal(L, "automation");
    lua_newtable(L);
    lua_pushcfunction(L, get_property);
    lua_setfield(L, -2, "get_property");
    lua_pushcfunction(L, invoke_device);
    lua_setfield(L, -2, "invoke_action");
    lua_setglobal(L, "matter");
    lua_newtable(L);
    push_inputs(L, c->rule, c->before, c->rule->independent ? c->changed : UINT32_MAX);
    lua_setfield(L, -2, "previous");
    push_inputs(L, c->rule, c->current, UINT32_MAX);
    lua_setfield(L, -2, "current");
    lua_setglobal(L, "event");
    if (luaL_loadbufferx(L, body, strlen(body), "rule", "t") != LUA_OK) {
        return lua_error(L);
    }
    lua_call(L, 0, 1);
    return 1;
}
static int compile_body(lua_State *L)
{
    const char *source = lua_touserdata(L, 1);
    if (luaL_loadbufferx(L, source, strlen(source), "rule", "t") != LUA_OK) {
        return lua_error(L);
    }
    return 0;
}
static bool vm_call(invocation_t *c, lua_CFunction fn, const char *body)
{
    lua_State *L = lua_newstate(vm_alloc, c, esp_random());
    if (!L) {
        snprintf(c->diagnostic, sizeof(c->diagnostic), "out of memory");
        return false;
    }
    lua_sethook(L, limit, LUA_MASKCOUNT, 12000);
    lua_pushcfunction(L, fn);
    lua_pushlightuserdata(L, (void *)body);
    int rc = lua_pcall(L, 1, 1, 0);
    if (lua_type(L, -1) == LUA_TSTRING) {
        snprintf(c->diagnostic, sizeof(c->diagnostic), "%s", lua_tostring(L, -1));
    }
    lua_close(L);
    cJSON_Delete(c->scratch);
    return rc == LUA_OK || c->blocked;
}
static void finish_trace(fabric_automation_handle_t a, uint32_t slot, const automation_trace_start_t *start, int64_t end_us,
                         const char *outcome, const char *reason)
{
    rule_t *r = a->slots[slot];
    automation_trace_append(a->trace, start, end_us, r->id, r->title, outcome, reason);
    if (a->changed) {
        a->changed(a->listener_ctx, FABRIC_AUTOMATION_TRACES);
    }
}
static void action_done(void *ctx, uint32_t slot, const automation_trace_start_t *trace, int64_t end_us, esp_err_t err,
                        uint32_t position, const automation_step_t *failed)
{
    fabric_automation_handle_t a = ctx;
    char reason[160] = "";
    if (err != ESP_OK) {
        if (!failed) {
            snprintf(reason, sizeof(reason), "Cannot start sequence: %s", esp_err_to_name(err));
        } else if (failed->type == STEP_HOOK) {
            snprintf(reason, sizeof(reason), "Step %" PRIu32 ": %s: %s", position, failed->hook->name,
                     esp_err_to_name(err));
        } else {
            snprintf(reason, sizeof(reason), "Step %" PRIu32 ": #%" PRIu32 "/%u %s.%s: %s", position, failed->device.id,
                     failed->device.endpoint, failed->cluster, failed->device.action, esp_err_to_name(err));
        }
    }
    finish_trace(a, slot, trace, end_us, err == ESP_OK ? "completed" : "failed", reason);
}
static void describe_value(char *out, size_t n, const cJSON *v, bool clock)
{
    if (clock && cJSON_IsNumber(v)) {
        time_t t = (time_t)v->valuedouble * 60;
        struct tm local;
        if (localtime_r(&t, &local) && strftime(out, n, "%a %H:%M", &local)) {
            return;
        }
    }
    if (cJSON_IsString(v)) {
        fabric_utf8_copy(out, n, v->valuestring);
    } else if (cJSON_IsNumber(v)) {
        snprintf(out, n, "%.8g", v->valuedouble);
    } else {
        fabric_utf8_copy(out, n, cJSON_IsTrue(v) ? "true" : cJSON_IsFalse(v) ? "false" : "unknown");
    }
}
static void describe_trigger(automation_trace_start_t *trace, const invocation_t *c)
{
    const rule_t *r = c->rule;
    uint32_t changes = 0;
    char summary[192] = "";
    for (uint32_t i = 0; i < r->count; i++) {
        const input_t *in = &r->inputs[i];
        const cJSON *before = r->named ? field(c->before, in->name) : c->before,
                    *after = r->named ? field(c->current, in->name) : c->current;
        if (!(c->changed & (1u << i)) || cJSON_Compare(before, after, true)) {
            continue;
        }
        if (++changes > 1) {
            continue;
        }
        char old[24], now[24];
        describe_value(old, sizeof(old), before, in->type == INPUT_CLOCK);
        describe_value(now, sizeof(now), after, in->type == INPUT_CLOCK);
        if (in->type == INPUT_PROPERTY) {
            snprintf(summary, sizeof(summary), "#%" PRIu32 "/%u %s.%s: %s → %s", in->path.device, in->path.endpoint,
                     in->path.cluster, in->path.property, old, now);
        } else if (in->type == INPUT_WEATHER) {
            snprintf(summary, sizeof(summary), "%s: %s → %s", weather_keys[in->weather - 1], old, now);
        } else {
            snprintf(summary, sizeof(summary), "Local clock: %s", now);
        }
    }
    size_t prefix = changes > 1 ? snprintf(trace->trigger, sizeof(trace->trigger), "%" PRIu32 " inputs changed: ", changes) : 0;
    fabric_utf8_copy(trace->trigger + prefix, sizeof(trace->trigger) - prefix, summary);
}
static bool dispatch_value(fabric_automation_handle_t a, uint32_t slot, rule_t *r, const cJSON *value,
                           const uint32_t *baseline_ids)
{
    bool reset = memcmp(baseline_ids, r->baseline_ids, r->count * sizeof(*baseline_ids)) != 0;
    if (!reset && cJSON_Compare(value, r->previous, true)) {
        return false;
    }
    cJSON *next = value ? cJSON_Duplicate(value, true) : NULL;
    if (value && !next) {
        return false; // Allocation failure is not a loss of input continuity.
    }
    uint32_t changed = !reset && r->previous && next ? UINT32_MAX : 0;
    if (r->independent) {
        changed = 0;
        for (uint32_t i = 0; i < r->count; i++) {
            const input_t *in = &r->inputs[i];
            const cJSON *old = field(r->previous, in->name), *v = field(next, in->name);
            if (old && v && r->baseline_ids[i] == baseline_ids[i] && !cJSON_Compare(old, v, true)) {
                changed |= 1u << i;
            }
        }
    }
    bool run = changed && !automation_runner_busy(a->runner, slot);
    if (run) {
        invocation_t c = {.service = a, .before = r->previous, .current = next, .rule = r, .changed = changed};
        int64_t start = esp_timer_get_time();
        int64_t wall_ms = a->clock_synced ? fabric_wall_time_ms() : 0;
        bool ok = vm_call(&c, run_body, r->body);
        if (!ok || c.blocked || c.first || c.diagnostic[0]) {
            ++a->trace->next_id;
            if (!a->trace->next_id) {
                ++a->trace->next_id;
            }
            automation_trace_start_t trace = {.start_us = start, .wall_ms = wall_ms, .id = a->trace->next_id};
            describe_trigger(&trace, &c);
            if (!ok || c.blocked) {
                finish_trace(a, slot, &trace, esp_timer_get_time(), ok ? "skipped" : "failed", c.diagnostic);
                automation_steps_free(c.first);
            } else if (!c.first) {
                finish_trace(a, slot, &trace, esp_timer_get_time(), "completed", c.diagnostic);
            } else if (automation_runner_start(a->runner, slot, &trace, c.first) != ESP_OK) {
                action_done(a, slot, &trace, esp_timer_get_time(), ESP_ERR_NO_MEM, 0, NULL);
                automation_steps_free(c.first);
            }
        }
    }
    cJSON_Delete(r->previous);
    r->previous = next;
    memcpy(r->baseline_ids, baseline_ids, r->count * sizeof(*baseline_ids));
    return run;
}
static void wake(void *ctx, uint32_t devices)
{
    fabric_automation_handle_t a = ctx;
    xTaskNotify(a->worker, devices, eSetBits);
}
static void clock_synchronized(void *ctx, esp_event_base_t base, int32_t id, void *data)
{
    fabric_automation_handle_t a = ctx;
    xSemaphoreTake(a->mutex, portMAX_DELAY);
    // The first sync can also make already-cached weather observations usable.
    wake(a, a->clock_synced ? 0 : UINT32_MAX);
    a->clock_synced = true;
    xSemaphoreGive(a->mutex);
}
static void actions_finished(void *ctx)
{
    wake(ctx, 0);
}
static void weather_changed(void *ctx)
{
    fabric_automation_handle_t a = ctx;
    xSemaphoreTake(a->mutex, portMAX_DELAY);
    if (!a->stop) {
        if (a->changed) {
            a->changed(a->listener_ctx, FABRIC_AUTOMATION_WEATHER);
        }
        wake(a, UINT32_MAX);
    }
    xSemaphoreGive(a->mutex);
}
static void devices_changed(void *ctx, uint32_t views, uint32_t devices)
{
    if (views & FABRIC_DEVICE_STATE) {
        wake(ctx, devices);
    }
}
static bool same_path(const fabric_property_path_t *a, const fabric_property_path_t *b)
{
    return a->device == b->device && a->endpoint == b->endpoint && !strcmp(a->cluster, b->cluster) &&
        !strcmp(a->property, b->property);
}
// Read device inputs in one commit snapshot. Independent rules omit unavailable sources.
static esp_err_t sample(fabric_automation_handle_t a, const rule_t *r, time_t minute, uint32_t clock_baseline_id,
                        uint32_t *baseline_ids, cJSON **out)
{
    *out = NULL;
    if (!r->independent && r->clock && minute < 0) {
        return ESP_OK;
    }
    const fabric_property_path_t *paths[MANAGER_PROPERTY_BATCH_MAX];
    cJSON *props[MANAGER_PROPERTY_BATCH_MAX] = {0};
    uint32_t batch_baseline_ids[MANAGER_PROPERTY_BATCH_MAX];
    size_t n = 0;
    for (uint32_t i = 0; i < r->count; i++) {
        if (r->inputs[i].type == INPUT_PROPERTY) {
            paths[n++] = &r->inputs[i].path;
        }
    }
    esp_err_t err = n ? manager_read_values(a->manager, paths, n, props, batch_baseline_ids) : ESP_OK;
    if (err != ESP_OK) {
        return err;
    }
    cJSON *values = r->named ? cJSON_CreateObject() : NULL;
    if (r->named && !values) {
        err = ESP_ERR_NO_MEM;
    }
    weather_snapshot_t weather;
    if (r->weather) {
        weather_snapshot(a->weather, &weather);
    }
    time_t now = r->weather ? time(NULL) : 0;
    size_t j = 0;
    for (uint32_t i = 0; err == ESP_OK && i < r->count; i++) {
        const input_t *in = &r->inputs[i];
        cJSON *v;
        if (in->type == INPUT_PROPERTY) {
            baseline_ids[i] = batch_baseline_ids[j];
            v = props[j];
            props[j++] = NULL;
            if (!v) {
                if (r->independent) {
                    continue;
                }
                cJSON_Delete(values);
                values = NULL;
                break; // A missing required input is a successful, unknown sample.
            }
        } else if (in->type == INPUT_WEATHER) {
            const weather_reading_t *reading = &weather.readings[in->weather - 1];
            baseline_ids[i] = reading->baseline_id;
            if (!weather_fresh(reading, now)) {
                continue;
            }
            v = cJSON_CreateNumber(reading->value);
        } else {
            baseline_ids[i] = clock_baseline_id;
            if (minute < 0) {
                continue;
            }
            v = cJSON_CreateNumber(minute);
        }
        if (!r->named) {
            values = v; // Unnamed watches always select one property.
            break;
        }
        if (!v || !cJSON_AddItemToObject(values, in->name, v)) {
            cJSON_Delete(v);
            err = ESP_ERR_NO_MEM;
        }
    }
    for (size_t i = 0; i < n; i++) {
        cJSON_Delete(props[i]);
    }
    if (err == ESP_OK) {
        *out = values;
    } else {
        cJSON_Delete(values);
    }
    return err;
}
static bool same_inputs(const rule_t *a, const rule_t *b)
{
    if (a->count != b->count || a->named != b->named || a->independent != b->independent) {
        return false;
    }
    for (uint32_t i = 0; i < a->count; i++) {
        if (a->inputs[i].type != b->inputs[i].type ||
            (a->inputs[i].type == INPUT_WEATHER && a->inputs[i].weather != b->inputs[i].weather) ||
            (a->inputs[i].type == INPUT_PROPERTY && !same_path(&a->inputs[i].path, &b->inputs[i].path)) ||
            strcmp(a->inputs[i].name, b->inputs[i].name)) {
            return false;
        }
    }
    return true;
}
static int64_t wall_us(void)
{
    struct timeval tv;
    return gettimeofday(&tv, NULL) == 0 ? (int64_t)tv.tv_sec * 1000000 + tv.tv_usec : -1;
}
#define MINUTE_US INT64_C(60000000)
static void worker(void *ctx)
{
    fabric_automation_handle_t a = ctx;
    TickType_t wait = portMAX_DELAY;
    time_t last = -1;
    uint32_t clock_baseline_id = 0;
    for (;;) {
        uint32_t mask = 0;
        xTaskNotifyWait(0, UINT32_MAX, &mask, wait);
        xSemaphoreTake(a->mutex, portMAX_DELAY);
        if (a->stop) {
            xSemaphoreGive(a->mutex);
            automation_runner_delete(a->runner); // Drain callbacks before releasing the evaluation task handle.
            a->runner = NULL;
            break;
        }
        automation_runner_collect(a->runner);
        bool watches_clock = false;
        for (uint32_t i = 0; i < SLOT_COUNT; i++) {
            rule_t *r = a->slots[i];
            if (r && r->enabled && r->clock) {
                watches_clock = true;
                break;
            }
        }
        int64_t now = watches_clock && a->clock_synced ? wall_us() : -1;
        time_t minute = now < 0 ? -1 : now / MINUTE_US;
        bool tick = minute != last, reset = tick && (last < 0 || minute != last + 1);
        if (reset) {
            ++clock_baseline_id;
        }
#if CONFIG_FABRIC_AUTOMATION_TIMING
        int64_t start = esp_timer_get_time(), lua_us = 0;
        uint32_t executions = 0;
#endif
        uint32_t done = 0;
        for (uint32_t i = 0; i < SLOT_COUNT; i++) {
            rule_t *r = a->slots[i];
            if (!r || !r->enabled || (done & (1u << i)) ||
                (!(mask & r->device_mask) && !(r->weather && mask == UINT32_MAX) &&
                 !(r->clock && (tick || mask == UINT32_MAX)))) {
                continue;
            }
            uint32_t baseline_ids[MANAGER_PROPERTY_BATCH_MAX] = {0};
            cJSON *values;
            esp_err_t sampled = sample(a, r, minute, clock_baseline_id, baseline_ids, &values);
            for (uint32_t j = i; j < SLOT_COUNT; j++) {
                rule_t *other = a->slots[j];
                if (!other || !other->enabled || !same_inputs(r, other)) {
                    continue;
                }
                done |= 1u << j;
                if (sampled != ESP_OK) {
                    continue;
                }
#if CONFIG_FABRIC_AUTOMATION_TIMING
                int64_t t = esp_timer_get_time();
                if (dispatch_value(a, j, other, values, baseline_ids)) {
                    executions++;
                    lua_us += esp_timer_get_time() - t;
                }
#else
                dispatch_value(a, j, other, values, baseline_ids);
#endif
            }
            cJSON_Delete(values);
        }
#if CONFIG_FABRIC_AUTOMATION_TIMING
        if (tick && !reset) {
            ESP_LOGI("rule_timing", "minute=%" PRId64 " calls=%" PRIu32 " dispatch_us=%" PRId64 " batch_us=%" PRId64,
                     (int64_t)minute, executions, lua_us, (esp_timer_get_time() - start));
        }
#endif
        last = minute;
        int64_t left = now < 0 ? INT64_MAX : (minute + 1) * MINUTE_US - wall_us();
        wait = left == INT64_MAX ? portMAX_DELAY : left <= 0 ? 0 : pdMS_TO_TICKS((left + 999) / 1000) + 1;
        xSemaphoreGive(a->mutex);
    }
    xSemaphoreGive(a->done);
    vTaskDelete(NULL);
}
static void destroy(rule_t *r)
{
    if (r) {
        cJSON_Delete(r->previous);
        free(r->body);

        free(r);
    }
}
static bool valid_alias(const char *s)
{
    const char *first = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    return s && *s && strchr(first, *s) &&
        !s[strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")];
}
static esp_err_t prepare(fabric_automation_handle_t a, const char *body, bool validate, rule_t **out, char *msg, size_t size)
{
    if (strlen(body) > RULE_BYTES_MAX) {
        snprintf(msg, size, "rule exceeds %d bytes", RULE_BYTES_MAX);
        return ESP_ERR_INVALID_SIZE;
    }
    cJSON *def = cJSON_ParseWithOpts(body, NULL, true);
    const cJSON *when = field(def, "when");
    bool named = cJSON_IsArray(when);
    int count = named ? cJSON_GetArraySize(when) : 1;
    if (count < 1 || count > MANAGER_PROPERTY_BATCH_MAX) {
        cJSON_Delete(def);
        return ESP_ERR_INVALID_ARG;
    }
    rule_t *r = fabric_calloc(1, sizeof(*r) + count * sizeof(input_t));
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (!r) {
        cJSON_Delete(def);
        return ESP_ERR_NO_MEM;
    }
    r->count = count;
    r->named = named;
    r->independent = cJSON_IsTrue(field(def, "independent"));
    if (field(def, "independent") && (!r->independent || !named)) {
        goto failed;
    }
    const char *source = string(def, "source");
    const cJSON *editor = field(def, "editor"), *member;
    if (!source || !*source || !cJSON_IsBool(field(def, "enabled")) || (editor && !cJSON_IsObject(editor)) ||
        (field(def, "title") && !string(def, "title"))) {
        goto failed;
    }
    cJSON_ArrayForEach(member, def)
    {
        if (strcmp(member->string, "source") && strcmp(member->string, "when") && strcmp(member->string, "editor") &&
            strcmp(member->string, "title") && strcmp(member->string, "enabled") &&
            strcmp(member->string, "independent")) {
            goto failed;
        }
    }
    fabric_utf8_copy(r->title, sizeof(r->title), string(def, "title") ? string(def, "title") : "");
    r->enabled = cJSON_IsTrue(field(def, "enabled"));
    for (int i = 0; i < count; i++) {
        input_t *in = &r->inputs[i];
        const cJSON *spec = named ? cJSON_GetArrayItem(when, i) : when;
        if (named) {
            const char *name = string(spec, "name");
            if (!key(in->name, sizeof(in->name), name) || !valid_alias(name)) {
                goto failed;
            }
            for (int j = 0; j < i; j++) {
                if (!strcmp(name, r->inputs[j].name)) {
                    goto failed;
                }
            }
        }
        if (field(spec, "weather")) {
            in->type = INPUT_WEATHER;
            in->weather = weather_index(string(spec, "weather"));
            if (!r->independent || !in->weather || cJSON_GetArraySize(spec) != 2) {
                goto failed;
            }
            for (int j = 0; j < i; j++) {
                if (r->inputs[j].type == INPUT_WEATHER && r->inputs[j].weather == in->weather) {
                    goto failed;
                }
            }
            r->weather = true;
            continue;
        }
        if (field(spec, "clock")) {
            if (!named || r->clock || !string(spec, "clock") || strcmp(string(spec, "clock"), "minute") ||
                cJSON_GetArraySize(spec) != 2) {
                goto failed;
            }
            in->type = INPUT_CLOCK;
            r->clock = true;
            continue;
        }
        if (!selector(&in->path, spec)) {
            goto failed;
        }
        r->device_mask |= 1u << (in->path.device % 32);
        for (int j = 0; j < i; j++) {
            if (r->inputs[j].type == INPUT_PROPERTY && same_path(&in->path, &r->inputs[j].path)) {
                goto failed;
            }
        }
        if (cJSON_GetArraySize(spec) != (named ? 5 : 4)) {
            goto failed;
        }
        if (validate) {
            cJSON *prop = NULL;
            esp_err_t read = fabric_device_property_read(a->manager, &in->path, &prop);
            cJSON_Delete(prop);
            if (read != ESP_OK) {
                snprintf(msg, size, "unknown watched property");
                goto failed;
            }
        }
    }
    invocation_t call = {.service = a};
    if (!vm_call(&call, compile_body, source)) {
        snprintf(msg, size, "%s", call.diagnostic);
        goto failed;
    }
    // Enabling a rule prepares a new definition. Disabled rules only need their source in NVS.
    if (r->enabled) {
        r->body = fabric_malloc(strlen(source) + 1);
        if (!r->body) {
            err = ESP_ERR_NO_MEM;
            goto failed;
        }
        strcpy(r->body, source);
    }
    *out = r;
    cJSON_Delete(def);
    return ESP_OK;
failed:
    cJSON_Delete(def);
    destroy(r);
    return err;
}
// One atomic NVS blob holds identity, revision and definition (empty for a deletion).
// Old rN strings are read-only fallbacks; a vN tombstone prevents resurrection.
typedef struct {
    fabric_automation_rule_version_t version;
    char json[];
} stored_rule_t;
static esp_err_t load_record(fabric_automation_handle_t a, uint32_t i, stored_rule_t **out)
{
    char key[12];
    size_t n = 0;
    *out = NULL;
    snprintf(key, sizeof(key), "v%" PRIu32, i + 1);
    esp_err_t err = nvs_get_blob(a->storage, key, NULL, &n);
    bool legacy = err == ESP_ERR_NVS_NOT_FOUND;
    if (legacy) {
        snprintf(key, sizeof(key), "r%" PRIu32, i + 1);
        err = nvs_get_str(a->storage, key, NULL, &n);
    }
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    if (!legacy && n <= sizeof(stored_rule_t)) {
        return ESP_ERR_INVALID_SIZE;
    }
    size_t bytes = legacy ? n : n - sizeof(stored_rule_t);
    if (!bytes || bytes > RULE_BYTES_MAX + 1) {
        return ESP_ERR_INVALID_SIZE;
    }
    stored_rule_t *r = fabric_malloc(sizeof(*r) + bytes);
    if (!r) {
        return ESP_ERR_NO_MEM;
    }
    if (legacy) {
        r->version = (fabric_automation_rule_version_t){i + 1, 1};
        err = nvs_get_str(a->storage, key, r->json, &n);
    } else {
        err = nvs_get_blob(a->storage, key, r, &n);
    }
    if (err == ESP_OK &&
        (!r->version.revision || r->json[bytes - 1] || strlen(r->json) + 1 != bytes ||
         (r->version.id ? (!r->json[0] || (r->version.id - 1) % SLOT_COUNT != i) : r->json[0] != 0))) {
        err = ESP_ERR_INVALID_STATE;
    }
    if (err != ESP_OK) {
        free(r);
        return err;
    }
    *out = r;
    return ESP_OK;
}
static esp_err_t write_rule(fabric_automation_handle_t a, fabric_automation_rule_version_t expected, const char *body,
                                  fabric_automation_rule_version_t *committed, char *msg, size_t size)
{
    if (!a) {
        return ESP_ERR_INVALID_ARG;
    }
    if (msg) {
        snprintf(msg, size, "invalid rule");
    }
    rule_t *r = NULL;
    esp_err_t err = body ? prepare(a, body, true, &r, msg, size) : ESP_OK;
    if (err != ESP_OK) {
        return err;
    }
    xSemaphoreTake(a->storage_mutex, portMAX_DELAY);
    uint32_t i = 0;
    if (expected.id) {
        i = (expected.id - 1) % SLOT_COUNT;
        if (!a->slots[i] || a->slots[i]->id != expected.id || a->revisions[i] != expected.revision) {
            err = ESP_ERR_INVALID_STATE;
            if (msg) {
                snprintf(msg, size, "Rule changed or removed; reload before saving");
            }
            goto done;
        }
    } else {
        while (i < SLOT_COUNT && a->slots[i]) {
            i++;
        }
        if (i == SLOT_COUNT) {
            err = ESP_ERR_NO_MEM;
            snprintf(msg, size, "Rule store full");
            goto done;
        }
    }
    uint32_t revision = a->revisions[i] + 1;
    if (!revision || (!expected.id && revision > UINT32_MAX / SLOT_COUNT)) {
        err = ESP_ERR_INVALID_STATE;
        goto done;
    }
    fabric_automation_rule_version_t version = {.id = body ? (expected.id ? expected.id : (revision - 1) * SLOT_COUNT + i + 1) : 0,
                                     .revision = revision};
    size_t bytes = body ? strlen(body) + 1 : 1;
    stored_rule_t *record = fabric_malloc(sizeof(*record) + bytes);
    if (!record) {
        err = ESP_ERR_NO_MEM;
        goto done;
    }
    record->version = version;
    memcpy(record->json, body ? body : "", bytes);
    char key[12];
    snprintf(key, sizeof(key), "v%" PRIu32, i + 1);
    err = nvs_set_blob(a->storage, key, record, sizeof(*record) + bytes);
    free(record);
    if (err == ESP_OK) {
        err = nvs_commit(a->storage);
    }
    if (err == ESP_OK) {
        xSemaphoreTake(a->mutex, portMAX_DELAY);
        automation_trace_start_t trace;
        if (automation_runner_cancel(a->runner, i, &trace)) {
            finish_trace(a, i, &trace, esp_timer_get_time(), "cancelled", body ? "rule replaced" : "rule removed");
        }
        if (r) {
            r->id = version.id;
        }
        destroy(a->slots[i]);
        a->slots[i] = r;
        r = NULL;
        a->revisions[i] = revision;
        if (committed) {
            *committed = version;
        }
        if (a->changed) {
            a->changed(a->listener_ctx, FABRIC_AUTOMATION_RULES);
        }
        wake(a, UINT32_MAX);
        xSemaphoreGive(a->mutex);
    }
done:
    xSemaphoreGive(a->storage_mutex);
    destroy(r);
    return err;
}
esp_err_t fabric_automation_rule_create(fabric_automation_handle_t a, const char *body, fabric_automation_rule_version_t *out,
                                        char *msg, size_t size)
{
    if (!body || !out || !msg || !size) {
        return ESP_ERR_INVALID_ARG;
    }
    return write_rule(a, (fabric_automation_rule_version_t){0}, body, out, msg, size);
}

esp_err_t fabric_automation_rule_update(fabric_automation_handle_t a, fabric_automation_rule_version_t expected,
                                        const char *body, fabric_automation_rule_version_t *out, char *msg, size_t size)
{
    if (!expected.id || !expected.revision || !body || !out || !msg || !size) {
        return ESP_ERR_INVALID_ARG;
    }
    return write_rule(a, expected, body, out, msg, size);
}

esp_err_t fabric_automation_rule_remove(fabric_automation_handle_t a, fabric_automation_rule_version_t expected)
{
    if (!expected.id || !expected.revision) {
        return ESP_ERR_INVALID_ARG;
    }
    return write_rule(a, expected, NULL, NULL, NULL, 0);
}

esp_err_t fabric_automation_hook_list(fabric_automation_handle_t a, char **out)
{
    return a ? hooks_json(a->hooks, a->hook_count, out) : ESP_ERR_INVALID_ARG;
}
esp_err_t fabric_automation_init(fabric_handle_t manager, const fabric_automation_hook_t *hooks, size_t count,
                                 fabric_automation_handle_t *out)
{
    if (!manager || !out || !hooks_valid(hooks, count)) {
        return ESP_ERR_INVALID_ARG;
    }
    fabric_automation_handle_t a = calloc(1, sizeof(*a));
    if (!a) {
        return ESP_ERR_NO_MEM;
    }
    a->manager = manager;
    a->hooks = hooks;
    a->hook_count = count;
    a->trace = fabric_calloc(1, sizeof(*a->trace));
    a->runner = automation_runner_create(a->manager, actions_finished, action_done, a);
    a->mutex = xSemaphoreCreateMutex();
    a->storage_mutex = xSemaphoreCreateMutex();
    a->done = xSemaphoreCreateBinary();
    esp_err_t err = a->trace && a->runner && a->mutex && a->storage_mutex && a->done ? nvs_flash_init_partition("rules")
                                                                                     : ESP_ERR_NO_MEM;
    if (err == ESP_OK) {
        err = nvs_open_from_partition("rules", "automation", NVS_READWRITE, &a->storage);
    }
    for (uint32_t i = 0; i < SLOT_COUNT && err == ESP_OK; i++) {
        stored_rule_t *record = NULL;
        err = load_record(a, i, &record);
        if (!record) {
            continue;
        }
        a->revisions[i] = record->version.revision;
        if (record->version.id) {
            char msg[96];
            err = prepare(a, record->json, false, &a->slots[i], msg, sizeof(msg));
            if (err == ESP_OK) {
                a->slots[i]->id = record->version.id;
            }
        }
        free(record);
    }
    if (err == ESP_OK && xTaskCreate(worker, "fabric_rules", 12288, a, 4, &a->worker) != pdPASS) {
        err = ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK) {
        err = weather_start(weather_changed, a, &a->weather);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_instance_register(NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, clock_synchronized, a,
                                                  &a->clock_handler);
    }
    if (err == ESP_OK) {
        err = fabric_listener_add(manager, devices_changed, a);
    }
    if (err != ESP_OK) {
        fabric_automation_deinit(a);
        return err;
    }
    wake(a, UINT32_MAX);
    *out = a;
    return ESP_OK;
}
esp_err_t fabric_automation_rule_list(fabric_automation_handle_t a, char **out)
{
    if (!a || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    fabric_json_output_t list;
    fabric_json_begin(&list, 256);
    fabric_json_raw(&list, "[");
    esp_err_t err = ESP_OK;
    bool comma = false;
    xSemaphoreTake(a->storage_mutex, portMAX_DELAY);
    for (uint32_t i = 0; list.data && i < SLOT_COUNT && err == ESP_OK; i++) {
        if (!a->slots[i]) {
            continue;
        }
        stored_rule_t *r = NULL;
        err = load_record(a, i, &r);
        if (!r) {
            if (err == ESP_OK) {
                err = ESP_ERR_INVALID_STATE;
            }
            break;
        }
        const char *json = r->json;
        while (isspace((uint8_t)*json)) {
            json++;
        }
        // Definitions have been validated as nonempty objects on write/restore.
        char prefix[96];
        snprintf(prefix, sizeof(prefix), "%s{\"rule_id\":%" PRIu32 ",\"revision\":%" PRIu32 ",", comma ? "," : "",
                 r->version.id, r->version.revision);
        fabric_json_raw(&list, prefix);
        fabric_json_raw(&list, json + 1);
        comma = true;
        free(r);
    }
    xSemaphoreGive(a->storage_mutex);
    fabric_json_raw(&list, "]");
    if (err != ESP_OK) {
        free(list.data);
        return err;
    }
    *out = list.data;
    return *out ? ESP_OK : ESP_ERR_NO_MEM;
}
esp_err_t fabric_automation_weather_read(fabric_automation_handle_t a, char **out)
{
    if (!a || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = weather_json(a->weather);
    return *out ? ESP_OK : ESP_ERR_NO_MEM;
}
esp_err_t fabric_automation_weather_location_set(fabric_automation_handle_t a, const fabric_automation_weather_location_t *loc)
{
    return a ? weather_set_location(a->weather, loc) : ESP_ERR_INVALID_ARG;
}
static esp_err_t traces_json(fabric_automation_handle_t a, uint32_t id, char **out)
{
    if (!a || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(a->mutex, portMAX_DELAY);
    esp_err_t err = automation_trace_json(a->trace, id, out);
    xSemaphoreGive(a->mutex);
    return err;
}
esp_err_t fabric_automation_trace_list(fabric_automation_handle_t a, char **out)
{
    return traces_json(a, 0, out);
}
esp_err_t fabric_automation_trace_read(fabric_automation_handle_t a, uint32_t id, char **out)
{
    return id ? traces_json(a, id, out) : ESP_ERR_INVALID_ARG;
}
void fabric_automation_listener_set(fabric_automation_handle_t a, fabric_automation_listener_cb_t notify, void *user_ctx)
{
    xSemaphoreTake(a->mutex, portMAX_DELAY);
    a->changed = notify;
    a->listener_ctx = user_ctx;
    xSemaphoreGive(a->mutex);
}
void fabric_automation_deinit(fabric_automation_handle_t a)
{
    if (!a) {
        return;
    }
    if (a->clock_handler) {
        esp_event_handler_instance_unregister(NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, a->clock_handler);
    }
    if (a->worker) {
        fabric_listener_remove(a->manager, devices_changed, a);
        xSemaphoreTake(a->mutex, portMAX_DELAY);
        a->stop = true;
        xSemaphoreGive(a->mutex);
        wake(a, UINT32_MAX);
        xSemaphoreTake(a->done, portMAX_DELAY);
    }
    weather_stop(a->weather);
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        destroy(a->slots[i]);
    }
    if (a->storage) {
        nvs_close(a->storage);
    }
    automation_runner_delete(a->runner);
    free(a->trace);
    if (a->mutex) {
        vSemaphoreDelete(a->mutex);
    }
    if (a->storage_mutex) {
        vSemaphoreDelete(a->storage_mutex);
    }
    if (a->done) {
        vSemaphoreDelete(a->done);
    }
    free(a);
}
