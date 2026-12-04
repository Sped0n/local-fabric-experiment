/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "manager/manager.h"
#include "private/lock_guard.h"

#include "esp_check.h"
#include "esp_log.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <app/data-model/Decode.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {

const char *const kTag = "fabric_manager_report";
constexpr uint32_t kDescriptorClusterId = UINT32_C(0x001d);
constexpr uint32_t kDeviceTypeListAttributeId = UINT32_C(0x0000);
constexpr uint32_t kServerListAttributeId = UINT32_C(0x0001);
constexpr uint32_t kPartsListAttributeId = UINT32_C(0x0003);
constexpr uint32_t kTagListAttributeId = UINT32_C(0x0004);

int32_t endpoint_index(data_model::report &transaction, uint16_t id)
{
    for (size_t i = 0; i < transaction.endpoint_count; i++) {
        if (transaction.endpoint_ids[i] == id) {
            return i;
        }
    }
    if (transaction.endpoint_count == CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS) {
        return -1;
    }
    transaction.endpoint_ids[transaction.endpoint_count] = id;
    return transaction.endpoint_count++;
}
data_model::reported_endpoint *get_endpoint(data_model::report &transaction, uint16_t id)
{
    int32_t i = endpoint_index(transaction, id);
    return i < 0 ? nullptr : &transaction.descriptor->endpoints[i];
}

CHIP_ERROR decode_device_type_list(chip::TLV::TLVReader &reader, data_model::reported_endpoint &endpoint)
{
    using DeviceTypes = chip::app::Clusters::Descriptor::Attributes::DeviceTypeList::TypeInfo::DecodableType;
    DeviceTypes values;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, values));
    endpoint.device_type_count = 0;
    auto iterator = values.begin();
    while (iterator.Next()) {
        const auto type = iterator.GetValue().deviceType;
        auto *end = endpoint.device_types + endpoint.device_type_count;
        if (std::find(endpoint.device_types, end, type) != end) {
            continue;
        }
        VerifyOrReturnError(endpoint.device_type_count < std::size(endpoint.device_types), CHIP_ERROR_BUFFER_TOO_SMALL);
        endpoint.device_types[endpoint.device_type_count++] = type;
    }
    return iterator.GetStatus();
}

void remove_relationships(data_model::report &transaction, uint16_t parent_endpoint_id)
{
    size_t output = 0;
    for (size_t index = 0; index < transaction.descriptor->relationship_count; ++index) {
        if (transaction.descriptor->relationships[index].parent_endpoint_id != parent_endpoint_id) {
            transaction.descriptor->relationships[output++] = transaction.descriptor->relationships[index];
        }
    }
    transaction.descriptor->relationship_count = output;
}

bool record_relationship(data_model::report &transaction, uint16_t parent_endpoint_id, uint16_t child_endpoint_id)
{
    if (parent_endpoint_id == child_endpoint_id) {
        return false;
    }
    for (size_t index = 0; index < transaction.descriptor->relationship_count; ++index) {
        const auto &relationship = transaction.descriptor->relationships[index];
        if (relationship.parent_endpoint_id == parent_endpoint_id &&
            relationship.child_endpoint_id == child_endpoint_id) {
            return true;
        }
    }
    if (transaction.descriptor->relationship_count >= CONFIG_FABRIC_MANAGER_MAX_REPORT_RELATIONSHIPS) {
        return false;
    }
    transaction.descriptor->relationships[transaction.descriptor->relationship_count++] = {
        .parent_endpoint_id = parent_endpoint_id,
        .child_endpoint_id = child_endpoint_id,
    };
    return true;
}

