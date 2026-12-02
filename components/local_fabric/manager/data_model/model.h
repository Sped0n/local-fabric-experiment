#pragma once
#include "cluster.h"
#include "fabric_manager.h"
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
    fabric_manager_device_id_t id;
    uint64_t node_id;
    uint16_t root_endpoint_id;
    char type[MANAGER_DEVICE_TYPE_MAX];
    char name[FABRIC_MANAGER_NAME_MAX];
    char room[FABRIC_MANAGER_ROOM_MAX];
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

} // namespace data_model
