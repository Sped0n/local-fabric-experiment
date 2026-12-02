#pragma once
#include "model.h"
#define MANAGER_REPORT_CLUSTERS_MAX \
    (CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS * CONFIG_FABRIC_MANAGER_MAX_CLUSTERS_PER_ENDPOINT)
namespace data_model {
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

struct report_descriptor {
    reported_endpoint endpoints[CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS];

    reported_device_type
        device_types[CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS * CONFIG_FABRIC_MANAGER_MAX_DEVICE_TYPES_PER_ENDPOINT];
    size_t device_type_count;

    relationship relationships[CONFIG_FABRIC_MANAGER_MAX_REPORT_RELATIONSHIPS];
    size_t relationship_count;
};

struct report {
    uint64_t node_id;
    report *next;
    bool initial_report;
    bool discard;

    uint16_t endpoint_ids[CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS];
    size_t endpoint_count;
    report_descriptor *descriptor;

    reported_cluster *clusters = local_clusters;
    size_t cluster_count;
    reported_cluster *append_cluster();

    report() = default;
    report(const report &) = delete;
    report &operator=(const report &) = delete;
    ~report();

private:
    // Most reports fit inline. Only larger reports acquire a separate cluster array.
    reported_cluster local_clusters[2];
    size_t cluster_capacity = sizeof(local_clusters) / sizeof(local_clusters[0]);
};

struct group {
    uint16_t root_endpoint_id;
    char type[MANAGER_DEVICE_TYPE_MAX];
};

namespace topology {
esp_err_t resolve(const report &value, group *groups, size_t *out_group_count, uint16_t *endpoint_roots);
} // namespace topology

} // namespace data_model