CHIP_ERROR decode_parts_list(chip::TLV::TLVReader &reader, data_model::report &transaction, uint16_t parent_endpoint_id)
{
    using Parts = chip::app::Clusters::Descriptor::Attributes::PartsList::TypeInfo::DecodableType;
    Parts values;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, values));
    remove_relationships(transaction, parent_endpoint_id);
    auto iterator = values.begin();
    while (iterator.Next()) {
        const uint16_t child = iterator.GetValue();
        VerifyOrReturnError(record_relationship(transaction, parent_endpoint_id, child), CHIP_ERROR_BUFFER_TOO_SMALL);
        VerifyOrReturnError(get_endpoint(transaction, child) != nullptr, CHIP_ERROR_BUFFER_TOO_SMALL);
    }
    return iterator.GetStatus();
}

CHIP_ERROR decode_server_list(chip::TLV::TLVReader &reader, data_model::reported_endpoint &endpoint)
{
    using Servers = chip::app::Clusters::Descriptor::Attributes::ServerList::TypeInfo::DecodableType;
    Servers values;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, values));
    endpoint.cluster_mask = 0;
    endpoint.server_list_reported = true;
    auto iterator = values.begin();
    while (iterator.Next()) {
        const size_t index = data_model::cluster_index(iterator.GetValue());
        if (index < data_model::cluster_count()) {
            endpoint.cluster_mask |= UINT32_C(1) << index;
        }
    }
    return iterator.GetStatus();
}

CHIP_ERROR decode_tag_list(chip::TLV::TLVReader &reader, char (&label)[MANAGER_ENDPOINT_NAME_MAX])
{
    using Tags = chip::app::Clusters::Descriptor::Attributes::TagList::TypeInfo::DecodableType;
    Tags values;
    ReturnErrorOnFailure(chip::app::DataModel::Decode(reader, values));


    const char *location = nullptr;
    const char *position = nullptr;
    size_t count = 0;
    auto iterator = values.begin();
    while (count < CONFIG_FABRIC_MANAGER_MAX_TAGS_PER_ENDPOINT && iterator.Next()) {
        ++count;
        const auto &tag = iterator.GetValue();
        if (tag.label.HasValue() && !tag.label.Value().IsNull() && !label[0]) {
            const auto text = tag.label.Value().Value();
            const char *first = text.data();
            size_t length = text.size();
            while (length && *first == ' ') {
                ++first;
                --length;
            }
            while (length && first[length - 1] == ' ') {
                --length;
            }
            if (length && length < sizeof(label)) {
                bool printable = true;
                for (size_t index = 0; index < length; ++index) {
                    if (static_cast<uint8_t>(first[index]) < 0x20 || first[index] == 0x7f) {
                        printable = false;
                    }
                }
                if (printable) {
                    memcpy(label, first, length);
                    label[length] = '\0';
                }
            }
        }
        if (!tag.mfgCode.IsNull()) {
            continue;
        }
        // Matter Standard Namespaces: Common Location 0x06, Position 0x08.
        if (tag.namespaceID == 0x06 && !location) {
            static const char *const kLocation[] = {
                "Indoor",
                "Outdoor",
                "Inside",
                "Outside",
            };
            if (tag.tag < sizeof(kLocation) / sizeof(kLocation[0])) {
                location = kLocation[tag.tag];
            }
        } else if (tag.namespaceID == 0x08 && !position) {
            static const char *const kPosition[] = {
                "Left", "Right", "Top", "Bottom", "Middle",
            };
            if (tag.tag < sizeof(kPosition) / sizeof(kPosition[0])) {
                position = kPosition[tag.tag];
            }
        }
    }
    if (count < CONFIG_FABRIC_MANAGER_MAX_TAGS_PER_ENDPOINT) {
        ReturnErrorOnFailure(iterator.GetStatus());
    }
    if (!label[0] && location && position) {
        snprintf(label, sizeof(label), "%s %s", location, position);
    } else if (!label[0] && (location || position)) {
        snprintf(label, sizeof(label), "%s", location ? location : position);
    }
    return CHIP_NO_ERROR;
}

