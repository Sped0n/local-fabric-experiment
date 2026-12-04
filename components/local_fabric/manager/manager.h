/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

/** @file @brief Private endpoint/cluster device-manager model. */

#include "fabric.h"
#include "core/listener.h"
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

namespace data_model {
uint32_t record_changes(device_activity_t *history, uint32_t device, uint16_t endpoint, const cluster_adapter &adapter,
                        const cluster_state &before, const cluster_state &after);
namespace json {

char *devices(const device_set &set, fabric_device_view_t view);

char *detail(const device_set &set, const device &value);

} // namespace json

esp_err_t node_set_changed(std::span<const uint64_t> node_ids, void *user_ctx);
void free_report(report *transaction);
void report_begin(fabric_core_handle_t core, uint64_t node_id, bool initial_report, void *user_ctx);
void attribute_reported(fabric_core_handle_t core, const core::listener::attribute_report *value, void *user_ctx);
esp_err_t report_end(fabric_core_handle_t core, uint64_t node_id, esp_err_t error, void *user_ctx);

namespace store {
esp_err_t load(fabric_handle_t manager, device **out_devices, size_t *out_device_count);
esp_err_t save(fabric_handle_t manager, const device *devices, size_t device_count,
               fabric_device_id_t next_device_id);
} // namespace store

} // namespace data_model

namespace manager {
// Caller holds state_mutex; signal callbacks must not block.
void signal_changes(fabric_handle_t manager, data_model::changes changed);
} // namespace manager

struct fabric_runtime {
    fabric_core_handle_t core;
    nvs_handle_t nvs;
    data_model::device_set set;
    device_activity_t activity;
    data_model::report *reports;
    fabric_device_id_t next_device_id;
    SemaphoreHandle_t state_mutex;
    struct {
        fabric_listener_cb_t notify;
        void *ctx;
    } signals[3];
    uint32_t next_baseline_id;
    bool identity_save_pending;
};
