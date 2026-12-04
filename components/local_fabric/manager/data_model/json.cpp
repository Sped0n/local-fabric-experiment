/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <cinttypes>
#include "private/json.h"
#include "manager/manager.h"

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

void write_cluster(fabric_json_output_t *out, const cluster &cl)
{
    cJSON properties{.type = cJSON_Object}, actions{.type = cJSON_Object};
    if (encode_cluster(*cl.adapter, cl.state, &properties, &actions) == ESP_OK) {
        fabric_json_raw(out, "{\"properties\":");
        fabric_json_value(out, &properties);
        fabric_json_raw(out, ",\"actions\":");
        fabric_json_value(out, &actions);
        fabric_json_raw(out, "}");
    } else {
        fabric_json_value(out, nullptr); // Discard the partial response.
    }
    cJSON_Delete(properties.child);
    cJSON_Delete(actions.child);
}

void id_key(fabric_json_output_t *out, uint32_t id)
{
    char key[16];
    snprintf(key, sizeof(key), "\"%" PRIu32 "\":", id);
    fabric_json_raw(out, key);
}
void write_endpoints(fabric_json_output_t *out, const device_set &set, const device &d)
{
    fabric_json_raw(out, ",\"endpoints\":{");
    for (size_t i = 0; out->data && i < d.endpoint_count; ++i) {
        const auto &ep = set.endpoints[d.first_endpoint + i];
        if (i) {
            fabric_json_raw(out, ",");
        }
        id_key(out, ep.endpoint_id);
        fabric_json_raw(out, "{\"name\":");
        fabric_json_string(out, ep.name);
        fabric_json_raw(out, ",\"clusters\":{");
        for (size_t j = 0; out->data && j < ep.cluster_count; ++j) {
            const auto &cl = set.clusters[ep.first_cluster + j];
            if (j) {
                fabric_json_raw(out, ",");
            }
            fabric_json_string(out, cl.adapter->key);
            fabric_json_raw(out, ":");
            write_cluster(out, cl);
        }
        fabric_json_raw(out, "}}");
    }
    fabric_json_raw(out, "}");
}

enum class view { metadata, state, detail };
void write_device(fabric_json_output_t *out, const device_set &set, const device &d, view fields)
{
    fabric_json_raw(out, "{");
    if (fields == view::detail) {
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
        if (fields != view::state) {
            fabric_json_raw(out, ",");
        }
        fabric_json_raw(out, d.online ? "\"online\":true" : "\"online\":false");
        write_endpoints(out, set, d);
    }
    fabric_json_raw(out, "}");
}
} // namespace

char *devices(const device_set &set, fabric_device_view_t which)
{
    const bool state = which == FABRIC_DEVICE_STATE;
    fabric_json_output_t out;
    fabric_json_begin(&out, 32 + set.device_count * 80 + (state ? set.cluster_count * 240 : 0));
    fabric_json_raw(&out, "{\"devices\":{");
    for (size_t i = 0; out.data && i < set.device_count; ++i) {
        if (i) {
            fabric_json_raw(&out, ",");
        }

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
    for (size_t i = 0; i < value.endpoint_count; ++i) {
        clusters += set.endpoints[value.first_endpoint + i].cluster_count;
    }
    fabric_json_begin(&out, 160 + clusters * 256);
    write_device(&out, set, value, view::detail);
    return out.data;
}

cJSON *scalar(const property_value &value)
{
    switch (value.type) {
    case property_type::unknown: return cJSON_CreateNull();
    case property_type::boolean: return cJSON_CreateBool(value.boolean);
    case property_type::number: return cJSON_CreateNumber(value.number);
    case property_type::text: return cJSON_CreateString(value.text);
    }
    return nullptr;
}

cJSON *descriptor(const cluster_adapter &adapter, const cluster_state &state, size_t index,
                  const property_value &value, bool online)
{
    json_owner p(cJSON_CreateObject());
    if (!p || adapter.describe_property(state, index, value, p.get()) != ESP_OK ||
        !add_owned(p.get(), "value", json_owner(online ? scalar(value) : cJSON_CreateNull())) ||
        (value.unit && !add_owned(p.get(), "unit", json_owner(cJSON_CreateStringReference(value.unit))))) {
        return nullptr;
    }
    return p.release();
}

esp_err_t encode_cluster(const cluster_adapter &adapter, const cluster_state &state, cJSON *properties, cJSON *actions)
{
    for (size_t i = 0; i < adapter.property_count; ++i) {
        const auto v = adapter.property(state, i);
        if (!v.name) {
            continue; // Unsupported capability, not an unknown reading.
        }
        if (!add_owned(properties, v.name, json_owner(descriptor(adapter, state, i, v, true)))) {
            return ESP_ERR_NO_MEM;
        }
    }
    return adapter.describe_actions ? adapter.describe_actions(state, actions) : ESP_OK;
}

esp_err_t boolean_schema(const cluster_state &, size_t, const property_value &, cJSON *out)
{
    return add_owned(out, "type", json_owner(cJSON_CreateStringReference("boolean"))) ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t numeric_schema(cJSON *out, double min, double max, double step)
{
    return add_owned(out, "type", json_owner(cJSON_CreateStringReference("number"))) &&
            add_owned(out, "min", json_owner(cJSON_CreateNumber(min))) &&
            add_owned(out, "max", json_owner(cJSON_CreateNumber(max))) &&
            add_owned(out, "step", json_owner(cJSON_CreateNumber(step))) ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t enum_schema(cJSON *out)
{
    return add_owned(out, "type", json_owner(cJSON_CreateStringReference("enum"))) ? ESP_OK : ESP_ERR_NO_MEM;
}
esp_err_t set_enum_choices(cJSON *descriptor, cJSON *choices)
{
    return add_owned(descriptor, "enum", json_owner(choices)) ? ESP_OK : ESP_ERR_NO_MEM;
}

cJSON *add_action(cJSON *actions, const char *key)
{
    json_owner action(cJSON_CreateObject());
    json_owner arguments(cJSON_CreateObject());
    if (!action || !arguments || !add_owned(action.get(), "arguments", std::move(arguments))) {
        return nullptr;
    }
    cJSON *view = cJSON_GetObjectItemCaseSensitive(action.get(), "arguments");
    if (!add_owned(actions, key, std::move(action))) {
        return nullptr;
    }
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
    if (!value || !cJSON_AddNumberToObject(value.get(), "step", step)) {
        return ESP_ERR_NO_MEM;
    }
    return add_owned(arguments, key, std::move(value)) ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t add_string_argument(cJSON *arguments, const char *key, const char *const *values, size_t value_count)
{
    auto value = argument("string");
    json_owner values_json(cJSON_CreateArray());
    if (!value || !values_json) {
        return ESP_ERR_NO_MEM;
    }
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