CHIP_ERROR record_descriptor(chip::TLV::TLVReader &reader, data_model::report &transaction, uint16_t endpoint_id,
                             uint32_t attribute_id)
{
    if (attribute_id == kTagListAttributeId) {
        char name[MANAGER_ENDPOINT_NAME_MAX] = {};
        CHIP_ERROR error = decode_tag_list(reader, name);
        if (error != CHIP_NO_ERROR) {
            ESP_LOGW(kTag, "ignore invalid TagList on endpoint %u: %s", endpoint_id, error.AsString());
            return CHIP_NO_ERROR;
        }
        VerifyOrReturnError(endpoint_index(transaction, endpoint_id) >= 0, CHIP_ERROR_BUFFER_TOO_SMALL);
        auto *row = transaction.names;
        while (row && row->id != endpoint_id) {
            row = row->next;
        }
        if (!row) {
            row = fabric_new_array<data_model::endpoint_name>(1);
            VerifyOrReturnError(row, CHIP_ERROR_NO_MEMORY);
            row->id = endpoint_id;
            row->next = transaction.names;
            transaction.names = row;
        }
        memcpy(row->text, name, sizeof(name));
        return CHIP_NO_ERROR;
    }
    if (!transaction.descriptor) {
        return CHIP_NO_ERROR;
    }
    auto *endpoint = get_endpoint(transaction, endpoint_id);
    VerifyOrReturnError(endpoint, CHIP_ERROR_BUFFER_TOO_SMALL);
    switch (attribute_id) {
    case kDeviceTypeListAttributeId:
        return decode_device_type_list(reader, *endpoint);
    case kServerListAttributeId:
        return decode_server_list(reader, *endpoint);
    case kPartsListAttributeId:
        return decode_parts_list(reader, transaction, endpoint_id);

    default:
        return CHIP_NO_ERROR;
    }
}

bool copy_committed_state(fabric_handle_t manager, uint64_t node_id, uint16_t endpoint_id,
                          const data_model::cluster_adapter *adapter, data_model::cluster_state *out_state)
{
    fabric::lock_guard lock(manager->state_mutex);
    for (size_t endpoint_index = 0; endpoint_index < manager->set.endpoint_count; ++endpoint_index) {
        const auto &endpoint = manager->set.endpoints[endpoint_index];
        const auto &device = manager->set.devices[endpoint.device_index];
        if (device.node_id != node_id || endpoint.endpoint_id != endpoint_id) {
            continue;
        }
        for (size_t offset = 0; offset < endpoint.cluster_count; ++offset) {
            const auto &cluster = manager->set.clusters[endpoint.first_cluster + offset];
            if (cluster.adapter == adapter) {
                *out_state = cluster.state;
                return true;
            }
        }
    }
    return false;
}

CHIP_ERROR record_cluster_attribute(fabric_handle_t manager, chip::TLV::TLVReader &reader,
                                    data_model::report &transaction, uint16_t endpoint_id, uint32_t cluster_id,
                                    uint32_t attribute_id)
{
    const size_t index = data_model::cluster_index(cluster_id);
    const auto *adapter = data_model::cluster_at(index);
    if (!adapter) {
        return CHIP_NO_ERROR;
    }
    if (transaction.descriptor) {
        auto *endpoint = get_endpoint(transaction, endpoint_id);
        VerifyOrReturnError(endpoint, CHIP_ERROR_BUFFER_TOO_SMALL);
        if (!endpoint->server_list_reported) {
            endpoint->cluster_mask |= UINT32_C(1) << index;
        }
    } else if (endpoint_index(transaction, endpoint_id) < 0) {
        return CHIP_ERROR_BUFFER_TOO_SMALL;
    }

    size_t endpoint_clusters = 0;
    data_model::reported_cluster *cluster = nullptr;
    for (auto &entry : transaction.clusters()) {
        if (entry.endpoint_id != endpoint_id) {
            continue;
        }
        ++endpoint_clusters;
        if (entry.adapter_index == index) {
            cluster = &entry;
            break;
        }
    }
    data_model::cluster_state decoded = {};
    if (cluster) {
        decoded = cluster->state;
    } else if (!transaction.descriptor) {
        copy_committed_state(manager, transaction.node_id, endpoint_id, adapter, &decoded);
    }
    CHIP_ERROR error = adapter->decode_attribute(attribute_id, reader, &decoded);
    if (error == CHIP_ERROR_NOT_FOUND) {
        return CHIP_NO_ERROR;
    }
    ReturnErrorOnFailure(error);
    if (!cluster) {
        VerifyOrReturnError(endpoint_clusters < CONFIG_FABRIC_MANAGER_MAX_CLUSTERS_PER_ENDPOINT,
                            CHIP_ERROR_BUFFER_TOO_SMALL);
        cluster = transaction.append_cluster();
        VerifyOrReturnError(cluster, CHIP_ERROR_BUFFER_TOO_SMALL);
        cluster->endpoint_id = endpoint_id;
        cluster->adapter_index = static_cast<uint8_t>(index);
    }
    cluster->state = std::move(decoded);
    return CHIP_NO_ERROR;
}

