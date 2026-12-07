#include "mcp.h"
#include "esp_check.h"
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "mbedtls/base64.h"

esp_err_t mcp_unavailable(httpd_req_t *req)
{
    httpd_resp_set_status(req, "503 Service Unavailable");
    return httpd_resp_sendstr(req, "MCP capacity exhausted");
}
// Reserve space for escapes without allocating a quoted copy. cJSON writes the actual string.
static size_t quoted_capacity(const char *text)
{
    size_t n = 2;
    for (const uint8_t *p = (const uint8_t *)text; *p; ++p) {
        if (n > INT_MAX - 6) {
            return SIZE_MAX;
        }
        if (*p < 32) {
            n += 6; // At most \u00XX.
        } else {
            n += (*p == '"' || *p == '\\') ? 2 : 1;
        }
    }
    return n;
}
static char *build_reply(const char *id, const char *key, const char *const parts[], size_t count, const char *text)
{
    const char *prefix = "{\"jsonrpc\":\"2.0\",\"id\":%s,\"%s\":";
    int head = snprintf(NULL, 0, prefix, id, key);
    const char *suffix = text ? "}]}}" : "}"; // A text result ends with its content item, array, and two objects.
    if (head < 0 || (size_t)head > INT_MAX - strlen(suffix) - 1) {
        return NULL;
    }
    size_t size = (size_t)head + strlen(suffix) + 1;
    for (size_t i = 0; i < count; ++i) {
        if (!parts[i]) {
            return NULL;
        }
        size_t len = strlen(parts[i]);
        if (len > INT_MAX - size) {
            return NULL;
        }
        size += len;
    }
    size_t quoted = text ? quoted_capacity(text) : 0;
    if (quoted > INT_MAX - size) {
        return NULL;
    }
    size += quoted;
    char *body = cJSON_malloc(size);
    if (!body) {
        return NULL;
    }
    snprintf(body, head + 1, prefix, id, key);
    char *tail = body + head;
    for (size_t i = 0; i < count; ++i) {
        size_t len = strlen(parts[i]);
        memcpy(tail, parts[i], len);
        tail += len;
    }
    if (text) {
        cJSON ref = {.type = cJSON_String, .valuestring = (char *)text};
        if (!cJSON_PrintPreallocated(&ref, tail, size - (tail - body), false)) {
            cJSON_free(body);
            return NULL;
        }
        tail += strlen(tail);
    }
    strcpy(tail, suffix);
    return body;
}
esp_err_t mcp_send_reply(httpd_req_t *r, char *body)
{
    if (!body) {
        return mcp_unavailable(r);
    }
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(r, body);
    cJSON_free(body);
    return err;
}
esp_err_t mcp_result(httpd_req_t *r, const char *id, const char *result)
{
    return mcp_send_reply(r, build_reply(id, "result", &result, 1, NULL));
}
char *mcp_text_reply(const char *id, const char *const prefix[], size_t count, const char *text)
{
    return text ? build_reply(id, "result", prefix, count, text) : NULL;
}
esp_err_t mcp_error(httpd_req_t *r, const char *id, int32_t code, const char *message)
{
    char error[180]; // Messages contain fixed text and, optionally, a formatted numeric ID.
    snprintf(error, sizeof(error), "{\"code\":%" PRId32 ",\"message\":\"%s\"}", code, message);
    httpd_resp_set_status(r, code == -32601 ? "404 Not Found" : "400 Bad Request");
    const char *part = error;
    return mcp_send_reply(r, build_reply(id, "error", &part, 1, NULL));
}
enum header_mode { HEADER_REQUIRED, HEADER_OPTIONAL, HEADER_ENCODED };
static bool matches(httpd_req_t *r, const char *header, const char *expected, enum header_mode mode)
{
    char value[256];
    esp_err_t err = httpd_req_get_hdr_value_str(r, header, value, sizeof(value));
    if (mode == HEADER_OPTIONAL && err == ESP_ERR_NOT_FOUND) {
        return true;
    }
    if (!expected || err != ESP_OK) {
        return false;
    }
    if (mode == HEADER_ENCODED && !strncmp(value, "=?base64?", 9)) {
        size_t len = strlen(value), n = 0;
        uint8_t bytes[192];
        return len >= 11 && !strcmp(value + len - 2, "?=") &&
            mbedtls_base64_decode(bytes, sizeof(bytes), &n, (uint8_t *)value + 9, len - 11) == 0 &&
            n == strlen(expected) && !memcmp(bytes, expected, n);
    }
    return !strcmp(value, expected);
}
static const char *string(const cJSON *obj, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
}
static bool valid_id(const cJSON *item)
{
    return cJSON_IsString(item) ||
        (cJSON_IsNumber(item) && isfinite(item->valuedouble) && trunc(item->valuedouble) == item->valuedouble);
}
static esp_err_t dispatch(httpd_req_t *r, const cJSON *obj, const char *id)
{
    const cJSON *params = cJSON_GetObjectItemCaseSensitive(obj, "params"),
                *meta = cJSON_GetObjectItemCaseSensitive(params, "_meta");
    const char *method = string(obj, "method"), *version = string(meta, MCP_META "protocolVersion");
    if (!method || !string(obj, "jsonrpc") || strcmp(string(obj, "jsonrpc"), "2.0")) {
        return mcp_error(r, "null", -32600, "Invalid request");
    }
    const bool cancel_notice =
        !id && !strcmp(method, "notifications/cancelled") && !cJSON_GetObjectItemCaseSensitive(obj, "id");
    if (!id && !cancel_notice) {
        return mcp_error(r, "null", -32600, "Invalid request");
    }
    if (cancel_notice) {
        id = "null"; // Only used for error responses. An accepted notification has no response body.
    }
    const char *key = !strcmp(method, "tools/call") ? "name" : !strcmp(method, "resources/read") ? "uri" : NULL;
    if (!matches(r, "MCP-Protocol-Version", version, HEADER_REQUIRED) ||
        !matches(r, "Mcp-Method", method, cancel_notice ? HEADER_OPTIONAL : HEADER_REQUIRED) ||
        (key && !matches(r, "Mcp-Name", string(params, key), HEADER_ENCODED))) {
        return mcp_error(r, id, -32020, "Missing or mismatched request header");
    }
    if (strcmp(version, MCP_VERSION)) {
        char *requested = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(meta, MCP_META "protocolVersion")),
             *error = NULL;
        if (requested) {
            asprintf(&error,
                     "{\"code\":-32022,\"message\":\"Unsupported protocol "
                     "version\",\"data\":{\"requested\":%s,\"supported\":[\"" MCP_VERSION "\"]}}",
                     requested);
        }
        cJSON_free(requested);
        httpd_resp_set_status(r, "400 Bad Request");
        const char *part = error;
        esp_err_t err = mcp_send_reply(r, build_reply(id, "error", &part, 1, NULL));
        free(error);
        return err;
    }
    const cJSON *client = cJSON_GetObjectItemCaseSensitive(meta, MCP_META "clientInfo");
    if (!string(client, "name") || !string(client, "version") ||
        !cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(meta, MCP_META "clientCapabilities"))) {
        return mcp_error(r, id, -32602, "Missing client metadata");
    }
    if (cancel_notice) {
        const cJSON *reason = cJSON_GetObjectItemCaseSensitive(params, "reason");
        if (!valid_id(cJSON_GetObjectItemCaseSensitive(params, "requestId")) || (reason && !cJSON_IsString(reason))) {
            return mcp_error(r, id, -32602, "Invalid cancellation parameters");
        }
        // SDK 2.4 also posts this after closing SSE. Request IDs are not shared stream handles.
        httpd_resp_set_status(r, "202 Accepted");
        return httpd_resp_send(r, NULL, 0);
    }
    bool web_ui = r->user_ctx != NULL;
    if (!strcmp(method, "subscriptions/listen")) {
        return mcp_subscriptions_listen(r, id, params, web_ui);
    }
    return mcp_catalog_request(r, id, method, params, web_ui);
}
// Bound recursion before cJSON enters its parser on the HTTP server stack.
static bool shallow_json(const char *s, size_t len)
{
    uint32_t depth = 0;
    bool quoted = false;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c == '\0') {
            return false;
        }
        if (quoted && c == '\\') {
            if (++i == len || !s[i]) {
                return false;
            }
            continue;
        }
        if (c == '"') {
            quoted = !quoted;
        } else if (!quoted) {
            if ((c == '{' || c == '[') && ++depth > 24) {
                return false;
            }
            if ((c == '}' || c == ']') && depth) {
                depth--;
            }
        }
    }
    return true;
}
static esp_err_t route(httpd_req_t *r)
{
    if (!fabric_http_origin_ok(r)) {
        httpd_resp_set_status(r, "403 Forbidden");
        return httpd_resp_sendstr(r, "invalid Origin");
    }
    if (!fabric_http_authorized(r)) {
        return ESP_OK;
    }
    if (r->method != HTTP_POST) {
        httpd_resp_set_hdr(r, "Allow", "POST");
        httpd_resp_set_status(r, "405 Method Not Allowed");
        return httpd_resp_sendstr(r, "POST required");
    }
    char ct[80];
    if (httpd_req_get_hdr_value_str(r, "Content-Type", ct, sizeof(ct)) != ESP_OK ||
        strncasecmp(ct, "application/json", 16) || (ct[16] && ct[16] != ';')) {
        httpd_resp_set_status(r, "415 Unsupported Media Type");
        return httpd_resp_sendstr(r, "application/json required");
    }
    size_t len = r->content_len;
    if (len > 6144) {
        httpd_resp_set_status(r, "413 Content Too Large");
        return httpd_resp_sendstr(r, "6144 byte limit");
    }
    char *body = malloc(len + 1);
    if (!body) {
        return mcp_unavailable(r);
    }
    for (size_t off = 0; off < len;) {
        int n = httpd_req_recv(r, body + off, len - off);
        if (n <= 0) {
            free(body);
            return ESP_FAIL;
        }
        off += n;
    }
    body[len] = 0;
    cJSON *obj = shallow_json(body, len) ? cJSON_ParseWithOpts(body, NULL, true) : NULL;
    free(body);
    if (!obj) {
        return mcp_error(r, "null", -32700, "Invalid JSON");
    }
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, "id");
    char short_id[64];
    char *owned_id = NULL;
    const char *id = NULL;
    bool valid = valid_id(item);
    if (valid) {
        if (cJSON_PrintPreallocated((cJSON *)item, short_id, sizeof(short_id), false)) {
            id = short_id;
        } else {
            id = owned_id = cJSON_PrintUnformatted(item);
        }
    }
    esp_err_t err = valid && !id ? mcp_unavailable(r) : dispatch(r, obj, id);
    cJSON_free(owned_id);
    cJSON_Delete(obj);
    return err;
}
esp_err_t fabric_http_mcp_start(httpd_handle_t server, fabric_handle_t fabric, fabric_automation_handle_t automation)
{
    mcp_catalog_init(fabric, automation);
    // The UI gets the full catalog. Both routes require the same bearer credential.
    static bool web_ui = true;
    const httpd_uri_t routes[] = {
        {.uri = "/mcp", .method = HTTP_ANY, .handler = route},
        {.uri = "/ui/mcp", .method = HTTP_ANY, .handler = route, .user_ctx = &web_ui},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &routes[i]), "mcp", "register endpoint");
    }
    return mcp_subscriptions_start(fabric, automation);
}
