#pragma once
#include "web_routes.h"
#define MCP_VERSION "2026-07-28"
#define MCP_META "io.modelcontextprotocol/"
#define MCP_COMPLETE "{\"resultType\":\"complete\"}"
#define MCP_CACHE "\"ttlMs\":0,\"cacheScope\":\"private\""
enum { MCP_STATUS, MCP_METADATA, MCP_STATE, MCP_DEVICE_ACTIVITY, MCP_NODES, MCP_AUTOMATION_WEATHER, MCP_RULES, MCP_HOOKS, MCP_TRACES, MCP_RESOURCE_COUNT };
extern const char *const mcp_resource_uris[MCP_RESOURCE_COUNT];
bool mcp_property_path(const char *uri, fabric_property_path_t *path);
esp_err_t mcp_get_property(const fabric_property_path_t *path, cJSON **prop);
int32_t mcp_resource_index(const char *uri, bool web_ui);
esp_err_t mcp_catalog_request(httpd_req_t *req, const char *id, const char *method, const cJSON *params, bool web_ui);
void mcp_catalog_init(fabric_handle_t fabric, fabric_automation_handle_t automation);
esp_err_t mcp_subscriptions_start(fabric_handle_t fabric, fabric_automation_handle_t automation);
esp_err_t mcp_subscriptions_listen(httpd_req_t *req, const char *id, const cJSON *params, bool web_ui);
esp_err_t mcp_result(httpd_req_t *req, const char *id, const char *result);
char *mcp_text_reply(const char *id, const char *const prefix[], size_t count, const char *text);
// Consumes the reply buffer; NULL sends a capacity error.
esp_err_t mcp_send_reply(httpd_req_t *req, char *body);
esp_err_t mcp_error(httpd_req_t *req, const char *id, int32_t code, const char *message);
esp_err_t mcp_unavailable(httpd_req_t *req);
