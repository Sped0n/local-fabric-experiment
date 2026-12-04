/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "core/core.h"
#include "manager/manager.h"
#include "esp_check.h"
#include "private/alloc.h"

#include "cJSON.h"
#include "esp_matter.h"
#include "esp_matter_client.h"
#include "esp_matter_controller_client.h"
#include "json_to_tlv.h"
#include "tlv_to_json.h"

#include <app/ReadClient.h>
#include <app/WriteClient.h>
#include <lib/core/TLV.h>
#include <platform/CHIPDeviceLayer.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {

constexpr char kTag[] = "fabric_core";
namespace client = esp_matter::client;

template <typename... Outputs>
class core_operation {
    using callback = void (*)(void *, esp_err_t, Outputs...);

public:
    core_operation(fabric_core_handle_t core, uint64_t node, callback cb, void *ctx)
        : core_(core)
        , node_id_(node)
        , completion_cb_(cb)
        , user_ctx_(ctx)
    {
    }
    virtual ~core_operation() = default;
    esp_err_t mark_pending() { return core::request::begin(core_); }
    void abandon()
    {
        core::request::end(core_);
        delete this;
    }

protected:
    chip::ScopedNodeId target() const
    {
        return chip::ScopedNodeId(node_id_,
                                  esp_matter::controller::matter_controller_client::get_instance().get_fabric_index());
    }
    void finish(esp_err_t error, Outputs... outputs)
    {
        fabric_core_handle_t core = core_;
        if (completion_cb_) {
            completion_cb_(user_ctx_, error, outputs...);
        }
        delete this;
        core::request::end(core);
    }
    fabric_core_handle_t core_;
    uint64_t node_id_;

private:
    callback completion_cb_;
    void *user_ctx_;
};

using status_operation = core_operation<>;

void copy_value_text(fabric_core_value_t &value, const char *data, size_t size)
{
    const size_t copied = std::min(size, sizeof(value.text) - 1);
    memcpy(value.text, data, copied);
    value.text[copied] = '\0';
    value.truncated = copied != size;
}

CHIP_ERROR decode_tlv_value(chip::TLV::TLVReader &reader, fabric_core_value_t &value)
{
    value = {};
    switch (reader.GetType()) {
    case chip::TLV::kTLVType_Null:
        value.type = FABRIC_CORE_VALUE_NULL;
        return CHIP_NO_ERROR;
    case chip::TLV::kTLVType_Boolean:
        value.type = FABRIC_CORE_VALUE_BOOL;
        return reader.Get(value.data.boolean);
    case chip::TLV::kTLVType_SignedInteger:
        value.type = FABRIC_CORE_VALUE_SIGNED;
        return reader.Get(value.data.signed_value);
    case chip::TLV::kTLVType_UnsignedInteger:
        value.type = FABRIC_CORE_VALUE_UNSIGNED;
        return reader.Get(value.data.unsigned_value);
    case chip::TLV::kTLVType_FloatingPointNumber:
        value.type = FABRIC_CORE_VALUE_FLOAT;
        return reader.Get(value.data.float_value);
    case chip::TLV::kTLVType_UTF8String: {
        chip::CharSpan span;
        ReturnErrorOnFailure(reader.Get(span));
        value.type = FABRIC_CORE_VALUE_STRING;
        copy_value_text(value, span.data(), span.size());
        return CHIP_NO_ERROR;
    }
    case chip::TLV::kTLVType_ByteString: {
        chip::ByteSpan span;
        ReturnErrorOnFailure(reader.Get(span));
        value.type = FABRIC_CORE_VALUE_OCTETS;
        static constexpr char kHex[] = "0123456789abcdef";
        const size_t bytes = std::min(span.size(), (sizeof(value.text) - 1) / 2);
        for (size_t index = 0; index < bytes; ++index) {
            value.text[index * 2] = kHex[span[index] >> 4];
            value.text[index * 2 + 1] = kHex[span[index] & 0x0f];
        }
        value.text[bytes * 2] = '\0';
        value.truncated = bytes != span.size();
        return CHIP_NO_ERROR;
    }
    default: {
        chip::TLV::TLVReader copy;
        copy.Init(reader);
        cJSON *json = nullptr;
        esp_err_t error =
            esp_matter::tlv_to_json(copy, &json, esp_matter::tlv_to_json_options{.human_readable_bytes = true});
        VerifyOrReturnError(error == ESP_OK && json != nullptr, CHIP_ERROR_INVALID_TLV_ELEMENT);
        char *text = cJSON_PrintUnformatted(json);
        cJSON_Delete(json);
        VerifyOrReturnError(text != nullptr, CHIP_ERROR_NO_MEMORY);
        value.type = FABRIC_CORE_VALUE_JSON;
        copy_value_text(value, text, strlen(text));
        cJSON_free(text);
        return CHIP_NO_ERROR;
    }
    }
}

