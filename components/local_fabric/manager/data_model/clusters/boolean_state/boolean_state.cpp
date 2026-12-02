/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "boolean_state.h"
#include <app/data-model/Decode.h>

namespace data_model::clusters::boolean_state {
namespace {
constexpr uint32_t kClusterId = UINT32_C(0x0045);
using state = data_model::boolean_state;
static_assert(sizeof(state) <= MANAGER_CLUSTER_STATE_MAX);
CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, data_model::cluster_state *storage)
{
    if (attribute_id != UINT32_C(0x0000))
        return CHIP_ERROR_NOT_FOUND;
    auto &current = *reinterpret_cast<state *>(storage->bytes);
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, current.value));
    current.reported = true;
    return CHIP_NO_ERROR;
}
property_value property(const cluster_state &s, unsigned)
{
    return boolean_property(s, "state");
}
esp_err_t encode_json(const data_model::cluster_state *storage, cJSON *properties, cJSON *)
{
    const auto v = property(*storage, 0);
    return json::add_property(properties, v.name, "boolean",
                              v.type == property_type::boolean ? cJSON_CreateBool(v.number != 0) : cJSON_CreateNull());
}
} // namespace
const data_model::cluster_adapter adapter = {.key = "boolean_state",
                                             .cluster_id = kClusterId,
                                             .decode_attribute = decode_attribute,
                                             .encode_json = encode_json,
                                             .property = property};
} // namespace data_model::clusters::boolean_state
