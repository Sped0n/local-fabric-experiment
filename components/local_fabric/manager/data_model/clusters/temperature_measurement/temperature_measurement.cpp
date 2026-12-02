/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "temperature_measurement.h"
#include <app/data-model/Decode.h>
#include <app/data-model/Nullable.h>
#include <cmath>
#include <cstring>

namespace data_model::clusters::temperature_measurement {
namespace {
constexpr uint32_t kClusterId = UINT32_C(0x0402);
struct state {
    bool reported;
    bool is_null;
    int16_t hundredths_celsius;
};
static_assert(sizeof(state) <= MANAGER_CLUSTER_STATE_MAX);
CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, data_model::cluster_state *storage)
{
    if (attribute_id != UINT32_C(0x0000))
        return CHIP_ERROR_NOT_FOUND;
    chip::app::DataModel::Nullable<int16_t> value;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, value));
    VerifyOrReturnError(value.IsNull() || value.Value() >= -27315, CHIP_ERROR_INVALID_ARGUMENT);
    auto &current = *reinterpret_cast<state *>(storage->bytes);
    current.reported = true;
    current.is_null = value.IsNull();
    current.hundredths_celsius = value.IsNull() ? 0 : value.Value();
    return CHIP_NO_ERROR;
}
property_value property(const cluster_state &storage, unsigned)
{
    state m;
    memcpy(&m, storage.bytes, sizeof(m));
    return {.name = "temperature_celsius",
            .unit = "celsius",
            .type = m.reported && !m.is_null ? property_type::number : property_type::unknown,
            .number = std::round((m.hundredths_celsius / 100.0) * 10) / 10};
}
esp_err_t encode_json(const cluster_state *storage, cJSON *properties, cJSON *)
{
    const auto v = property(*storage, 0);
    return json::number_property(properties, v.name,
                                 v.type == property_type::number ? cJSON_CreateNumber(v.number) : cJSON_CreateNull(),
                                 v.unit, -273.2, 327.7, 10);
}
} // namespace
const data_model::cluster_adapter adapter = {.key = "temperature_measurement",
                                             .cluster_id = kClusterId,
                                             .decode_attribute = decode_attribute,
                                             .encode_json = encode_json,
                                             .property = property};
} // namespace data_model::clusters::temperature_measurement
