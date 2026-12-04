/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "core/fabric_core.h"
#include <lib/core/CHIPError.h>
#include <lib/core/TLV.h>
#include <span>

namespace core::listener {
struct attribute_report {
    fabric_core_attribute_path_t path;
    chip::TLV::TLVReader *data;
    CHIP_ERROR error;
};

// IDs and TLV readers are borrowed only during the callback, under the CHIP stack lock.
struct callbacks {
    esp_err_t (*node_set_changed)(std::span<const uint64_t> node_ids, void *user_ctx);
    void (*node_offline)(fabric_core_handle_t core, uint64_t node_id, void *user_ctx);
    void (*report_begin)(fabric_core_handle_t core, uint64_t node_id, bool initial_report, void *user_ctx);
    void (*attribute_reported)(fabric_core_handle_t core, const attribute_report *report, void *user_ctx);
    esp_err_t (*report_end)(fabric_core_handle_t core, uint64_t node_id, esp_err_t error, void *user_ctx);
    void *user_ctx;
};

// Install at most one listener. Only its owner may detach it; null is a valid owner context.
esp_err_t set(fabric_core_handle_t core, const callbacks &listener);
esp_err_t clear(fabric_core_handle_t core, void *user_ctx);
} // namespace core::listener