class read_operation final : public core_operation<const fabric_core_value_t *>, public client::read_command::delegate {
public:
    using core_operation::core_operation;
    CHIP_ERROR start(const fabric_core_attribute_path_t &path)
    {
        chip::app::AttributePathParams attr(path.endpoint.endpoint_id, path.cluster_id, path.attribute_id);
        return interaction.start(target(), client::read_command::request_t({&attr, 1}), *this);
    }
    void OnAttribute(const client::target_t &, const chip::app::ConcreteDataAttributePath &, chip::TLV::TLVReader *data,
                     const chip::app::StatusIB &status) override
    {
        result = core::from_chip_error(status.ToChipError());
        if (result != ESP_OK || !data) {
            return;
        }
        chip::TLV::TLVReader copy = *data;
        result = core::from_chip_error(decode_tlv_value(copy, value));
    }
    void OnDone(const client::target_t &, CHIP_ERROR err) override
    {
        if (err != CHIP_NO_ERROR) {
            result = core::from_chip_error(err);
        }
        finish(result, result == ESP_OK ? &value : nullptr);
    }

private:
    client::read_command::interaction interaction;
    esp_err_t result = ESP_ERR_NOT_FOUND;
    fabric_core_value_t value = {};
};

class value_encodable final : public chip::app::DataModel::EncodableToTLV {
public:
    explicit value_encodable(const fabric_core_value_t &value)
        : value(value)
    {
    }

    CHIP_ERROR EncodeTo(chip::TLV::TLVWriter &writer, chip::TLV::Tag tag) const override
    {
        if (value.type == FABRIC_CORE_VALUE_JSON) {
            return client::json_encodable(value.text).EncodeTo(writer, tag);
        }

        return encode_scalar(writer, tag);
    }

private:
    CHIP_ERROR encode_octets(chip::TLV::TLVWriter &writer, chip::TLV::Tag tag) const
    {
        const size_t text_length = strnlen(value.text, sizeof(value.text));
        VerifyOrReturnError((text_length & 1U) == 0, CHIP_ERROR_INVALID_ARGUMENT);
        uint8_t bytes[FABRIC_CORE_TEXT_MAX / 2] = {};
        for (size_t index = 0; index < text_length / 2; ++index) {
            const int8_t high = hex_digit(value.text[index * 2]);
            const int8_t low = hex_digit(value.text[index * 2 + 1]);
            VerifyOrReturnError(high >= 0 && low >= 0, CHIP_ERROR_INVALID_ARGUMENT);
            bytes[index] = static_cast<uint8_t>((high << 4) | low);
        }
        return writer.PutBytes(tag, bytes, static_cast<uint32_t>(text_length / 2));
    }

    CHIP_ERROR encode_scalar(chip::TLV::TLVWriter &writer, chip::TLV::Tag tag) const
    {
        switch (value.type) {
        case FABRIC_CORE_VALUE_NULL:
            return writer.PutNull(tag);
        case FABRIC_CORE_VALUE_BOOL:
            return writer.Put(tag, value.data.boolean);
        case FABRIC_CORE_VALUE_SIGNED:
            return writer.Put(tag, value.data.signed_value);
        case FABRIC_CORE_VALUE_UNSIGNED:
            return writer.Put(tag, value.data.unsigned_value);
        case FABRIC_CORE_VALUE_FLOAT:
            return writer.Put(tag, value.data.float_value);
        case FABRIC_CORE_VALUE_STRING:
            return writer.PutString(tag, value.text);
        case FABRIC_CORE_VALUE_OCTETS:
            return encode_octets(writer, tag);
        case FABRIC_CORE_VALUE_JSON:
            return CHIP_ERROR_INCORRECT_STATE;
        default:
            return CHIP_ERROR_INVALID_ARGUMENT;
        }
    }

