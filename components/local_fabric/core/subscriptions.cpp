/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "esp_log.h"
#include <platform/CHIPDeviceLayer.h>
#include "core/core.h"

#include "esp_matter_client_subscribe_command.h"
#include "esp_matter_controller_client.h"

#include <lib/support/CHIPMem.h>

namespace subscribe = esp_matter::client::subscribe_command;
using esp_matter::client::target_t;

// The SDK owns connectivity and path storage. Only the model's report transaction spans callbacks.
struct core::subscriptions::entry final : subscribe::delegate {
    entry(fabric_core_handle_t core, uint64_t node_id)
        : core(core)
        , node_id(node_id)
    {
    }

    CHIP_ERROR start()
    {
        chip::app::AttributePathParams wildcard;
        subscribe::options_t options;
        options.min_interval = core->config.subscription_interval_s_min;
        options.max_interval = core->config.subscription_interval_s_max;
        const chip::ScopedNodeId peer(
            node_id, esp_matter::controller::matter_controller_client::get_instance().get_fabric_index());
        return handle.start(peer, subscribe::request_t({&wildcard, 1}, options), *this);
    }

    void stop()
    {
        chip::DeviceLayer::SystemLayer().CancelTimer(restart, this);
        handle.stop(); // Detaches the delegate; no terminal callback follows.
        offline(CHIP_ERROR_CANCELLED);
    }

    subscribe::subscription handle;

private:
    enum class report_state { initial, updates, retry };
    report_state reports = report_state::initial;
    static void restart(chip::System::Layer *, void *ctx)
    {
        auto *s = static_cast<entry *>(ctx);
        s->stop();
        if (s->start() != CHIP_NO_ERROR) {
            s->retry_initial();
        }
    }
    void retry_initial()
    {
        reports = report_state::retry;
        CHIP_ERROR err = chip::DeviceLayer::SystemLayer().StartTimer(chip::System::Clock::Seconds16(5), restart, this);
        if (err != CHIP_NO_ERROR) {
            ESP_LOGE("subscription", "retry timer: %s", err.AsString());
        }
    }
    void OnReportBegin(const target_t &) override
    {
        const auto &listener = core->listener;
        if (reports != report_state::retry && !report_open && core->listener_installed && listener.report_begin) {
            report_open = true;
            listener.report_begin(core, node_id, reports == report_state::initial, listener.user_ctx);
        }
    }

    void OnAttribute(const target_t &, const chip::app::ConcreteDataAttributePath &path, chip::TLV::TLVReader *value,
                     const chip::app::StatusIB &status) override
    {
        const auto &listener = core->listener;
        if (report_open && listener.attribute_reported) {
            const core::listener::attribute_report report = {
                .path = {.endpoint = {.node_id = node_id, .endpoint_id = path.mEndpointId},
                         .cluster_id = path.mClusterId,
                         .attribute_id = path.mAttributeId},
                .data = value,
                .error = status.ToChipError(),
            };
            listener.attribute_reported(core, &report, listener.user_ctx);
        }
    }

    void OnReportEnd(const target_t &, CHIP_ERROR error) override
    {
        // The initial snapshot may span several report boundaries.
        if (error != CHIP_NO_ERROR || reports == report_state::updates) {
            finish_report(error);
        }
    }

    void OnStateChanged(const target_t &, subscribe::state_t state, CHIP_ERROR error) override
    {
        if (state == subscribe::state_t::active && reports == report_state::initial && core->listener_installed) {
            if (finish_report(CHIP_NO_ERROR) == ESP_OK) {
                reports = report_state::updates;
            } else {
                retry_initial();
            }
        } else if (state == subscribe::state_t::backoff || state == subscribe::state_t::terminated) {
            offline(error);
        }
    }

    esp_err_t finish_report(CHIP_ERROR error)
    {
        if (!report_open) {
            return ESP_ERR_INVALID_STATE;
        }
        report_open = false;
        const auto &listener = core->listener;
        if (listener.report_end) {
            return listener.report_end(core, node_id, core::from_chip_error(error), listener.user_ctx);
        }
        return ESP_ERR_INVALID_STATE;
    }

    void offline(CHIP_ERROR error)
    {
        chip::DeviceLayer::SystemLayer().CancelTimer(restart, this);
        reports = report_state::initial;
        finish_report(error == CHIP_NO_ERROR ? CHIP_ERROR_CONNECTION_ABORTED : error);
        const auto &listener = core->listener;
        if (core->listener_installed && listener.node_offline) {
            listener.node_offline(core, node_id, listener.user_ctx);
        }
    }

    fabric_core_handle_t core;
    uint64_t node_id;
    bool report_open = false;
};

esp_err_t core::subscriptions::start(fabric_core_handle_t core, size_t index)
{
    auto *&subscription = core->subscriptions[index];
    if (!subscription) {
        subscription = chip::Platform::New<entry>(core, core->node_ids[index]);
        if (!subscription) {
            return ESP_ERR_NO_MEM;
        }
    }
    return core::from_chip_error(subscription->start());
}

esp_err_t core::subscriptions::start_all(fabric_core_handle_t core)
{
    for (size_t i = 0; i < core->node_count; ++i) {
        const esp_err_t error = core::subscriptions::start(core, i);
        if (error != ESP_OK) {
            core::subscriptions::stop_all(core);
            return error;
        }
    }
    return ESP_OK;
}

void core::subscriptions::stop(entry *subscription)
{
    if (subscription) {
        subscription->stop();
        chip::Platform::Delete(subscription);
    }
}

void core::subscriptions::stop_all(fabric_core_handle_t core)
{
    for (size_t i = 0; i < core->node_count; ++i) {
        core::subscriptions::stop(core->subscriptions[i]);
        core->subscriptions[i] = nullptr;
    }
}

esp_err_t core::subscriptions::retry(fabric_core_handle_t core, size_t index)
{
    auto *subscription = core->subscriptions[index];
    if (!subscription || subscription->handle.state() == subscribe::state_t::terminated) {
        return core::subscriptions::start(core, index);
    }
    if (subscription->handle.state() == subscribe::state_t::backoff) {
        return core::from_chip_error(subscription->handle.retry_now());
    }
    return ESP_OK; // Already connecting or active.
}
