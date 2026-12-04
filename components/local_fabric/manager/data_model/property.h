#pragma once
#include <stdint.h>
namespace data_model {
// Borrowed public value. Strings used by the single-property adapters are static.
enum class property_type : uint8_t { unknown, number, text, boolean };
struct property_value {
    const char *name;
    const char *unit;
    property_type type;
    uint16_t choices, actions;
    union {
        double number;
        bool boolean;
        const char *text;
    };
    double action_min, action_max;
};
} // namespace data_model
