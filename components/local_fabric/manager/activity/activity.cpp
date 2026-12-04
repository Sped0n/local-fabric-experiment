#include <cstdlib>
#include "manager/manager.h"
#include "private/lock_guard.h"
#include "private/json.h"
#include "private/utf8.h"
#include "private/wall_time.h"

// Called under the manager lock. Only normalized public scalars reach the ring.
void manager::activity::append(device_activity_t *activity, uint32_t device, uint16_t endpoint, const char *cluster,
                            const data_model::property_value &property)
{
    auto &row = activity->entries[ring_append_index(&activity->ring, DEVICE_ACTIVITY_CAPACITY)];
    row = {};
    row.wall_ms = fabric_wall_time_ms();
    row.cluster = cluster;
    row.device = device;
    row.endpoint = endpoint;
    row.property = property.name;
    row.unit = property.unit;
    row.type = static_cast<uint8_t>(property.type);
    if (property.type == data_model::property_type::text) {
        row.truncated = fabric_utf8_copy(row.value.text, sizeof(row.value.text), property.text);
    } else if (property.type == data_model::property_type::number) {
        row.value.number = property.number;
    } else if (property.type == data_model::property_type::boolean) {
        row.value.boolean = property.boolean;
    }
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
    switch (static_cast<data_model::property_type>(e.type)) {
    case data_model::property_type::number:
        fabric_json_number(out, e.value.number);
        break;
    case data_model::property_type::text:
        fabric_json_string(out, e.value.text);
        break;
    case data_model::property_type::boolean:
        fabric_json_raw(out, e.value.boolean ? "true" : "false");
        break;
    default:
        fabric_json_raw(out, "null");
        break;
    }
    if (e.unit && e.unit[0]) {
        fabric_json_raw(out, ",\"unit\":");
        fabric_json_string(out, e.unit);
    }
    if (e.truncated) {
        fabric_json_raw(out, ",\"truncated\":true");
    }
    fabric_json_raw(out, ",\"time\":");
    fabric_json_number(out, e.wall_ms / 1000.0);
    fabric_json_raw(out, "}");
}
esp_err_t fabric_device_activity_list(fabric_handle_t manager, char **out)
{
    if (!manager || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = nullptr;
    uint32_t count;
    device_activity_entry_t *snapshot = nullptr;
    {
        fabric::lock_guard lock(manager->state_mutex);
        const auto &history = manager->activity;
        count = history.ring.count;
        if (count) {
            snapshot = static_cast<device_activity_entry_t *>(fabric_malloc(count * sizeof(*snapshot)));
            if (!snapshot) {
                return ESP_ERR_NO_MEM;
            }
            for (uint32_t i = 0; i < count; i++) {
                snapshot[i] = history.entries[ring_newest_index(&history.ring, DEVICE_ACTIVITY_CAPACITY, i)];
            }
        }
    }
    fabric_json_output_t json;
    fabric_json_begin(&json, 16 + 160 * count);
    fabric_json_raw(&json, "[");
    for (uint32_t i = 0; json.data && i < count; ++i) {
        if (i) {
            fabric_json_raw(&json, ",");
        }
        write_row(&json, snapshot[i]);
    }
    fabric_json_raw(&json, "]");
    free(snapshot);
    *out = json.data;
    return *out ? ESP_OK : ESP_ERR_NO_MEM;
}
