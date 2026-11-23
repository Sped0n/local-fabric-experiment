/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "private/json.h"
#include "private/manager.h"

#include <cmath>
#include <cstdio>
#include <memory>

namespace data_model::json {
namespace {

struct cjson_delete {
    void operator()(cJSON *value) const { cJSON_Delete(value); }
};
using json_owner = std::unique_ptr<cJSON, cjson_delete>;

// Schema field names are static adapter literals, never device-reported text.
bool add_owned(cJSON *object, const char *key, json_owner value)
{
    if (!object || !key || !value || !cJSON_AddItemToObjectCS(object, key, value.get())) {
        return false;
    }
    (void)value.release();
    return true;
}

json_owner argument(const char *type)
{
    json_owner value(cJSON_CreateObject());
    if (!value || !add_owned(value.get(), "type", json_owner(cJSON_CreateStringReference(type)))) {
        return {};
    }
    return value;
}

json_owner numeric_argument(const char *type, double minimum, double maximum, const char *unit)
{
    auto value = argument(type);
    if (!value || !add_owned(value.get(), "min", json_owner(cJSON_CreateNumber(minimum))) ||
        !add_owned(value.get(), "max", json_owner(cJSON_CreateNumber(maximum))) ||
        (unit && !add_owned(value.get(), "unit", json_owner(cJSON_CreateStringReference(unit))))) {
        return {};
    }
    return value;
}

cJSON *encode(const cluster_adapter &adapter, const cluster_state &state)
{
    cJSON *object = cJSON_CreateObject();
    cJSON *properties = object ? cJSON_AddObjectToObject(object, "properties") : nullptr;
    cJSON *actions = object ? cJSON_AddObjectToObject(object, "actions") : nullptr;
    if (!properties || !actions || adapter.encode_json(&state, properties, actions) != ESP_OK) {
        cJSON_Delete(object);
        return nullptr;
    }
    return object;
}

// Temporary encodings need only their children on the heap, not a serialized envelope.
struct comparison_view {
    cJSON properties{}, actions{};
    comparison_view() { properties.type = actions.type = cJSON_Object; }
    ~comparison_view()
    {
        cJSON_Delete(properties.child);
        cJSON_Delete(actions.child);
    }
    comparison_view(const comparison_view &) = delete;
    comparison_view &operator=(const comparison_view &) = delete;
};
} // namespace

unsigned record_public_changes(device_activity_t *activity, uint32_t device_id, uint16_t endpoint_id,
                               const cluster_adapter &adapter, const cluster_state &before, const cluster_state &after)
{
    comparison_view previous, current;
    if (adapter.encode_json(&before, &previous.properties, &previous.actions) != ESP_OK ||
        adapter.encode_json(&after, &current.properties, &current.actions) != ESP_OK)
        return FABRIC_DEVICE_STATE; // Keep state authoritative; readers can refresh.
    if (cJSON_Compare(&previous.properties, &current.properties, true) &&
        cJSON_Compare(&previous.actions, &current.actions, true))
        return 0;
    unsigned views = FABRIC_DEVICE_STATE; // Includes changed schema, available properties and command arguments.
    const cJSON *p;
    cJSON_ArrayForEach(p, &current.properties)
    {
        const cJSON *old_value = cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(&previous.properties, p->string), "value");
        const cJSON *value = cJSON_GetObjectItemCaseSensitive(p, "value");
        if (!old_value || cJSON_IsNull(old_value) || !value || cJSON_Compare(old_value, value, true))
            continue;
        device_activity_append(activity, device_id, endpoint_id, adapter.key, p);
        views |= FABRIC_DEVICE_ACTIVITY;
    }
    return views;
}

