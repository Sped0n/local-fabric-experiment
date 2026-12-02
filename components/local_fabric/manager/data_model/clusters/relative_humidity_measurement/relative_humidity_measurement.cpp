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
    bool reported;
    bool is_null;
    uint16_t hundredths_percent;
};
static_assert(sizeof(state) <= MANAGER_CLUSTER_STATE_MAX);
CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, data_model::cluster_state *storage)
{
    if (attribute_id != UINT32_C(0x0000))
        return CHIP_ERROR_NOT_FOUND;
    chip::app::DataModel::Nullable<uint16_t> value;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, value));
    VerifyOrReturnError(value.IsNull() || value.Value() <= 10000, CHIP_ERROR_INVALID_ARGUMENT);
    auto &current = *reinterpret_cast<state *>(storage->bytes);
    current.reported = true;
    current.is_null = value.IsNull();
    current.hundredths_percent = value.IsNull() ? 0 : value.Value();
    return CHIP_NO_ERROR;
}
property_value property(const cluster_state &storage, unsigned)
{
    const auto &s = *reinterpret_cast<const state *>(storage.bytes);
    return {.name = "humidity_percent",
            .unit = "percent",
            .type = s.reported && !s.is_null ? property_type::number : property_type::unknown,
            .number = std::round((s.hundredths_percent / 100.0) * 10) / 10};
}
esp_err_t encode_json(const data_model::cluster_state *storage, cJSON *properties, cJSON *)
{
    const auto v = property(*storage, 0);
    esp_err_t err = json::number_property(
        properties, v.name, v.type == property_type::number ? cJSON_CreateNumber(v.number) : cJSON_CreateNull(), v.unit,
        0, 100, 10);
    return err;
}
} // namespace
const data_model::cluster_adapter adapter = {.key = "relative_humidity_measurement",
                                             .cluster_id = kClusterId,
                                             .decode_attribute = decode_attribute,
                                             .encode_json = encode_json,
                                             .property = property};
} // namespace data_model::clusters::relative_humidity_measurement
