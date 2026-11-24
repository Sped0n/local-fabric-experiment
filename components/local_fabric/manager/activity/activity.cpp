#include "esp_timer.h"
#include <cstdlib>
#include "private/json.h"
#include "private/manager.h"
#include "private/utf8.h"

// Called under the manager lock. Only normalized public scalars reach the ring.
void device_activity_append(device_activity_t *activity, uint32_t device, uint16_t endpoint, const char *cluster,
                            const cJSON *property)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(property, "value");
    auto &row = activity->entries[activity->next];
    row = {};
    row.uptime_ms = esp_timer_get_time() / 1000;
    row.wall = time(nullptr);
    row.cluster = cluster;
    row.device = device;
    row.endpoint = endpoint;
    row.property = property->string;
    row.unit = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(property, "unit"));
    row.type = value->type & 0xff;
    if (cJSON_IsNumber(value))
        row.value.number = value->valuedouble;
    if (cJSON_IsString(value))
        row.truncated = fabric_utf8_copy(row.value.text, sizeof(row.value.text), value->valuestring);
    activity->next = (activity->next + 1) % DEVICE_ACTIVITY_CAPACITY;
    if (activity->count < DEVICE_ACTIVITY_CAPACITY)
        ++activity->count;
}

static void write_row(fabric_json_output_t *out, const device_activity_entry_t &e)
{
    fabric_json_raw(out, "{\"device\":");
    fabric_json_number(out, e.device);
    fabric_json_raw(out, ",\"endpoint\":");
    fabric_json_number(out, e.endpoint);
    fabric_json_raw(out, ",\"cluster\":");
    fabric_json_string(out, e.cluster);
    fabric_json_raw(out, ",\"property\":");
    fabric_json_string(out, e.property);
    fabric_json_raw(out, ",\"current\":");
    switch (e.type) {
    case cJSON_Number:
        fabric_json_number(out, e.value.number);
        break;
    case cJSON_String:
        fabric_json_string(out, e.value.text);
        break;
    case cJSON_True:
        fabric_json_raw(out, "true");
        break;
    case cJSON_False:
        fabric_json_raw(out, "false");
        break;
    default:
        fabric_json_raw(out, "null");
        break;
    }
    if (e.unit && e.unit[0]) {
        fabric_json_raw(out, ",\"unit\":");
        fabric_json_string(out, e.unit);
    }
    if (e.truncated)
        fabric_json_raw(out, ",\"truncated\":true");
    fabric_json_raw(out, ",\"uptime_ms\":");
    fabric_json_number(out, e.uptime_ms);
    if (e.wall >= 1577836800) {
        fabric_json_raw(out, ",\"time\":");
        fabric_json_number(out, e.wall);
    }
    fabric_json_raw(out, "}");
}
esp_err_t fabric_manager_activity_json(fabric_manager_handle_t manager, char **out)
{
    if (!manager || !out)
        return ESP_ERR_INVALID_ARG;
    *out = nullptr;
    auto *snapshot = static_cast<device_activity_t *>(fabric_malloc(sizeof(device_activity_t)));
    if (!snapshot)
        return ESP_ERR_NO_MEM;
    {
        data_model::lock_guard lock(manager->state_mutex);
        *snapshot = manager->activity;
    }
    fabric_json_output_t json;
    fabric_json_begin(&json, 16 + 160 * snapshot->count);
    fabric_json_raw(&json, "[");
    for (unsigned i = 0; json.data && i < snapshot->count; ++i) {
        if (i)
            fabric_json_raw(&json, ",");
        write_row(&json,
                  snapshot->entries[(snapshot->next + DEVICE_ACTIVITY_CAPACITY - 1 - i) % DEVICE_ACTIVITY_CAPACITY]);
    }
    fabric_json_raw(&json, "]");
    free(snapshot);
    *out = json.data;
    return *out ? ESP_OK : ESP_ERR_NO_MEM;
}