    static int8_t hex_digit(char digit)
    {
        if (digit >= '0' && digit <= '9') {
            return digit - '0';
        }
        if (digit >= 'a' && digit <= 'f') {
            return digit - 'a' + 10;
        }
        if (digit >= 'A' && digit <= 'F') {
            return digit - 'A' + 10;
        }
        return -1;
    }

    fabric_core_value_t value;
};

class write_operation final : public status_operation, public client::write_command::delegate {
public:
    using status_operation::status_operation;
    CHIP_ERROR start(const fabric_core_attribute_path_t &p, const fabric_core_value_t &v)
    {
        value_encodable encoder(v);
        client::write_command::attribute_write_t attr = {{p.endpoint.endpoint_id, p.cluster_id, p.attribute_id},
                                                         &encoder};
        return interaction.start(target(), {{&attr, 1}, {}}, this);
    }
    void OnResponse(const client::target_t &, const chip::app::ConcreteDataAttributePath &,
                    const chip::app::StatusIB &status) override
    {
        result = status.ToChipError();
    }
    void OnDone(const client::target_t &, CHIP_ERROR err) override
    {
        finish(core::from_chip_error(err == CHIP_NO_ERROR ? result : err));
    }

private:
    CHIP_ERROR result = CHIP_ERROR_INCORRECT_STATE;
    client::write_command::interaction interaction;
};

class invoke_operation final : public status_operation, public client::invoke_command::delegate {
public:
    using status_operation::status_operation;
    CHIP_ERROR start(const fabric_core_command_path_t &p, const char *args)
    {
        constexpr char prefix[] = "{\"0:OBJ\":";
        size_t size, len = strlen(args);
        if (__builtin_add_overflow(len, sizeof(prefix) + 1, &size)) {
            return CHIP_ERROR_NO_MEMORY;
        }
        char *wrapped = static_cast<char *>(fabric_malloc(size));
        if (!wrapped) {
            return CHIP_ERROR_NO_MEMORY;
        }
        memcpy(wrapped, prefix, sizeof(prefix) - 1);
        memcpy(wrapped + sizeof(prefix) - 1, args, len);
        memcpy(wrapped + size - 2, "}", 2);
        client::json_encodable fields(wrapped);
        client::invoke_command::request_t request = {p.endpoint.endpoint_id, p.cluster_id, p.command_id, &fields, {}};
        CHIP_ERROR err = interaction.start(target(), request, this);
        free(wrapped);
        return err;
    }
    void OnResponse(const client::target_t &, const chip::app::ConcreteCommandPath &, const chip::app::StatusIB &status,
                    chip::TLV::TLVReader *) override
    {
        result = status.ToChipError();
    }
    void OnDone(const client::target_t &, CHIP_ERROR err) override
    {
        finish(core::from_chip_error(err == CHIP_NO_ERROR ? result : err));
    }

private:
    CHIP_ERROR result = CHIP_NO_ERROR;
    client::invoke_command::interaction interaction;
};

class remove_operation final : public status_operation {
public:
    remove_operation(fabric_core_handle_t core, uint64_t node_id, fabric_completion_cb_t completion_cb,
                     void *user_ctx)
        : status_operation(core, node_id, completion_cb, user_ctx)
    {
    }

