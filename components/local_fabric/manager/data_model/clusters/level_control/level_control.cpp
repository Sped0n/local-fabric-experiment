/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "level_control.h"

#include "esp_check.h"

#include <app/data-model/Decode.h>
#include <app/data-model/Nullable.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace data_model::clusters::level_control {
namespace {

constexpr uint32_t kClusterId = UINT32_C(0x0008);
constexpr uint32_t kCurrentLevelAttributeId = UINT32_C(0x0000);

struct state {
    bool reported;
    bool is_null;
    uint8_t level;
};
static_assert(sizeof(state) <= MANAGER_CLUSTER_STATE_MAX);

CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, data_model::cluster_state *storage)
{
    if (attribute_id != kCurrentLevelAttributeId)
        return CHIP_ERROR_NOT_FOUND;
    chip::app::DataModel::Nullable<uint8_t> level;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, level));
    VerifyOrReturnError(level.IsNull() || (level.Value() >= 1 && level.Value() <= 254), CHIP_ERROR_INVALID_ARGUMENT);
    auto &current = *reinterpret_cast<state *>(storage->bytes);
    current.reported = true;
    current.is_null = level.IsNull();
    current.level = level.IsNull() ? 0 : level.Value();
    return CHIP_NO_ERROR;
}

property_value property(const cluster_state &storage, unsigned)
{
    const auto &s = *reinterpret_cast<const state *>(storage.bytes);
    return {.name = "level_percent",
            .unit = "percent",
            .type = s.reported && !s.is_null ? property_type::number : property_type::unknown,
            .number = double(std::max<uint32_t>(1, (uint32_t(s.level) * 100U + 127U) / 254U))};
}
esp_err_t encode_json(const data_model::cluster_state *storage, cJSON *properties, cJSON *actions)
{
    const auto v = property(*storage, 0);
    esp_err_t err = json::number_property(
        properties, v.name, v.type == property_type::number ? cJSON_CreateNumber(v.number) : cJSON_CreateNull(), v.unit,
        0, 100, 1);
    if (err != ESP_OK)
        return err;
    if (!actions)
        return ESP_OK;
    cJSON *arguments = json::add_action(actions, "set_level");
    if (!arguments)
        return ESP_ERR_NO_MEM;
    return json::add_integer_argument(arguments, "level_percent", 1, 100, "percent");
}

esp_err_t invoke_action(fabric_core_handle_t core, uint64_t node_id, uint16_t endpoint_id,
                        const data_model::cluster_state *, const char *action, const cJSON *arguments,
                        fabric_core_completion_cb_t completion_cb, void *user_ctx)
{
    if (!core || !action) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strcmp(action, "set_level"))
        return ESP_ERR_NOT_FOUND;
    int64_t percent = 0;
    if (!json::integer(json::only(arguments, "level_percent"), 1, 100, &percent)) {
        return ESP_ERR_INVALID_ARG;
    }
    const unsigned level =
        static_cast<unsigned>(std::max<long>(1L, std::lround(static_cast<double>(percent) * 254.0 / 100.0)));
    char command[96] = {};
    const int length = snprintf(command, sizeof(command), "{\"0:U8\":%u,\"1:NULL\":null,\"2:U8\":0,\"3:U8\":0}", level);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(command)) {
        return ESP_ERR_INVALID_SIZE;
    }
    const fabric_core_command_path_t path = {
        .endpoint = {.node_id = node_id, .endpoint_id = endpoint_id},
        .cluster_id = kClusterId,
        .command_id = UINT32_C(0x0004), // MoveToLevelWithOnOff
    };
    return fabric_core_invoke_command(core, &path, command, completion_cb, user_ctx);
}

} // namespace

const data_model::cluster_adapter adapter = {
    .key = "level_control",
    .cluster_id = kClusterId,
    .decode_attribute = decode_attribute,
    .encode_json = encode_json,
    .invoke_action = invoke_action,
    .property = property,
};

} // namespace data_model::clusters::level_control
