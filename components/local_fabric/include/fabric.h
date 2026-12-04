/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include "cJSON.h"
#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct fabric_runtime *fabric_handle_t;
typedef struct {
    uint16_t max_nodes;
    uint16_t subscription_interval_s_min, subscription_interval_s_max;
} fabric_config_t;

esp_err_t fabric_init(const fabric_config_t *config, fabric_handle_t *fabric_handle);
// Quiesce callers and deinit automation first. Never call from a fabric callback.
esp_err_t fabric_deinit(fabric_handle_t fabric);

// Accepted requests call completion_cb exactly once if supplied; synchronous errors do not.
typedef void (*fabric_completion_cb_t)(void *user_ctx, esp_err_t error);
typedef void (*fabric_matter_commissioning_cb_t)(void *user_ctx, esp_err_t error, uint64_t matter_node_id);
esp_err_t fabric_matter_commissioning_start(fabric_handle_t fabric, const char *setup_code,
                                            fabric_matter_commissioning_cb_t completion_cb, void *user_ctx);
esp_err_t fabric_matter_commissioning_cancel(fabric_handle_t fabric);
// All commissioned nodes: [{"matter_node_id":"0x29","device_ids":[7,8]}, ...].
esp_err_t fabric_matter_node_list(fabric_handle_t fabric, char **out_json);
// Unpair the whole node. Failed unpairing does not forget local membership.
esp_err_t fabric_matter_node_remove(fabric_handle_t fabric, uint64_t matter_node_id,
                                   fabric_completion_cb_t completion_cb, void *user_ctx);

#define FABRIC_DEVICE_NAME_MAX 64U
#define FABRIC_DEVICE_ROOM_MAX 64U
#define FABRIC_DEVICE_CLUSTER_KEY_MAX 40U
#define FABRIC_DEVICE_MEMBER_KEY_MAX 40U
typedef uint32_t fabric_device_id_t;
typedef struct {
    fabric_device_id_t device;
    uint16_t endpoint;
    char cluster[FABRIC_DEVICE_CLUSTER_KEY_MAX], property[FABRIC_DEVICE_MEMBER_KEY_MAX];
} fabric_property_path_t;
typedef enum { FABRIC_DEVICE_METADATA = 1, FABRIC_DEVICE_STATE = 2 } fabric_device_view_t;
#define FABRIC_DEVICE_ACTIVITY (1U << 2)
#define FABRIC_MATTER_NODES (1U << 3)

esp_err_t fabric_device_list(fabric_handle_t fabric, fabric_device_view_t view, char **out_json);
esp_err_t fabric_device_read(fabric_handle_t fabric, fabric_device_id_t device_id, char **out_json);
esp_err_t fabric_device_identity_set(fabric_handle_t fabric, fabric_device_id_t device_id, const char *name,
                                     const char *room);
// Owned descriptor (cJSON_Delete); an offline property's value is null.
esp_err_t fabric_device_property_read(fabric_handle_t fabric, const fabric_property_path_t *path, cJSON **out);
// Successful completion does not mutate property state; device reports are authoritative.
esp_err_t fabric_device_action_invoke(fabric_handle_t fabric, fabric_device_id_t device_id, uint16_t endpoint_id,
                                      const char *cluster, const char *action, const char *arguments_json,
                                      fabric_completion_cb_t completion_cb, void *user_ctx);
esp_err_t fabric_device_activity_list(fabric_handle_t fabric, char **out_json);

// Nonblocking invalidation only: views is a bitmask; devices is a hint (IDs modulo 32).
typedef void (*fabric_listener_cb_t)(void *user_ctx, uint32_t views, uint32_t devices);
esp_err_t fabric_listener_add(fabric_handle_t fabric, fabric_listener_cb_t notify, void *user_ctx);
void fabric_listener_remove(fabric_handle_t fabric, fabric_listener_cb_t notify, void *user_ctx);
// Release owned JSON text from either public header; accepts NULL.
void fabric_json_free(char *json);
#ifdef __cplusplus
}
#endif
