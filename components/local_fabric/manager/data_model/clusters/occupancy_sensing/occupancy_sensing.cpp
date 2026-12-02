/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "occupancy_sensing.h"
#include <app/data-model/Decode.h>
#include <clusters/OccupancySensing/Attributes.h>

namespace data_model::clusters::occupancy_sensing {
namespace {
constexpr uint32_t kClusterId = UINT32_C(0x0406);
using state = data_model::boolean_state;
static_assert(sizeof(state) <= MANAGER_CLUSTER_STATE_MAX);
CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, data_model::cluster_state *storage)
{
    if (attribute_id != UINT32_C(0x0000))
        return CHIP_ERROR_NOT_FOUND;
    using namespace chip::app::Clusters::OccupancySensing;
    Attributes::Occupancy::TypeInfo::DecodableType value;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, value));
    VerifyOrReturnError((value.Raw() & ~UINT8_C(0x01)) == 0, CHIP_ERROR_INVALID_ARGUMENT);
    auto &current = *reinterpret_cast<state *>(storage->bytes);
    current.reported = true;
    current.value = value.Has(OccupancyBitmap::kOccupied);
    return CHIP_NO_ERROR;
}
property_value property(const cluster_state &s, unsigned)
{
    return boolean_property(s, "occupied");
}
esp_err_t encode_json(const data_model::cluster_state *storage, cJSON *properties, cJSON *)
{
    const auto v = property(*storage, 0);
    return json::add_property(properties, v.name, "boolean",
                              v.type == property_type::boolean ? cJSON_CreateBool(v.number != 0) : cJSON_CreateNull());
}
} // namespace
const data_model::cluster_adapter adapter = {.key = "occupancy_sensing",
                                             .cluster_id = kClusterId,
                                             .decode_attribute = decode_attribute,
                                             .encode_json = encode_json,
                                             .property = property};
} // namespace data_model::clusters::occupancy_sensing