namespace {
void id_key(fabric_json_output_t *out, uint32_t id)
{
    char key[16];
    snprintf(key, sizeof(key), "\"%lu\":", (unsigned long)id);
    fabric_json_raw(out, key);
}
void write_endpoints(fabric_json_output_t *out, const device_set &set, const device &d)
{
    fabric_json_raw(out, ",\"endpoints\":{");
    for (size_t i = 0; out->data && i < d.endpoint_count; ++i) {
        const auto &ep = set.endpoints[d.first_endpoint + i];
        if (i)
            fabric_json_raw(out, ",");
        id_key(out, ep.endpoint_id);
        fabric_json_raw(out, "{\"name\":");
        fabric_json_string(out, ep.name);
        fabric_json_raw(out, ",\"clusters\":{");
        for (size_t j = 0; out->data && j < ep.cluster_count; ++j) {
            const auto &cl = set.clusters[ep.first_cluster + j];
            if (j)
                fabric_json_raw(out, ",");
            fabric_json_string(out, cl.adapter->key);
            fabric_json_raw(out, ":");
            json_owner value(encode(*cl.adapter, cl.state));
            fabric_json_value(out, value.get());
        }
        fabric_json_raw(out, "}}");
    }
    fabric_json_raw(out, "}");
}

enum class view { metadata, state, summary, detail };
void write_device(fabric_json_output_t *out, const device_set &set, const device &d, view fields)
{
    fabric_json_raw(out, "{");
    if (fields == view::summary || fields == view::detail) {
        fabric_json_raw(out, "\"device_id\":");
        fabric_json_number(out, d.id);
        fabric_json_raw(out, ",");
    }
    if (fields != view::state) {
        fabric_json_raw(out, "\"type\":");
        fabric_json_string(out, d.type);
        fabric_json_raw(out, ",\"name\":");
        fabric_json_string(out, d.name);
        fabric_json_raw(out, ",\"room\":");
        fabric_json_string(out, d.room);
    }
    if (fields != view::metadata) {
        if (fields != view::state)
            fabric_json_raw(out, ",");
        fabric_json_raw(out, d.online ? "\"online\":true" : "\"online\":false");
        if (fields != view::summary)
            write_endpoints(out, set, d);
    }
    fabric_json_raw(out, "}");
}
} // namespace

char *list(const device_set &set, bool detailed)
{
    fabric_json_output_t out;
    fabric_json_begin(&out, 32 + set.device_count * 100);
    fabric_json_raw(&out, "{\"devices\":[");
    for (size_t i = 0; out.data && i < set.device_count; ++i) {
        if (i)
            fabric_json_raw(&out, ",");
        write_device(&out, set, set.devices[i], detailed ? view::detail : view::summary);
    }
    fabric_json_raw(&out, "]}");
    return out.data;
}
char *devices(const device_set &set, fabric_device_view_t which)
{
    const bool state = which == FABRIC_DEVICE_STATE;
    fabric_json_output_t out;
    fabric_json_begin(&out, 32 + set.device_count * 80 + (state ? set.cluster_count * 240 : 0));
    fabric_json_raw(&out, "{\"devices\":{");
    for (size_t i = 0; out.data && i < set.device_count; ++i) {
        if (i)
            fabric_json_raw(&out, ",");
        id_key(&out, set.devices[i].id);
        write_device(&out, set, set.devices[i], state ? view::state : view::metadata);
    }
    fabric_json_raw(&out, "}}");
    return out.data;
}
char *detail(const device_set &set, const device &value)
{
    fabric_json_output_t out;
    size_t clusters = 0;
    for (size_t i = 0; i < value.endpoint_count; ++i) clusters += set.endpoints[value.first_endpoint + i].cluster_count;
    fabric_json_begin(&out, 160 + clusters * 256);
    write_device(&out, set, value, view::detail);
    return out.data;
}

esp_err_t add_property(cJSON *properties, const char *key, const char *type, cJSON *value, const char *unit)
{
    json_owner owned_value(value);
    json_owner property(cJSON_CreateObject());
    if (!property || !add_owned(property.get(), "type", json_owner(cJSON_CreateStringReference(type))) ||
        !add_owned(property.get(), "value", std::move(owned_value)) ||
        (unit && !add_owned(property.get(), "unit", json_owner(cJSON_CreateStringReference(unit))))) {
        return ESP_ERR_NO_MEM;
    }
    return add_owned(properties, key, std::move(property)) ? ESP_OK : ESP_ERR_NO_MEM;
}

