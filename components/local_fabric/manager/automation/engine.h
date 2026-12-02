#pragma once
#include "fabric_automation.h"

// Source callbacks only invalidate cached inputs; rule evaluation stays on the worker.
void automation_weather_changed(fabric_automation_t service);
void fabric_automation_clock_synchronized(fabric_automation_t service);
