/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

/** @file @brief Private endpoint/cluster device-manager model. */

#include "fabric_manager.h"
#include "core/core.h"
#include "manager/activity/activity.h"
#include "manager/data_model/report.h"
#include "private/alloc.h"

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

namespace data_model {

struct changes {
    unsigned views;
    uint32_t device_mask; // Device IDs modulo 32, or all bits for topology changes.
};

inline uint32_t device_mask_bit(fabric_manager_device_id_t id)
{
    return UINT32_C(1) << (id % 32);
}

namespace model {
// Caller holds the model lock. Release the independent snapshot with model::free().
esp_err_t snapshot(const device_set &source, device_set *out);
esp_err_t replace_node(fabric_manager_handle_t manager, const report &value, device_set *out_set);
changes apply(fabric_manager_handle_t manager, const report &value);
bool retain_nodes(device_set &set, const core_node *nodes, size_t node_count);
void free(device_set *set);
} // namespace model

unsigned record_changes(device_activity_t *history, uint32_t device, uint16_t endpoint, const cluster_adapter &adapter,
                        const cluster_state &before, const cluster_state &after);
namespace json {

char *devices(const device_set &set, fabric_device_view_t view);
char *list(const device_set &set, bool detailed = false);
char *detail(const device_set &set, const device &value);

} // namespace json

esp_err_t node_set_changed(const core_node *nodes, size_t count, void *user_ctx);
void free_report(report *transaction);
void report_begin(fabric_core_handle_t core, uint64_t node_id, bool initial_report, void *user_ctx);
void attribute_reported(fabric_core_handle_t core, const core_attribute_report *value, void *user_ctx);
esp_err_t report_end(fabric_core_handle_t core, uint64_t node_id, esp_err_t error, void *user_ctx);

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
    uint32_t next_baseline_id;
    bool identity_save_pending;
};
