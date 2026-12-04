#pragma once
#include "fabric_automation.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FABRIC_HTTP_AUTHORIZATION_SIZE 40 // "Bearer " + 32 hex digits + NUL
esp_err_t fabric_http_start(fabric_handle_t fabric, fabric_automation_handle_t automation);
// Trusted local console only. Never return the current token from a network getter.
void fabric_http_authorization_copy(char out[FABRIC_HTTP_AUTHORIZATION_SIZE]);

#ifdef __cplusplus
}
#endif
