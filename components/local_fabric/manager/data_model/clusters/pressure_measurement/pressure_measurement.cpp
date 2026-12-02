#include "pressure_measurement.h"
#include <app/data-model/Decode.h>
#include <app/data-model/Nullable.h>
#include <cmath>
#include <cstring>
#include "manager/data_model/cluster.h"

namespace data_model::clusters::pressure_measurement {
namespace {
struct measurement {
    bool known;
    int16_t hectopascals; // Matter MeasuredValue is in tenths of a kPa (= hPa).
};
CHIP_ERROR decode(uint32_t id, chip::TLV::TLVReader &reader, cluster_state *state)
{
    if (id != 0)
        return CHIP_ERROR_NOT_FOUND;
    chip::app::DataModel::Nullable<int16_t> value;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, value));
    measurement m = {};
    if (!value.IsNull()) {
        m.known = true;
        m.hectopascals = value.Value();
    }
    memcpy(state->bytes, &m, sizeof(m));
    return CHIP_NO_ERROR;
}
property_value property(const cluster_state &storage, unsigned)
{
    measurement m;
    memcpy(&m, storage.bytes, sizeof(m));
    return {.name = "pressure_hpa",
            .unit = "hectopascals",
            .type = m.known ? property_type::number : property_type::unknown,
            .number = double(m.hectopascals)};
}
esp_err_t encode(const cluster_state *storage, cJSON *properties, cJSON *)
{
    const auto v = property(*storage, 0);
    return json::number_property(properties, v.name,
                                 v.type == property_type::number ? cJSON_CreateNumber(v.number) : cJSON_CreateNull(),
                                 v.unit, -32767, 32767, 1);
}
} // namespace
const cluster_adapter adapter = {"pressure_measurement", 0x0403, decode, encode, nullptr, property};
} // namespace data_model::clusters::pressure_measurement