data_model::report *find_report(fabric_handle_t manager, uint64_t node_id)
{
    for (auto *transaction = manager->reports; transaction; transaction = transaction->next) {
        if (transaction->node_id == node_id) {
            return transaction;
        }
    }
    return nullptr;
}

data_model::report *take_report(fabric_handle_t manager, uint64_t node_id)
{
    auto **link = &manager->reports;
    while (*link) {
        if ((*link)->node_id == node_id) {
            auto *transaction = *link;
            *link = transaction->next;
            transaction->next = nullptr;
            return transaction;
        }
        link = &(*link)->next;
    }
    return nullptr;
}

// Snapshots may reorder surviving devices. Compare directory entries by stable ID, not array position.
static bool same_identities(const data_model::device_set &a, const data_model::device_set &b)
{
    if (a.device_count != b.device_count) {
        return false;
    }
    for (size_t i = 0; i < a.device_count; i++) {
        const auto &x = a.devices[i];
        size_t j = 0;
        while (j < b.device_count && b.devices[j].id != x.id) {
            j++;
        }
        if (j == b.device_count) {
            return false;
        }
        const auto &y = b.devices[j];
        if (x.node_id != y.node_id || x.root_endpoint_id != y.root_endpoint_id || strcmp(x.type, y.type) ||
            strcmp(x.name, y.name) || strcmp(x.room, y.room)) {
            return false;
        }
    }
    return true;
}
esp_err_t commit_snapshot(fabric_handle_t manager, const data_model::report &transaction)
{
    data_model::device_set replacement = {};
    esp_err_t error = ESP_OK;
    {
        fabric::lock_guard lock(manager->state_mutex);
        const auto previous_next_id = manager->next_device_id;
        error = data_model::model::replace_node(manager, transaction, &replacement);
        const bool identities_changed = error == ESP_OK && !same_identities(manager->set, replacement);
        if (error == ESP_OK && (identities_changed || previous_next_id != manager->next_device_id)) {
            error = data_model::store::save(manager, replacement.devices, replacement.device_count,
                                            manager->next_device_id);
        }
        if (error == ESP_OK) {
            data_model::device_set previous = manager->set;
            manager->set = replacement;
            uint32_t views = FABRIC_DEVICE_STATE; // Includes properties removed by this replacement.
            if (identities_changed) {
                views |= FABRIC_DEVICE_METADATA | FABRIC_MATTER_NODES;
            }
            manager::signal_changes(manager, {views, UINT32_MAX});
            replacement = {};
            data_model::model::free(&previous);
        } else {
            manager->next_device_id = previous_next_id;
        }
    }
    data_model::model::free(&replacement);
    return error;
}

} // namespace

data_model::reported_cluster *data_model::report::append_cluster()
{
    constexpr size_t limit = CONFIG_FABRIC_MANAGER_MAX_ENDPOINTS * CONFIG_FABRIC_MANAGER_MAX_CLUSTERS_PER_ENDPOINT;
    if (count >= limit) {
        return nullptr;
    }
    if (count == capacity) {
        const size_t next = std::min(2 * capacity, limit);
        auto *larger = fabric_new_array<reported_cluster>(next);
        if (!larger) {
            return nullptr;
        }
        std::move(storage, storage + count, larger);
        if (storage != inline_clusters) {
            fabric_delete_array(storage, capacity);
        }
        storage = larger;
        capacity = next;
    }
    return &storage[count++];
}

