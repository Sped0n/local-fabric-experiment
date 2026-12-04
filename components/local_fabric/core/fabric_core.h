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

#include "fabric.h"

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

/** The borrowed value is valid only during this callback and is NULL on failure. */
typedef void (*fabric_core_read_cb_t)(void *ctx, esp_err_t error, const fabric_core_value_t *value);

/** Creates a stopped controller and initializes its CHIP state owner. */
esp_err_t fabric_core_create(const fabric_config_t *config, fabric_core_handle_t *out_core);
/** Starts subscriptions and begins accepting asynchronous requests. */
esp_err_t fabric_core_start(fabric_core_handle_t core);
/** Stops new work and waits for accepted requests and callbacks to drain. */
esp_err_t fabric_core_stop(fabric_core_handle_t core);
/** Deletes a stopped core. Lifecycle APIs cannot run from a core callback. */
esp_err_t fabric_core_delete(fabric_core_handle_t core);

/** Submits an asynchronous raw attribute read. */
esp_err_t fabric_core_read_attribute(fabric_core_handle_t core, const fabric_core_attribute_path_t *path,
                                     fabric_core_read_cb_t completion_cb, void *user_ctx);
/** Submits an asynchronous raw Matter attribute write. */
esp_err_t fabric_core_write_attribute(fabric_core_handle_t core, const fabric_core_attribute_path_t *path,
                                      const fabric_core_value_t *value,
                                      fabric_completion_cb_t completion_cb, void *user_ctx);
/** Submits an asynchronous raw Matter command invocation. */
esp_err_t fabric_core_invoke_command(fabric_core_handle_t core, const fabric_core_command_path_t *path,
                                     const char *arguments_json, fabric_completion_cb_t completion_cb,
                                     void *user_ctx);
#ifdef __cplusplus
}
#endif
