#pragma once
#include "fabric_automation.h"

esp_err_t automation_clock_start(fabric_automation_t service, const char *timezone, const char *server);
void automation_clock_stop(void);
