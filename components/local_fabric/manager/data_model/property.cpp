#include <cstring>
#include "manager/manager.h"

uint32_t data_model::record_changes(device_activity_t *history, uint32_t device, uint16_t endpoint,
                                    const cluster_adapter &adapter, const cluster_state &before,
                                    const cluster_state &after)
{
    // Mode labels/tags are public immutable metadata, not changes to the selected value.
    uint32_t changes = before.metadata.get() != after.metadata.get() &&
            !cJSON_Compare(before.metadata.get(), after.metadata.get(), true)
        ? FABRIC_DEVICE_STATE
        : 0;
    for (size_t i = 0; i < adapter.property_count; i++) {
        const auto a = adapter.property(before, i), b = adapter.property(after, i);
        if (!a.name && !b.name) {
            continue;
        }
        if (!a.name || !b.name) {
            changes |= FABRIC_DEVICE_STATE;
            continue;
        }
        if (a.choices != b.choices || a.actions != b.actions || a.action_min != b.action_min ||
            a.action_max != b.action_max) {
            changes |= FABRIC_DEVICE_STATE;
        }
        if (a.type == b.type &&
            (a.type == property_type::unknown || (a.type == property_type::boolean && a.boolean == b.boolean) ||
             (a.type == property_type::number && a.number == b.number) ||
             (a.type == property_type::text && !strcmp(a.text, b.text)))) {
            continue;
        }
        changes |= FABRIC_DEVICE_STATE;
        if (a.type != property_type::unknown) {
            manager::activity::append(history, device, endpoint, adapter.key, b);
            changes |= FABRIC_DEVICE_ACTIVITY;
        }
    }
    return changes;
}
