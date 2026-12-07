#include "web_routes.h"
#include "esp_check.h"

extern const char index_start[] asm("_binary_index_html_start"), index_end[] asm("_binary_index_html_end");
extern const char shell_js_start[] asm("_binary_shell_js_gz_start"), shell_js_end[] asm("_binary_shell_js_gz_end");
extern const char shell_css_start[] asm("_binary_shell_css_gz_start"), shell_css_end[] asm("_binary_shell_css_gz_end");
#if CONFIG_FABRIC_AUTOMATION
extern const char automation_js_start[] asm("_binary_automation_js_gz_start"), automation_js_end[] asm("_binary_automation_js_gz_end");
extern const char automation_css_start[] asm("_binary_automation_css_gz_start"), automation_css_end[] asm("_binary_automation_css_gz_end");
#endif

static esp_err_t page(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Content-Security-Policy",
                       "default-src 'self'; connect-src 'self' https://geocoding-api.open-meteo.com https://get.geojs.io; style-src 'self'; frame-ancestors 'none'; base-uri 'none'");
    return httpd_resp_send(r, index_start, index_end - index_start);
}

static esp_err_t features(httpd_req_t *r)
{
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, r->user_ctx);
}

typedef struct {
    const char *uri, *type, *start, *end;
} asset_t;

static esp_err_t asset(httpd_req_t *r)
{
    const asset_t *file = r->user_ctx;
    httpd_resp_set_type(r, file->type);
    httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
    return httpd_resp_send(r, file->start, file->end - file->start);
}

esp_err_t fabric_http_web_start(httpd_handle_t server, bool automation)
{
    const char *enabled = "[]";
#if CONFIG_FABRIC_AUTOMATION
    if (automation) {
        enabled = "[\"automation\"]";
    }
#endif
    httpd_uri_t route = {.uri = "/", .method = HTTP_GET, .handler = page};
    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &route), "web", "register page");
    route = (httpd_uri_t){.uri = "/ui/features", .method = HTTP_GET, .handler = features, .user_ctx = (void *)enabled};
    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &route), "web", "register features");

    static const asset_t files[] = {
        {"/assets/shell.js", "application/javascript", shell_js_start, shell_js_end},
        {"/assets/shell.css", "text/css", shell_css_start, shell_css_end},
#if CONFIG_FABRIC_AUTOMATION
        {"/assets/automation.js", "application/javascript", automation_js_start, automation_js_end},
        {"/assets/automation.css", "text/css", automation_css_start, automation_css_end},
#endif
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        route = (httpd_uri_t){.uri = files[i].uri, .method = HTTP_GET, .handler = asset, .user_ctx = (void *)&files[i]};
        ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &route), "web", "register %s", files[i].uri);
    }
    return ESP_OK;
}
