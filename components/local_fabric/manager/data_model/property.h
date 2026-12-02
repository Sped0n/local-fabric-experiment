#pragma once
#include <stdint.h>
namespace data_model {
// Borrowed public value. Strings used by the single-property adapters are static.
enum class property_type : uint8_t { unknown, number, text, boolean };
struct property_value {
    const char *name;
    const char *unit;
    property_type type;
    double number;
    const char *text;
    uint16_t choices, actions;
    double action_min, action_max;
};
} // namespace data_model
