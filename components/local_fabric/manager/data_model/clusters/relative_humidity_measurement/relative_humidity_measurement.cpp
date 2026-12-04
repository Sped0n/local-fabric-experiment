/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "relative_humidity_measurement.h"
#include <app/data-model/Decode.h>
#include <app/data-model/Nullable.h>
#include <cmath>

namespace data_model::clusters::relative_humidity_measurement {
namespace {
constexpr uint32_t kClusterId = UINT32_C(0x0405);
struct state {
    bool known;
    uint16_t hundredths_percent;
};
static_assert(sizeof(state) <= MANAGER_CLUSTER_STATE_MAX);
CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, data_model::cluster_state *storage)
{
    if (attribute_id != UINT32_C(0x0000)) {
        return CHIP_ERROR_NOT_FOUND;
    }
    chip::app::DataModel::Nullable<uint16_t> value;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, value));
    VerifyOrReturnError(value.IsNull() || value.Value() <= 10000, CHIP_ERROR_INVALID_ARGUMENT);
    auto &current = *reinterpret_cast<state *>(storage->bytes);
    current.known = !value.IsNull();
    current.hundredths_percent = value.IsNull() ? 0 : value.Value();
    return CHIP_NO_ERROR;
}
property_value property(const cluster_state &storage, size_t)
{
    const auto &s = *reinterpret_cast<const state *>(storage.bytes);
    return {.name = "humidity_percent",
            .unit = "percent",
            .type = s.known ? property_type::number : property_type::unknown,
            .number = std::round((s.hundredths_percent / 100.0) * 10) / 10};
}
esp_err_t describe_property(const cluster_state &, size_t, const property_value &, cJSON *out)
{
    return json::numeric_schema(out, 0, 100, 0.1);
}
} // namespace
const data_model::cluster_adapter adapter = {.key = "relative_humidity_measurement",
                                             .cluster_id = kClusterId,
                                             .decode_attribute = decode_attribute,
                                             .describe_property = describe_property,
                                             .property = property};
} // namespace data_model::clusters::relative_humidity_measurement
