#pragma once
#include "fabric_automation.h"
#ifdef __cplusplus
extern "C" {
#endif
void mcp_heap_profile(fabric_manager_handle_t manager, fabric_automation_t automation, uint32_t device,
                      void (*report_pressure)(fabric_manager_handle_t, int16_t));
#ifdef __cplusplus
}
#endif
