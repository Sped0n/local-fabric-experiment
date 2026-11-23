#pragma once
#include "cJSON.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Append a fixed response shape. On success, release data with cJSON_free(); on failure it stays NULL.
typedef struct {
    char *data;
    size_t used, capacity;
} fabric_json_output_t;
void fabric_json_begin(fabric_json_output_t *out, size_t initial);
void fabric_json_raw(fabric_json_output_t *out, const char *literal); // Trusted syntax only.
void fabric_json_value(fabric_json_output_t *out, const cJSON *value);
void fabric_json_string(fabric_json_output_t *out, const char *value);
void fabric_json_number(fabric_json_output_t *out, double value);

#ifdef __cplusplus
}
#endif

// Append to an array. The returned object is borrowed from the array, or NULL on failure.
static inline cJSON *fabric_json_append_object(cJSON *array)
{
    cJSON *row = cJSON_CreateObject();
    if (!cJSON_AddItemToArray(array, row)) {
        cJSON_Delete(row);
        return NULL;
    }
    return row;
}
