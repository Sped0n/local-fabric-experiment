/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

/**
 * @file
 * @brief Public lifecycle and Matter request API for Local Fabric.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FABRIC_CORE_TEXT_MAX 256U

/** Opaque Local Fabric Core handle. */
typedef struct fabric_core *fabric_core_handle_t;
/** Matter node and endpoint address. */
typedef struct {
    uint64_t node_id;     /**< Commissioned Matter node identifier. */
    uint16_t endpoint_id; /**< Matter endpoint identifier. */
} fabric_core_endpoint_t;

/** Matter attribute path. */
typedef struct {
    fabric_core_endpoint_t endpoint; /**< Node and endpoint. */
    uint32_t cluster_id;             /**< Matter cluster identifier. */
    uint32_t attribute_id;           /**< Matter attribute identifier. */
} fabric_core_attribute_path_t;

/** Matter command path. */
typedef struct {
    fabric_core_endpoint_t endpoint; /**< Node and endpoint. */
    uint32_t cluster_id;             /**< Matter cluster identifier. */
    uint32_t command_id;             /**< Matter command identifier. */
} fabric_core_command_path_t;

/** Representation used at the public raw Matter value boundary. */
typedef enum {
    FABRIC_CORE_VALUE_NULL = 0,
    FABRIC_CORE_VALUE_BOOL,
    FABRIC_CORE_VALUE_SIGNED,
    FABRIC_CORE_VALUE_UNSIGNED,
    FABRIC_CORE_VALUE_FLOAT,
    FABRIC_CORE_VALUE_STRING,
    FABRIC_CORE_VALUE_OCTETS,
    FABRIC_CORE_VALUE_JSON,
} fabric_core_value_type_t;

/** Bounded raw Matter value returned by public core APIs. */
typedef struct {
    fabric_core_value_type_t type; /**< Active representation. */
    bool truncated;                /**< Whether text exceeded @ref FABRIC_CORE_TEXT_MAX. */
    union {
        bool boolean;
        int64_t signed_value;
        uint64_t unsigned_value;
        double float_value;
    } data;                          /**< Scalar storage selected by @ref type. */
    char text[FABRIC_CORE_TEXT_MAX]; /**< String, octets, or JSON representation. */
} fabric_core_value_t;

/** Configuration copied by @ref fabric_core_create. */
typedef struct {
    uint16_t max_nodes;                   /**< Maximum commissioned nodes owned by the core. */
    uint16_t subscription_interval_s_min; /**< Minimum report interval. */
    uint16_t subscription_interval_s_max; /**< Maximum report interval. */
} fabric_core_config_t;

/** Optional completions run exactly once for accepted requests, never for synchronously rejected requests. */
typedef void (*fabric_core_completion_cb_t)(void *ctx, esp_err_t error);
/** The borrowed value is valid only during this callback and is NULL on failure. */
typedef void (*fabric_core_read_cb_t)(void *ctx, esp_err_t error, const fabric_core_value_t *value);
/** The assigned node ID identifies a commissioned node only on success. */
typedef void (*fabric_core_commission_cb_t)(void *ctx, esp_err_t error, uint64_t node_id);

/** Creates a stopped controller and initializes its CHIP state owner. */
esp_err_t fabric_core_create(const fabric_core_config_t *config, fabric_core_handle_t *out_core);
/** Starts subscriptions and begins accepting asynchronous requests. */
esp_err_t fabric_core_start(fabric_core_handle_t core);
/** Stops new work and waits for accepted requests and callbacks to drain. */
esp_err_t fabric_core_stop(fabric_core_handle_t core);
/** Deletes a stopped core. Lifecycle APIs cannot run from a core callback. */
esp_err_t fabric_core_delete(fabric_core_handle_t core);

/** Lists commissioned node identifiers using count-then-fill semantics. */
esp_err_t fabric_core_get_node_ids(fabric_core_handle_t core, uint64_t *node_ids, size_t capacity, size_t *out_count);
/** Starts asynchronous commissioning from a setup code. */
esp_err_t fabric_core_start_commissioning(fabric_core_handle_t core, const char *setup_code,
                                          fabric_core_commission_cb_t completion_cb, void *user_ctx);
/** Cancels an active commissioning attempt. */
esp_err_t fabric_core_cancel_commissioning(fabric_core_handle_t core);
/** Submits an asynchronous raw Matter attribute read. */
esp_err_t fabric_core_read_attribute(fabric_core_handle_t core, const fabric_core_attribute_path_t *path,
                                     fabric_core_read_cb_t completion_cb, void *user_ctx);
/** Submits an asynchronous raw Matter attribute write. */
esp_err_t fabric_core_write_attribute(fabric_core_handle_t core, const fabric_core_attribute_path_t *path,
                                      const fabric_core_value_t *value,
                                      fabric_core_completion_cb_t completion_cb, void *user_ctx);
/** Submits an asynchronous raw Matter command invocation. */
esp_err_t fabric_core_invoke_command(fabric_core_handle_t core, const fabric_core_command_path_t *path,
                                     const char *arguments_json, fabric_core_completion_cb_t completion_cb,
                                     void *user_ctx);
/** Removes a commissioned node asynchronously. */
esp_err_t fabric_core_remove_node(fabric_core_handle_t core, uint64_t node_id, bool force,
                                  fabric_core_completion_cb_t completion_cb, void *user_ctx);
/** Erases only the stopped core's NVS namespace, not Matter fabrics, device metadata, or automation rules. */
esp_err_t fabric_core_factory_reset(fabric_core_handle_t core);
/** Immediately retries a node subscription currently in backoff. */
esp_err_t fabric_core_retry_node_subscription(fabric_core_handle_t core, uint64_t node_id);

#ifdef __cplusplus
}
#endif
