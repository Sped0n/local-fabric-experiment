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
CHIP_ERROR decode_attribute(uint32_t attribute_id, chip::TLV::TLVReader &reader, cluster_state *storage)
{
    if (attribute_id != 0) {
        return CHIP_ERROR_NOT_FOUND;
    }
    chip::app::DataModel::Nullable<int16_t> value;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, value));
    measurement m = {};
    if (!value.IsNull()) {
        m.known = true;
        m.hectopascals = value.Value();
    }
    memcpy(storage->bytes, &m, sizeof(m));
    return CHIP_NO_ERROR;
}
property_value property(const cluster_state &storage, size_t)
{
    measurement m;
    memcpy(&m, storage.bytes, sizeof(m));
    return {.name = "pressure_hpa",
            .unit = "hectopascals",
            .type = m.known ? property_type::number : property_type::unknown,
            .number = double(m.hectopascals)};
}
esp_err_t describe_property(const cluster_state &, size_t, const property_value &, cJSON *out)
{
    return json::numeric_schema(out, -32767, 32767);
}
} // namespace
const cluster_adapter adapter = {.key = "pressure_measurement",
                                .cluster_id = 0x0403,
                                .decode_attribute = decode_attribute,
                                .describe_property = describe_property,
                                .property = property};
} // namespace data_model::clusters::pressure_measurement
