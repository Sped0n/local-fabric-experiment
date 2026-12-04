#pragma once
#include "cluster.h"
#include "fabric.h"
#include <span>
#define MANAGER_DEVICE_TYPE_MAX 24U
#define MANAGER_ENDPOINT_NAME_MAX 48U
namespace data_model {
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
    fabric_device_id_t id;
    uint64_t node_id;
    uint16_t root_endpoint_id;
    char type[MANAGER_DEVICE_TYPE_MAX];
    char name[FABRIC_DEVICE_NAME_MAX];
    char room[FABRIC_DEVICE_ROOM_MAX];
    bool online;
    uint32_t baseline_id;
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

struct report;
struct changes {
    uint32_t views;
    uint32_t device_mask; // Device IDs modulo 32, or all bits for topology changes.
};

inline uint32_t device_mask_bit(fabric_device_id_t id)
{
    return UINT32_C(1) << (id % 32);
}

namespace model {
// Caller holds the model lock. Release the independent snapshot with model::free().
esp_err_t snapshot(const device_set &source, device_set *out);
esp_err_t replace_node(fabric_handle_t manager, const report &value, device_set *out_set);
changes apply(fabric_handle_t manager, const report &value);
bool retain_nodes(device_set &set, std::span<const uint64_t> node_ids);
void free(device_set *set);
} // namespace model


} // namespace data_model
