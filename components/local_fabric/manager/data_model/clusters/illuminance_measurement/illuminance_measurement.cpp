/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "illuminance_measurement.h"
#include <app/data-model/Decode.h>
#include <app/data-model/Nullable.h>
#include <cmath>

namespace data_model::clusters::illuminance_measurement {
namespace {
constexpr uint32_t kClusterId = UINT32_C(0x0400);
struct state {
    bool known;
    uint16_t measured_value;
};
static_assert(sizeof(state) <= MANAGER_CLUSTER_STATE_MAX);
CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, data_model::cluster_state *storage)
{
    if (attribute_id != UINT32_C(0x0000)) {
        return CHIP_ERROR_NOT_FOUND;
    }
    chip::app::DataModel::Nullable<uint16_t> value;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, value));
    auto &current = *reinterpret_cast<state *>(storage->bytes);
    current.known = !value.IsNull();
    current.measured_value = value.IsNull() ? 0 : value.Value();
    return CHIP_NO_ERROR;
}
property_value property(const cluster_state &storage, size_t)
{
    const auto &s = *reinterpret_cast<const state *>(storage.bytes);
    return {.name = "illuminance_lux",
            .unit = "lux",
            .type = s.known ? property_type::number : property_type::unknown,
            .number = s.measured_value == 0 ? 0 : std::round(std::pow(10.0, (s.measured_value - 1.0) / 10000.0))};
}
esp_err_t describe_property(const cluster_state &, size_t, const property_value &, cJSON *out)
{
    return json::numeric_schema(out, 0, 3575197);
}
} // namespace
const data_model::cluster_adapter adapter = {.key = "illuminance_measurement",
                                             .cluster_id = kClusterId,
                                             .decode_attribute = decode_attribute,
                                             .describe_property = describe_property,
                                             .property = property};
} // namespace data_model::clusters::illuminance_measurement
