/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "core/core.h"
#include "private/alloc.h"

#include "esp_check.h"
#include "esp_matter.h"

#include <platform/PlatformManager.h>

#include <cassert>
#include <cstdlib>
#include <cstring>

namespace {

const char *const kTag = "fabric_core";
portMUX_TYPE s_core_instance_lock = portMUX_INITIALIZER_UNLOCKED;
bool s_core_instance_claimed;

bool core_claim_instance()
{
    bool claimed = false;
    portENTER_CRITICAL(&s_core_instance_lock);
    if (!s_core_instance_claimed) {
        s_core_instance_claimed = true;
        claimed = true;
    }
    portEXIT_CRITICAL(&s_core_instance_lock);
    return claimed;
}

void core_release_instance()
{
    portENTER_CRITICAL(&s_core_instance_lock);
    s_core_instance_claimed = false;
    portEXIT_CRITICAL(&s_core_instance_lock);
}

void retry_node_set(chip::System::Layer *, void *ctx)
{
    core::listener::notify_node_set_changed(static_cast<fabric_core_handle_t>(ctx));
}

bool core_called_from_chip_context()
{
    return chip::DeviceLayer::PlatformMgr().IsChipStackLockedByCurrentThread();
}

} // namespace

esp_err_t fabric_core_create(const fabric_config_t *config, fabric_core_handle_t *out_core)
{
    ESP_RETURN_ON_FALSE(config && out_core, ESP_ERR_INVALID_ARG, kTag, "config and output are required");
    ESP_RETURN_ON_FALSE(config->max_nodes > 0 &&
                            config->subscription_interval_s_min <= config->subscription_interval_s_max,
                        ESP_ERR_INVALID_ARG, kTag, "invalid configuration");
    ESP_RETURN_ON_FALSE(core_claim_instance(), ESP_ERR_INVALID_STATE, kTag, "Matter controller already claimed");

    *out_core = nullptr;
    const size_t nodes_size = config->max_nodes * (sizeof(uint64_t) + sizeof(core::subscriptions::entry *));
    auto *core = static_cast<fabric_core_handle_t>(fabric_calloc(1, sizeof(struct fabric_core) + nodes_size));
    if (core == nullptr) {
        core_release_instance();
        return ESP_ERR_NO_MEM;
    }

    core->config = *config;
    core->node_ids = reinterpret_cast<uint64_t *>(core + 1);
    core->subscriptions = reinterpret_cast<core::subscriptions::entry **>(core->node_ids + config->max_nodes);
    core->stop_event = xSemaphoreCreateBinary();
    if (core->stop_event == nullptr) {
        free(core);
        core_release_instance();
        return ESP_ERR_NO_MEM;
    }

    esp_err_t error = nvs_open("lf_core", NVS_READWRITE, &core->nvs);
    if (error == ESP_OK) {
        error = core::store::load(core);
    }
    if (error == ESP_OK) {
        error = core::controller::start(core);
    }
    if (error != ESP_OK) {
        if (core->nvs != 0) {
            nvs_close(core->nvs);
        }
        vSemaphoreDelete(core->stop_event);
        free(core);
        core_release_instance();
        return error;
    }

    *out_core = core;
    return ESP_OK;
}

size_t core::node::find(fabric_core_handle_t core, uint64_t node_id)
{
    for (size_t index = 0; index < core->node_count; ++index) {
        if (core->node_ids[index] == node_id) {
            return index;
        }
    }
    return core->node_count;
}

esp_err_t core::request::begin(fabric_core_handle_t core)
{
    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    if (core->lifecycle != core::lifecycle::running) {
        return ESP_ERR_INVALID_STATE;
    }
    if (core->active_requests == UINT32_MAX) {
        return ESP_ERR_NO_MEM;
    }
    ++core->active_requests;
    return ESP_OK;
}

void core::request::end(fabric_core_handle_t core)
{
    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    assert(core->active_requests > 0);
    --core->active_requests;
    if (core->lifecycle == core::lifecycle::stopping && core->active_requests == 0) {
        BaseType_t given = xSemaphoreGive(core->stop_event);
        assert(given == pdTRUE);
        (void)given;
    }
}

esp_err_t fabric_core_start(fabric_core_handle_t core)
{
    ESP_RETURN_ON_FALSE(core, ESP_ERR_INVALID_ARG, kTag, "core is required");
    ESP_RETURN_ON_FALSE(!core_called_from_chip_context(), ESP_ERR_INVALID_STATE, kTag,
                        "cannot start core from a CHIP callback");

    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    if (core->lifecycle != core::lifecycle::stopped) {
        return ESP_ERR_INVALID_STATE;
    }

    core->lifecycle = core::lifecycle::running;
    esp_err_t error = core::subscriptions::start_all(core);
    if (error != ESP_OK) {
        core->lifecycle = core::lifecycle::stopped;
    } else {
        core::listener::notify_node_set_changed(core);
    }
    return error;
}

