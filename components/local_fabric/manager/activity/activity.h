#pragma once
#include "fabric.h"
#include "sdkconfig.h"
#include "manager/data_model/property.h"
#include "private/ring.h"

#define DEVICE_ACTIVITY_CAPACITY CONFIG_FABRIC_DEVICE_ACTIVITY_CAPACITY
// Schema strings have static adapter lifetime. Device-reported values are owned.
typedef struct {
    int64_t wall_ms;
    const char *cluster, *property, *unit;
    uint32_t device;
    uint16_t endpoint;
    uint8_t type;
    bool truncated;
    union {
        double number;
        bool boolean;
        char text[40];
    } value;
} device_activity_entry_t;
typedef struct {
    device_activity_entry_t entries[DEVICE_ACTIVITY_CAPACITY];
    ring_index_t ring;
} device_activity_t;
namespace manager::activity {
void append(device_activity_t *activity, uint32_t device, uint16_t endpoint, const char *cluster,
                            const data_model::property_value &property);
} // namespace manager::activity
