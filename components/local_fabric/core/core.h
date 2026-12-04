/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "core/listener.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace core {
enum class lifecycle { stopped, running, stopping };
esp_err_t from_chip_error(CHIP_ERROR error);

namespace node {
// Caller holds the CHIP stack lock. Returns node_count if not found.
size_t find(fabric_core_handle_t core, uint64_t node_id);
}
namespace request {
esp_err_t begin(fabric_core_handle_t core);
void end(fabric_core_handle_t core);
}
namespace controller {
esp_err_t start(fabric_core_handle_t core);
void stop(fabric_core_handle_t core);
}
namespace store {
esp_err_t load(fabric_core_handle_t core);
esp_err_t save_nodes(fabric_core_handle_t core);
esp_err_t erase(fabric_core_handle_t core);
}
namespace subscriptions {
struct entry;
esp_err_t start_all(fabric_core_handle_t core);
void stop_all(fabric_core_handle_t core);
esp_err_t start(fabric_core_handle_t core, size_t index);
void stop(entry *subscription);
esp_err_t retry(fabric_core_handle_t core, size_t index);
}
namespace listener {
void notify_node_set_changed(fabric_core_handle_t core);
}
} // namespace core

// Mutable state is owned by the CHIP stack lock. The public C handle remains opaque.
struct fabric_core {
    fabric_config_t config;
    nvs_handle_t nvs;

    core::lifecycle lifecycle;
    uint32_t active_requests;
    SemaphoreHandle_t stop_event;

    uint64_t controller_node_id;
    uint64_t fabric_id;
    uint64_t next_node_id;

    // Same live prefix in both arrays. Only IDs are persisted or passed to listeners.
    uint64_t *node_ids;
    core::subscriptions::entry **subscriptions;
    size_t node_count;

    core::listener::callbacks listener;
    bool listener_installed;
};
