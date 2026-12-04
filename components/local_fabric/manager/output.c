#include <limits.h>
#include <stdbool.h>
#include <string.h>
#include "private/json.h"

static void fail(fabric_json_output_t *out)
{
    cJSON_free(out->data);
    out->data = NULL;
}

void fabric_json_begin(fabric_json_output_t *out, size_t initial)
{
    out->capacity = initial ? initial : 1;
    out->used = 0;
    out->data = out->capacity <= INT_MAX ? cJSON_malloc(out->capacity) : NULL;
    if (out->data) {
        out->data[0] = 0;
    }
}

static void append(fabric_json_output_t *out, const char *text, size_t len)
{
    if (!out->data) {
        return;
    }
    if (len >= INT_MAX - out->used) {
        fail(out);
        return;
    }
    size_t needed = out->used + len + 1;
    if (needed > out->capacity) {
        size_t capacity = out->capacity <= INT_MAX / 2 ? out->capacity * 2 : needed;
        if (capacity < needed) {
            capacity = needed;
        }
        char *grown = cJSON_malloc(capacity);
        if (!grown) {
            fail(out);
            return;
        }
        memcpy(grown, out->data, out->used);
        cJSON_free(out->data);
        out->data = grown;
        out->capacity = capacity;
    }
    memcpy(out->data + out->used, text, len + 1);
    out->used += len;
}

void fabric_json_raw(fabric_json_output_t *out, const char *literal)
{
    append(out, literal, strlen(literal));
}

void fabric_json_value(fabric_json_output_t *out, const cJSON *value)
{
    if (!out->data) {
        return;
    }
    char *tail = out->data + out->used;
    if (value && cJSON_PrintPreallocated((cJSON *)value, tail, out->capacity - out->used, false)) {
        out->used += strlen(tail);
        return;
    }
    // cJSON may have written a partial value; append from the unchanged offset.
    char *printed = value ? cJSON_PrintUnformatted(value) : NULL;
    if (printed) {
        append(out, printed, strlen(printed));
    } else {
        fail(out);
    }
    cJSON_free(printed);
}

void fabric_json_string(fabric_json_output_t *out, const char *value)
{
    cJSON item = {.type = cJSON_String, .valuestring = (char *)value};
    fabric_json_value(out, &item);
}

void fabric_json_number(fabric_json_output_t *out, double value)
{
    cJSON item = {.type = cJSON_Number};
    cJSON_SetNumberValue(&item, value);
    fabric_json_value(out, &item);
}
