#pragma once
#include "cJSON.h"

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