    void removed(CHIP_ERROR chip_error)
    {
        esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
        esp_err_t error = core::from_chip_error(chip_error);
        if (error == ESP_OK) {
            const size_t index = core::node::find(core_, node_id_);
            if (index == core_->node_count) {
                error = ESP_ERR_NOT_FOUND;
            } else {
                // Subscriptions retain node IDs, not array slots. Surviving handles stay live.
                auto *removed = core_->subscriptions[index];
                const size_t last = --core_->node_count;
                core_->node_ids[index] = core_->node_ids[last];
                error = core::store::save_nodes(core_);
                if (error == ESP_OK) {
                    core_->subscriptions[index] = core_->subscriptions[last];
                    core_->subscriptions[last] = nullptr;
                    core::subscriptions::stop(removed);
                    core::listener::notify_node_set_changed(core_);
                } else {
                    core_->node_ids[index] = node_id_;
                    ++core_->node_count;
                }
            }
        }
        finish(error);
    }

};

remove_operation *s_remove_operation;

void core_remove_complete(chip::NodeId node_id, CHIP_ERROR error)
{
    (void)node_id;
    remove_operation *operation = s_remove_operation;
    s_remove_operation = nullptr;
    if (operation != nullptr) {
        operation->removed(error);
    }
}

template <typename Operation, typename Path, typename Callback, typename... Args>
esp_err_t submit(fabric_core_handle_t core, const Path *path, Callback cb, void *ctx, Args &&...args)
{
    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    if (core::node::find(core, path->endpoint.node_id) == core->node_count) {
        return ESP_ERR_NOT_FOUND;
    }
    auto *op = new (std::nothrow) Operation(core, path->endpoint.node_id, cb, ctx);
    if (!op) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = op->mark_pending();
    if (err != ESP_OK) {
        delete op;
        return err;
    }
    err = core::from_chip_error(op->start(*path, args...));
    if (err != ESP_OK) {
        op->abandon();
    }
    return err;
}
} // namespace

esp_err_t fabric_core_read_attribute(fabric_core_handle_t core, const fabric_core_attribute_path_t *path,
                                   fabric_core_read_cb_t completion_cb, void *user_ctx)
{
    ESP_RETURN_ON_FALSE(core && path, ESP_ERR_INVALID_ARG, kTag, "path is required");
    return submit<read_operation>(core, path, completion_cb, user_ctx);
}

esp_err_t fabric_core_write_attribute(fabric_core_handle_t core, const fabric_core_attribute_path_t *path,
                                    const fabric_core_value_t *value, fabric_completion_cb_t completion_cb,
                                    void *user_ctx)
{
    ESP_RETURN_ON_FALSE(core && path && value, ESP_ERR_INVALID_ARG, kTag, "path and value are required");
    return submit<write_operation>(core, path, completion_cb, user_ctx, *value);
}

esp_err_t fabric_core_invoke_command(fabric_core_handle_t core, const fabric_core_command_path_t *path,
                                   const char *arguments_json, fabric_completion_cb_t completion_cb,
                                   void *user_ctx)
{
    ESP_RETURN_ON_FALSE(core && path, ESP_ERR_INVALID_ARG, kTag, "path is required");
    return submit<invoke_operation>(core, path, completion_cb, user_ctx, arguments_json ? arguments_json : "{}");
}

esp_err_t fabric_matter_node_remove(fabric_handle_t fabric, uint64_t matter_node_id,
                                fabric_completion_cb_t completion_cb, void *user_ctx)
{
    auto core = fabric ? fabric->core : nullptr;
    ESP_RETURN_ON_FALSE(core && matter_node_id, ESP_ERR_INVALID_ARG, kTag, "node id is required");
    esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
    if (core::node::find(core, matter_node_id) == core->node_count) {
        return ESP_ERR_NOT_FOUND;
    }
    if (s_remove_operation != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    auto *operation = new (std::nothrow) remove_operation(core, matter_node_id, completion_cb, user_ctx);
    if (operation == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t pending_error = operation->mark_pending();
    if (pending_error != ESP_OK) {
        delete operation;
        return pending_error;
    }
    s_remove_operation = operation;
    esp_err_t error =
        esp_matter::controller::matter_controller_client::get_instance().unpair(matter_node_id, core_remove_complete);
    if (error == ESP_OK) {
        return ESP_OK;
    }
    s_remove_operation = nullptr;
    operation->abandon();
    return error;
}
