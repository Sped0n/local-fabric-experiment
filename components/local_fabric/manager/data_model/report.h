#pragma once
#include "model.h"
#include <span>
namespace data_model {
struct relationship {
    uint16_t parent_endpoint_id;
    uint16_t child_endpoint_id;
};

struct reported_endpoint {
    uint32_t device_types[CONFIG_FABRIC_MANAGER_MAX_DEVICE_TYPES_PER_ENDPOINT];
    uint32_t cluster_mask;
    uint8_t device_type_count;
    bool server_list_reported;
};

struct reported_cluster {
    uint16_t endpoint_id;
    uint8_t adapter_index;
    cluster_state state;
};

struct report_descriptor {
    reported_endpoint endpoints[CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS];

    relationship relationships[CONFIG_FABRIC_MANAGER_MAX_REPORT_RELATIONSHIPS];
    size_t relationship_count;
};

struct endpoint_name {
    uint16_t id;
    char text[MANAGER_ENDPOINT_NAME_MAX];
    endpoint_name *next;
};

struct report {
    uint64_t node_id;
    report *next;

    bool discard;

    uint16_t endpoint_ids[CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS];
    size_t endpoint_count;
    report_descriptor *descriptor; // Only initial reports discover topology.
    endpoint_name *names; // Only endpoints with a valid TagList in this report.
    const char *name_for(uint16_t endpoint_id) const;

    std::span<const reported_cluster> clusters() const { return {storage, count}; }
    std::span<reported_cluster> clusters() { return {storage, count}; }
    reported_cluster *append_cluster();

    report() = default;
    report(const report &) = delete;
    report &operator=(const report &) = delete;
    ~report();

private:
    size_t count = 0;
    size_t capacity = std::size(inline_clusters);
    reported_cluster *storage = inline_clusters;
    // Avoid a second allocation for ordinary one- and two-cluster reports.
    reported_cluster inline_clusters[2];
};

struct group {
    uint16_t root_endpoint_id;
    char type[MANAGER_DEVICE_TYPE_MAX];
};

namespace topology {
esp_err_t resolve(const report &value, group *groups, size_t *out_group_count, uint16_t *endpoint_roots);
} // namespace topology

} // namespace data_model
