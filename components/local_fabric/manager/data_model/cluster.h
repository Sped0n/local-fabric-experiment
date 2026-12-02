#pragma once
#include "fabric_core.h"
#include "property.h"
#include <lib/core/TLV.h>
#include "private/shared_json.h"
#define MANAGER_CLUSTER_STATE_MAX 24U
namespace data_model {
/** Adapter scalars plus immutable, shared variable-length metadata. */
// Shared storage for single-property boolean clusters.
struct boolean_state {
    bool reported;
    bool value;
};

struct cluster_state {
    // Adapters read this storage as native structs, not as individual bytes.
    alignas(max_align_t) uint8_t bytes[MANAGER_CLUSTER_STATE_MAX];
    shared_json metadata;
};

inline property_value boolean_property(const cluster_state &storage, const char *name)
{
    const auto &s = *reinterpret_cast<const boolean_state *>(storage.bytes);
    return {
        .name = name, .type = s.reported ? property_type::boolean : property_type::unknown, .number = double(s.value)};
}

using decode_attribute_fn = CHIP_ERROR (*)(uint32_t attribute_id, chip::TLV::TLVReader &reader, cluster_state *state);
using encode_json_fn = esp_err_t (*)(const cluster_state *state, cJSON *properties, cJSON *actions);
using invoke_action_fn = esp_err_t (*)(fabric_core_handle_t core, uint64_t node_id, uint16_t endpoint_id,
                                       const cluster_state *state, const char *action, const cJSON *arguments,
                                       fabric_core_completion_cb_t completion_cb, void *user_ctx);

/**
 * One Matter cluster boundary. The decoder ignores unselected attributes with
 * CHIP_ERROR_NOT_FOUND. The encoder appends the complete public property and
 * action maps; a null actions argument requests properties only. The invoker
 * validates the selected action and exact arguments.
 */
struct cluster_adapter {
    const char *key;
    uint32_t cluster_id;
    decode_attribute_fn decode_attribute;
    encode_json_fn encode_json;
    invoke_action_fn invoke_action;
    property_value (*property)(const cluster_state &, unsigned index);
    unsigned property_count = 1;
};

const cluster_adapter *cluster_at(size_t index);
size_t cluster_count();
const cluster_adapter *find_cluster(uint32_t cluster_id);

namespace json {
// Schema keys, types and units are static adapter strings; JSON may borrow them.
esp_err_t add_property(cJSON *properties, const char *key, const char *type, cJSON *value, const char *unit = nullptr);
esp_err_t number_property(cJSON *properties, const char *key, cJSON *value, const char *unit, double min, double max,
                          unsigned scale = 1);
esp_err_t set_enum_choices(cJSON *properties, const char *key, cJSON *choices);
cJSON *add_action(cJSON *actions, const char *key);
esp_err_t add_boolean_argument(cJSON *arguments, const char *key);
esp_err_t add_integer_argument(cJSON *arguments, const char *key, int32_t minimum, int32_t maximum,
                               const char *unit = nullptr);
esp_err_t add_number_argument(cJSON *arguments, const char *key, double minimum, double maximum, double step,
                              const char *unit = nullptr);
esp_err_t add_string_argument(cJSON *arguments, const char *key, const char *const *values, size_t value_count);
const cJSON *only(const cJSON *object, const char *key);
bool integer(const cJSON *value, int64_t minimum, int64_t maximum, int64_t *out_value);
bool number(const cJSON *value, double minimum, double maximum, double *out_value);
} // namespace json
} // namespace data_model