const char *data_model::report::name_for(uint16_t id) const
{
    for (auto *row = names; row; row = row->next) {
        if (row->id == id) {
            return row->text;
        }
    }
    return nullptr;
}

data_model::report::~report()
{
    while (names) {
        auto *next = names->next;
        fabric_delete_array(names, 1);
        names = next;
    }
    fabric_delete_array(descriptor, 1);
    if (storage != inline_clusters) {
        fabric_delete_array(storage, capacity);
    }
}

void data_model::free_report(report *transaction)
{
    fabric_delete_array(transaction, 1);
}

void data_model::report_begin(fabric_core_handle_t, uint64_t node_id, bool initial_report, void *user_ctx)
{
    auto manager = static_cast<fabric_handle_t>(user_ctx);
    if (!manager || find_report(manager, node_id)) {
        return;
    }
    auto *transaction = fabric_new_array<data_model::report>(1);
    if (transaction) {
        transaction->node_id = node_id;

        if (initial_report) {
            transaction->descriptor = fabric_new_array<report_descriptor>(1);
            transaction->discard = !transaction->descriptor;
        }
        transaction->next = manager->reports;
        manager->reports = transaction;
    }
}

void data_model::attribute_reported(fabric_core_handle_t, const core::listener::attribute_report *report, void *user_ctx)
{
    auto manager = static_cast<fabric_handle_t>(user_ctx);
    if (!manager || !report || !report->data || report->error != CHIP_NO_ERROR) {
        return;
    }
    auto *transaction = find_report(manager, report->path.endpoint.node_id);
    if (!transaction || transaction->discard) {
        return;
    }
    chip::TLV::TLVReader reader = *report->data;
    CHIP_ERROR error = CHIP_NO_ERROR;
    if (report->path.cluster_id == kDescriptorClusterId) {
        error = record_descriptor(reader, *transaction, report->path.endpoint.endpoint_id, report->path.attribute_id);
        if (error != CHIP_NO_ERROR) {
            transaction->discard = true;
        }
    } else {
        error = record_cluster_attribute(manager, reader, *transaction, report->path.endpoint.endpoint_id,
                                         report->path.cluster_id, report->path.attribute_id);
        if (error == CHIP_ERROR_NO_MEMORY || error == CHIP_ERROR_BUFFER_TOO_SMALL) {
            transaction->discard = true;
        }
    }
    if (error != CHIP_NO_ERROR) {
        ESP_LOGW(kTag, "ignore invalid report path 0x%04" PRIx32 "/0x%04" PRIx32 ": %s", report->path.cluster_id,
                 report->path.attribute_id, error.AsString());
    }
}

esp_err_t data_model::report_end(fabric_core_handle_t, uint64_t node_id, esp_err_t error, void *user_ctx)
{
    auto manager = static_cast<fabric_handle_t>(user_ctx);
    if (!manager) {
        return ESP_ERR_INVALID_ARG;
    }
    auto *transaction = take_report(manager, node_id);
    if (!transaction) {
        return ESP_ERR_NO_MEM;
    }

    if (transaction->discard && error == ESP_OK) {
        error = ESP_FAIL;
    }
    if (error != ESP_OK) {
        ESP_LOGW(kTag, "discard report for node 0x%" PRIx64, transaction->node_id);
    } else if (transaction->descriptor) {
        error = commit_snapshot(manager, *transaction);
        if (error != ESP_OK) {
            ESP_LOGE(kTag, "failed to commit snapshot: %s", esp_err_to_name(error));
        }
    } else {
        fabric::lock_guard lock(manager->state_mutex);
        manager::signal_changes(manager, model::apply(manager, *transaction));
    }
    free_report(transaction);
    return error;
}