// Normalize once: the editor, rule evaluator and resource readers see the same grid.
esp_err_t number_property(cJSON *properties, const char *key, cJSON *value, const char *unit, double min, double max,
                          unsigned scale)
{
    if (cJSON_IsNumber(value))
        cJSON_SetNumberValue(value, std::round(value->valuedouble * scale) / scale);
    esp_err_t err = add_property(properties, key, "number", value, unit);
    if (err != ESP_OK)
        return err;
    cJSON *p = cJSON_GetObjectItemCaseSensitive(properties, key);
    return add_owned(p, "min", json_owner(cJSON_CreateNumber(min))) &&
            add_owned(p, "max", json_owner(cJSON_CreateNumber(max))) &&
            add_owned(p, "step", json_owner(cJSON_CreateNumber(1.0 / scale)))
        ? ESP_OK
        : ESP_ERR_NO_MEM;
}
esp_err_t set_enum_choices(cJSON *properties, const char *key, cJSON *choices)
{
    return add_owned(cJSON_GetObjectItemCaseSensitive(properties, key), "enum", json_owner(choices)) ? ESP_OK
                                                                                                     : ESP_ERR_NO_MEM;
}

cJSON *add_action(cJSON *actions, const char *key)
{
    json_owner action(cJSON_CreateObject());
    json_owner arguments(cJSON_CreateObject());
    if (!action || !arguments || !add_owned(action.get(), "arguments", std::move(arguments))) {
        return nullptr;
    }
    cJSON *view = cJSON_GetObjectItemCaseSensitive(action.get(), "arguments");
    if (!add_owned(actions, key, std::move(action)))
        return nullptr;
    return view;
}

esp_err_t add_boolean_argument(cJSON *arguments, const char *key)
{
    return add_owned(arguments, key, argument("boolean")) ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t add_integer_argument(cJSON *arguments, const char *key, int32_t minimum, int32_t maximum, const char *unit)
{
    auto value = numeric_argument("integer", minimum, maximum, unit);
    return add_owned(arguments, key, std::move(value)) ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t add_number_argument(cJSON *arguments, const char *key, double minimum, double maximum, double step,
                              const char *unit)
{
    auto value = numeric_argument("number", minimum, maximum, unit);
    if (!value || !cJSON_AddNumberToObject(value.get(), "step", step))
        return ESP_ERR_NO_MEM;
    return add_owned(arguments, key, std::move(value)) ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t add_string_argument(cJSON *arguments, const char *key, const char *const *values, size_t value_count)
{
    auto value = argument("string");
    json_owner values_json(cJSON_CreateArray());
    if (!value || !values_json)
        return ESP_ERR_NO_MEM;
    for (size_t index = 0; index < value_count; ++index) {
        json_owner item(cJSON_CreateString(values[index]));
        if (!item || !cJSON_AddItemToArray(values_json.get(), item.get())) {
            return ESP_ERR_NO_MEM;
        }
        item.release();
    }
    if (!add_owned(value.get(), "enum", std::move(values_json))) {
        return ESP_ERR_NO_MEM;
    }
    return add_owned(arguments, key, std::move(value)) ? ESP_OK : ESP_ERR_NO_MEM;
}

const cJSON *only(const cJSON *object, const char *key)
{
    if (!cJSON_IsObject(object) || !object->child || object->child->next) {
        return nullptr;
    }
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    return value == object->child ? value : nullptr;
}

bool integer(const cJSON *value, int64_t minimum, int64_t maximum, int64_t *out_value)
{
    if (!cJSON_IsNumber(value) || !out_value || !std::isfinite(value->valuedouble) ||
        std::floor(value->valuedouble) != value->valuedouble || value->valuedouble < static_cast<double>(minimum) ||
        value->valuedouble > static_cast<double>(maximum)) {
        return false;
    }
    *out_value = static_cast<int64_t>(value->valuedouble);
    return true;
}

bool number(const cJSON *value, double minimum, double maximum, double *out_value)
{
    if (!cJSON_IsNumber(value) || !out_value || !std::isfinite(value->valuedouble) || value->valuedouble < minimum ||
        value->valuedouble > maximum) {
        return false;
    }
    *out_value = value->valuedouble;
    return true;
}

} // namespace data_model::json