esp_err_t fabric_core_stop(fabric_core_handle_t core)
{
    ESP_RETURN_ON_FALSE(core, ESP_ERR_INVALID_ARG, kTag, "core is required");
    ESP_RETURN_ON_FALSE(!core_called_from_chip_context(), ESP_ERR_INVALID_STATE, kTag,
                        "cannot stop core from a CHIP callback");

    bool wait_for_requests = false;
    {
        esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
        if (core->lifecycle == core::lifecycle::stopped) {
            return ESP_OK;
        }
        if (core->lifecycle != core::lifecycle::running) {
            return ESP_ERR_INVALID_STATE;
        }

        core->lifecycle = core::lifecycle::stopping;
        chip::DeviceLayer::SystemLayer().CancelTimer(retry_node_set, core);
        wait_for_requests = core->active_requests != 0;
        core::subscriptions::stop_all(core);
        core::controller::stop(core);
    }

    if (wait_for_requests) {
        BaseType_t taken = xSemaphoreTake(core->stop_event, portMAX_DELAY);
        assert(taken == pdTRUE);
        (void)taken;
    }

    {
        esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
        assert(core->active_requests == 0);
        core->lifecycle = core::lifecycle::stopped;
    }
    return ESP_OK;
}

esp_err_t fabric_core_delete(fabric_core_handle_t core)
{
    ESP_RETURN_ON_FALSE(core, ESP_ERR_INVALID_ARG, kTag, "core is required");
    ESP_RETURN_ON_FALSE(!core_called_from_chip_context(), ESP_ERR_INVALID_STATE, kTag,
                        "cannot delete core from a CHIP callback");

    bool can_delete = false;
    {
        esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
        can_delete = core->lifecycle == core::lifecycle::stopped && core->active_requests == 0 && !core->listener_installed;
    }
    ESP_RETURN_ON_FALSE(can_delete, ESP_ERR_INVALID_STATE, kTag, "core is active");

    nvs_close(core->nvs);
    vSemaphoreDelete(core->stop_event);
    free(core);
    core_release_instance();
    return ESP_OK;
}

esp_err_t core::listener::set(fabric_core_handle_t core, const callbacks &listener)
{
    ESP_RETURN_ON_FALSE(core, ESP_ERR_INVALID_ARG, kTag, "core is required");
    ESP_RETURN_ON_FALSE(!core_called_from_chip_context(), ESP_ERR_INVALID_STATE, kTag,
                        "cannot set listener from a CHIP callback");

    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    if (core->listener_installed) {
        return ESP_ERR_INVALID_STATE;
    }
    core->listener = listener;
    core->listener_installed = true;
    core::listener::notify_node_set_changed(core); // Never publish restored identities for an already removed node.
    return ESP_OK;
}

esp_err_t core::listener::clear(fabric_core_handle_t core, void *user_ctx)
{
    ESP_RETURN_ON_FALSE(core, ESP_ERR_INVALID_ARG, kTag, "core is required");
    ESP_RETURN_ON_FALSE(!core_called_from_chip_context(), ESP_ERR_INVALID_STATE, kTag,
                        "cannot clear listener from a CHIP callback");

    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    if (!core->listener_installed || core->listener.user_ctx != user_ctx) {
        return ESP_ERR_NOT_FOUND;
    }
    memset(&core->listener, 0, sizeof(core->listener));
    core->listener_installed = false;
    return ESP_OK;
}

void core::listener::notify_node_set_changed(fabric_core_handle_t core)
{
    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    const auto &listener = core->listener;
    if (!core->listener_installed || !listener.node_set_changed || core->lifecycle == core::lifecycle::stopping) {
        return;
    }
    esp_err_t error = listener.node_set_changed({core->node_ids, core->node_count}, listener.user_ctx);
    if (error == ESP_OK) {
        return;
    }
    ESP_LOGW(kTag, "device directory save pending: %s", esp_err_to_name(error));
    if (core->lifecycle == core::lifecycle::running) {
        CHIP_ERROR timer =
            chip::DeviceLayer::SystemLayer().StartTimer(chip::System::Clock::Seconds16(5), retry_node_set, core);
        if (timer != CHIP_NO_ERROR) {
            ESP_LOGE(kTag, "directory retry timer: %s", timer.AsString());
        }
    }
}
