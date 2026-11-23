#pragma once
#include "fabric_manager.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MANAGER_PROPERTY_BATCH_MAX 4
// One consistent sample for automation. Missing paths yield NULL entries; epochs identify fresh baselines.
esp_err_t manager_read_properties(fabric_manager_handle_t manager, const fabric_property_path_t *const *paths,
                                  size_t count, cJSON **out, uint32_t *epochs);

#ifdef __cplusplus
}
#endif
