#include "trace.h"
#include <stdio.h>
#include <string.h>
#include "private/json.h"
#include "private/utf8.h"

#define CAPACITY CONFIG_FABRIC_AUTOMATION_ACTIVITY_CAPACITY
void automation_trace_append(automation_trace_ring_t *h, const automation_trace_start_t *start, int64_t end_us,
                             uint32_t rule_id, unsigned slot, const char *title, const char *outcome,
                             const char *reason)
{
    automation_trace_record_t *r = &h->finished[h->next];
    r->start = *start;
    r->rule_id = rule_id;
    r->slot = slot + 1;
    r->elapsed_ms = (end_us - start->start_us) / 1000;
    r->outcome = outcome;
    fabric_utf8_copy(r->title, sizeof(r->title), title);
    fabric_utf8_copy(r->reason, sizeof(r->reason), reason);
    h->next = (h->next + 1) % CAPACITY;
    if (h->count < CAPACITY)
        ++h->count;
}
static void record_json(fabric_json_output_t *out, const automation_trace_record_t *r)
{
    fabric_json_raw(out, "{\"id\":");
    fabric_json_number(out, r->start.id);
    fabric_json_raw(out, ",\"rule_id\":");
    fabric_json_number(out, r->rule_id);
    fabric_json_raw(out, ",\"slot\":");
    fabric_json_number(out, r->slot);
    fabric_json_raw(out, ",\"title\":");
    fabric_json_string(out, r->title);
    fabric_json_raw(out, ",\"trigger\":");
    fabric_json_string(out, r->start.trigger);
    fabric_json_raw(out, ",\"uptime_ms\":");
    fabric_json_number(out, r->start.start_us / 1000);
    if (r->start.wall) {
        fabric_json_raw(out, ",\"time\":");
        fabric_json_number(out, r->start.wall);
    }
    fabric_json_raw(out, ",\"elapsed_ms\":");
    fabric_json_number(out, r->elapsed_ms);
    fabric_json_raw(out, ",\"outcome\":");
    fabric_json_string(out, r->outcome);
    if (r->reason[0]) {
        fabric_json_raw(out, ",\"reason\":");
        fabric_json_string(out, r->reason);
    }
    fabric_json_raw(out, "}");
}
esp_err_t automation_trace_json(const automation_trace_ring_t *h, uint32_t id, char **out)
{
    *out = NULL;
    fabric_json_output_t json;
    if (!id) {
        fabric_json_begin(&json, 48 + 192 * h->count);
        fabric_json_raw(&json, "{\"capacity\":");
        fabric_json_number(&json, CAPACITY);
        fabric_json_raw(&json, ",\"finished\":[");
    }
    for (unsigned i = 0; i < h->count; ++i) {
        const automation_trace_record_t *r = &h->finished[(h->next + CAPACITY - 1 - i) % CAPACITY];
        if (id) {
            if (r->start.id != id)
                continue;
            fabric_json_begin(&json, 256);
            record_json(&json, r);
            *out = json.data;
            return *out ? ESP_OK : ESP_ERR_NO_MEM;
        }
        if (i)
            fabric_json_raw(&json, ",");
        record_json(&json, r);
    }
    if (id)
        return ESP_ERR_NOT_FOUND;
    fabric_json_raw(&json, "]}");
    *out = json.data;
    return *out ? ESP_OK : ESP_ERR_NO_MEM;
}
