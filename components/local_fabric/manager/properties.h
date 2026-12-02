#pragma once
#include "fabric_manager.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MANAGER_PROPERTY_BATCH_MAX 4
// One consistent scalar sample. Missing/offline values yield NULL; optional baseline_ids identify fresh baselines.
esp_err_t manager_read_values(fabric_manager_handle_t manager, const fabric_property_path_t *const *paths, size_t count,
                              cJSON **out, uint32_t *baseline_ids);

#ifdef __cplusplus
}
#endif
