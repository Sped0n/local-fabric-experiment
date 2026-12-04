#pragma once
#include "cJSON.h"
#include "fabric_automation.h"

bool hooks_valid(const fabric_automation_hook_t *hooks, size_t count);
const fabric_automation_hook_t *hook_find(const fabric_automation_hook_t *hooks, size_t count, const char *name);
bool hook_args_valid(const fabric_automation_hook_t *hook, const cJSON *args);
esp_err_t hooks_json(const fabric_automation_hook_t *hooks, size_t count, char **out);
