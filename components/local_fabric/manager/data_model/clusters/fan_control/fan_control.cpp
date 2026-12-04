/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fan_control.h"

#include "esp_check.h"

#include <app/data-model/Decode.h>
#include <app/data-model/Nullable.h>

#include <cmath>
#include <cstring>

namespace data_model::clusters::fan_control {
namespace {

constexpr uint32_t kClusterId = UINT32_C(0x0202);
constexpr uint32_t kFanMode = UINT32_C(0x0000);
constexpr uint32_t kFanModeSequence = UINT32_C(0x0001);
constexpr uint32_t kPercentSetting = UINT32_C(0x0002);

enum : uint8_t {
    kModeReported = 1 << 0,
    kSettingKnown = 1 << 1,
    kSequenceReported = 1 << 2,
};

struct state {
    uint8_t flags;
    uint8_t mode;
    uint8_t setting;
    uint8_t sequence;
};
static_assert(sizeof(state) <= MANAGER_CLUSTER_STATE_MAX);

const char *mode_name(uint8_t mode)
{
    static constexpr const char *names[] = {"off", "low", "medium", "high", "on", "auto", "smart"};
    return mode < sizeof(names) / sizeof(names[0]) ? names[mode] : "unknown";
}

bool mode_value(const char *name, uint8_t *out_mode)
{
    for (uint8_t mode = 0; mode <= 6; ++mode) {
        if (!strcmp(name, mode_name(mode))) {
            *out_mode = mode;
            return true;
        }
    }
    return false;
}

bool mode_supported(const state &current, uint8_t mode)
{
    if (!(current.flags & kSequenceReported) || current.sequence > 5) {
        return false;
    }
    if (mode == 0) {
        return true;
    }
    if (mode == 1) {
        return current.sequence <= 3;
    }
    if (mode == 2) {
        return current.sequence == 0 || current.sequence == 2;
    }
    if (mode == 3) {
        return true;
    }
    if (mode == 5) {
        return current.sequence == 2 || current.sequence == 3 || current.sequence == 4;
    }
    return false;
}

CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, cluster_state *storage)
{
    auto &current = *reinterpret_cast<state *>(storage->bytes);
    if (attribute_id == kFanModeSequence) {
        ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, current.sequence));
        VerifyOrReturnError(current.sequence <= 5, CHIP_ERROR_INVALID_ARGUMENT);
        current.flags |= kSequenceReported;
        return CHIP_NO_ERROR;
    }
    if (attribute_id == kFanMode) {
        ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, current.mode));
        VerifyOrReturnError(current.mode <= 6, CHIP_ERROR_INVALID_ARGUMENT);
        current.flags |= kModeReported;
        return CHIP_NO_ERROR;
    }
    if (attribute_id == kPercentSetting) {
        chip::app::DataModel::Nullable<uint8_t> value;
        ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, value));
        VerifyOrReturnError(value.IsNull() || value.Value() <= 100, CHIP_ERROR_INVALID_ARGUMENT);
        current.setting = value.IsNull() ? 0 : value.Value();
        current.flags = value.IsNull() ? current.flags & ~kSettingKnown : current.flags | kSettingKnown;
        return CHIP_NO_ERROR;
    }
    return CHIP_ERROR_NOT_FOUND;
}

