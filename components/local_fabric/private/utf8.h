#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Return true if any input was omitted. Never split a UTF-8 code point.
static inline bool fabric_utf8_copy(char *dest, size_t n, const char *text)
{
    if (!text) {
        text = "";
    }
    if (!n) {
        return *text != 0;
    }
    if (strlcpy(dest, text, n) < n) {
        return false;
    }
    size_t end = n - 1;
    while (end && ((uint8_t)text[end] & 0xc0u) == 0x80u) {
        --end;
    }
    dest[end] = 0;
    return true;
}
