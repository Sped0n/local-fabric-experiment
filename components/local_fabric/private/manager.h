/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

/** @file @brief Private endpoint/cluster device-manager model. */

#include "private/shared_json.h"
#include "private/alloc.h"
#include "private/core.h"
#include "fabric_manager.h"
#include "manager/activity/activity.h"

#include "cJSON.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <lib/core/CHIPError.h>
#include <lib/core/TLV.h>

#include <stddef.h>
#include <stdint.h>

/* Keep persisted namespaces stable across public API renames. */
#define MANAGER_NVS_NAMESPACE "lf_dmgr"
#define MANAGER_NVS_KEY "state"
#define MANAGER_DEVICE_TYPE_MAX 24U
#define MANAGER_ENDPOINT_NAME_MAX 48U
#define MANAGER_CLUSTER_STATE_MAX 24U
#define MANAGER_REPORT_CLUSTERS_MAX \
    (CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS * CONFIG_FABRIC_MANAGER_MAX_CLUSTERS_PER_ENDPOINT)

namespace data_model {

class lock_guard final {
public:
    explicit lock_guard(SemaphoreHandle_t mutex)
        : mutex_(mutex)
    {
        xSemaphoreTake(mutex_, portMAX_DELAY);
    }
    ~lock_guard() { xSemaphoreGive(mutex_); }

    lock_guard(const lock_guard &) = delete;
    lock_guard &operator=(const lock_guard &) = delete;

private:
    SemaphoreHandle_t mutex_;
};

/** Adapter scalars plus immutable, shared variable-length metadata. */
// Shared storage for single-property boolean clusters.
struct boolean_state {
    bool reported;
    bool value;
};

struct cluster_state {
    alignas(max_align_t) uint8_t bytes[MANAGER_CLUSTER_STATE_MAX];
    shared_json metadata;
};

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
};

struct endpoint {
    size_t device_index;
    uint16_t endpoint_id;
    char name[MANAGER_ENDPOINT_NAME_MAX];
    size_t first_cluster;
    size_t cluster_count;
};

struct cluster {
    size_t endpoint_index;
    const cluster_adapter *adapter;
    cluster_state state;
};

struct device {
    fabric_manager_device_id_t id;
    uint64_t node_id;
    uint16_t root_endpoint_id;
    char type[MANAGER_DEVICE_TYPE_MAX];
    char name[FABRIC_MANAGER_NAME_MAX];
    char room[FABRIC_MANAGER_ROOM_MAX];
    bool online;
    uint32_t baseline_epoch;
    size_t first_endpoint;
    size_t endpoint_count;
};

struct device_set {
    device *devices;
    size_t device_count;
    endpoint *endpoints;
    size_t endpoint_count;
    cluster *clusters;
    size_t cluster_count;
};

struct reported_device_type {
    uint16_t endpoint_id;
    uint32_t device_type;
};

struct relationship {
    uint16_t parent_endpoint_id;
    uint16_t child_endpoint_id;
};

struct reported_endpoint {
    uint16_t endpoint_id;
    uint32_t cluster_mask;
    char tag_name[MANAGER_ENDPOINT_NAME_MAX];
    bool server_list_reported;
    bool tag_list_reported;
};

struct reported_cluster {
    uint16_t endpoint_id;
    uint8_t adapter_index;
    cluster_state state;
    bool touched;
};

struct report {
    report *next;
    uint64_t node_id;
    reported_endpoint endpoints[CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS];
    size_t endpoint_count;
    reported_device_type
        device_types[CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS * CONFIG_FABRIC_MANAGER_MAX_DEVICE_TYPES_PER_ENDPOINT];
    size_t device_type_count;
    relationship relationships[CONFIG_FABRIC_MANAGER_MAX_REPORT_RELATIONSHIPS];
    size_t relationship_count;
    // Common deltas fit inline; larger transactions grow only up to the configured hard limit.
    reported_cluster local_clusters[2];
    reported_cluster *clusters = local_clusters;
    size_t cluster_count;
    size_t cluster_capacity = 2;
    bool overflowed;
    bool descriptor_invalid;
    bool priming;

    report() = default;
    report(const report &) = delete;
    report &operator=(const report &) = delete;
    ~report()
    {
        if (clusters != local_clusters)
            fabric_delete_array(clusters, cluster_capacity);
    }
};

struct group {
    uint16_t root_endpoint_id;
    char type[MANAGER_DEVICE_TYPE_MAX];
};

const cluster_adapter *cluster_at(size_t index);
size_t cluster_count();
const cluster_adapter *find_cluster(uint32_t cluster_id);

namespace topology {
esp_err_t resolve(const report &value, group *groups, size_t *out_group_count, uint16_t *endpoint_roots);
} // namespace topology

struct changes {
    unsigned views;
    uint32_t devices; // Device IDs modulo 32, or all bits for topology changes.
};

inline uint32_t device_hint(fabric_manager_device_id_t id) { return UINT32_C(1) << (id % 32); }

namespace model {
// Caller holds the model lock. Release the independent snapshot with model::free().
esp_err_t snapshot(const device_set &source, device_set *out);
esp_err_t replace_node(fabric_manager_handle_t manager, const report &value, device_set *out_set);
changes apply(fabric_manager_handle_t manager, const report &value);
esp_err_t retain_nodes(fabric_manager_handle_t manager, const uint64_t *node_ids, size_t node_count,
                       device_set *out_set);
void free(device_set *set);
} // namespace model

namespace json {
unsigned record_public_changes(device_activity_t *activity, uint32_t device_id, uint16_t endpoint_id,
                               const cluster_adapter &adapter, const cluster_state &before, const cluster_state &after);
char *devices(const device_set &set, fabric_device_view_t view);
char *list(const device_set &set, bool detailed = false);
char *detail(const device_set &set, const device &value);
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

void free_report(report *transaction);
void report_begin(fabric_core_handle_t core, uint64_t node_id, bool priming, void *user_ctx);
void attribute_reported(fabric_core_handle_t core, const core_attribute_report *value, void *user_ctx);
void report_end(fabric_core_handle_t core, uint64_t node_id, esp_err_t error, bool snapshot_complete, void *user_ctx);

namespace store {
esp_err_t load(fabric_manager_handle_t manager, device **out_devices, size_t *out_device_count);
esp_err_t save(fabric_manager_handle_t manager, const device *devices, size_t device_count,
               fabric_manager_device_id_t next_device_id);
} // namespace store

} // namespace data_model

// Caller holds state_mutex; signal callbacks must not block.
void manager_signal_changes(fabric_manager_handle_t manager, data_model::changes changed);

struct fabric_manager {
    fabric_core_handle_t core;
    nvs_handle_t nvs;
    data_model::device_set set;
    device_activity_t activity;
    data_model::report *reports;
    fabric_manager_device_id_t next_device_id;
    SemaphoreHandle_t state_mutex;
    struct {
        fabric_change_signal_t notify;
        void *ctx;
    } signals[3];
    uint32_t next_epoch;
};