property_value property(const cluster_state &storage, size_t i)
{
    const auto &s = *reinterpret_cast<const state *>(storage.bytes);
    if (i) {
        bool known = s.flags & kSettingKnown;
        return {.name = "percent",
                .unit = "percent",
                .type = known ? property_type::number : property_type::unknown,
                .actions = uint16_t(known),
                .number = double(s.setting)};
    }
    property_value v = {.name = "mode"};
    if (s.flags & kModeReported) {
        v.type = property_type::text;
        v.text = mode_name(s.mode);
        if (s.flags & kSequenceReported) {
            v.actions = 1;
            for (uint32_t j = 0; j < 7; j++) {
                if (mode_supported(s, j)) {
                    v.choices |= 1u << j;
                }
            }
        }
    }
    return v;
}
uint32_t mode_names(uint16_t mask, const char *(&names)[7])
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < 7; ++i) {
        if (mask & (1u << i)) {
            names[n++] = mode_name(i);
        }
    }
    return n;
}
esp_err_t describe_property(const cluster_state &, size_t index, const property_value &v, cJSON *out)
{
    if (index == 1) {
        return json::numeric_schema(out, 0, 100);
    }
    ESP_RETURN_ON_ERROR(json::enum_schema(out), "fan_control", "mode type");
    if (!v.actions) {
        return ESP_OK;
    }
    const char *names[7];
    const auto count = mode_names(v.choices, names);
    return json::set_enum_choices(out, cJSON_CreateStringArray(names, count));
}
esp_err_t describe_actions(const cluster_state &storage, cJSON *actions)
{
    const auto mode = property(storage, 0);
    if (mode.actions) {
        const char *names[7];
        const auto count = mode_names(mode.choices, names);
        auto *args = json::add_action(actions, "set_mode");
        if (!args) {
            return ESP_ERR_NO_MEM;
        }
        ESP_RETURN_ON_ERROR(json::add_string_argument(args, "mode", names, count), "fan_control", "mode argument");
    }
    if (!property(storage, 1).actions) {
        return ESP_OK;
    }
    auto *args = json::add_action(actions, "set_percent");
    return args ? json::add_integer_argument(args, "percent", 0, 100, "percent") : ESP_ERR_NO_MEM;
}

esp_err_t write(fabric_core_handle_t core, uint64_t node_id, uint16_t endpoint_id, uint32_t attribute_id,
                uint8_t number, fabric_completion_cb_t completion_cb, void *user_ctx)
{
    const fabric_core_attribute_path_t path = {
        .endpoint = {.node_id = node_id, .endpoint_id = endpoint_id},
        .cluster_id = kClusterId,
        .attribute_id = attribute_id,
    };
    const fabric_core_value_t value = {
        .type = FABRIC_CORE_VALUE_UNSIGNED,
        .data = {.unsigned_value = number},
    };
    return fabric_core_write_attribute(core, &path, &value, completion_cb, user_ctx);
}

esp_err_t invoke_action(fabric_core_handle_t core, uint64_t node_id, uint16_t endpoint_id, const cluster_state *storage,
                        const char *action, const cJSON *arguments, fabric_completion_cb_t completion_cb,
                        void *user_ctx)
{
    if (!core || !action) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!strcmp(action, "set_mode")) {
        const cJSON *mode = json::only(arguments, "mode");
        uint8_t value = 0;
        if (!cJSON_IsString(mode) || !mode_value(mode->valuestring, &value) ||
            !mode_supported(*reinterpret_cast<const state *>(storage->bytes), value)) {
            return ESP_ERR_INVALID_ARG;
        }
        return write(core, node_id, endpoint_id, kFanMode, value, completion_cb, user_ctx);
    }
    if (strcmp(action, "set_percent")) {
        return ESP_ERR_NOT_FOUND;
    }
    const auto &current = *reinterpret_cast<const state *>(storage->bytes);
    if (!(current.flags & kSettingKnown)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    int64_t percent = 0;
    if (!json::integer(json::only(arguments, "percent"), 0, 100, &percent)) {
        return ESP_ERR_INVALID_ARG;
    }
    return write(core, node_id, endpoint_id, kPercentSetting, static_cast<uint8_t>(percent), completion_cb, user_ctx);
}

} // namespace

const cluster_adapter adapter = {
    .key = "fan_control",
    .cluster_id = kClusterId,
    .decode_attribute = decode_attribute,
    .describe_property = describe_property,
    .describe_actions = describe_actions,
    .invoke_action = invoke_action,
    .property = property,
    .property_count = 2,
};

} // namespace data_model::clusters::fan_control
