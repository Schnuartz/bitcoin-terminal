#include "bt_webui.h"
#include "bt_webui_api.h"
#include "bt_webui_html.h"
#include "bt_state.h"
#include "bt_audio.h"
#include "bt_wifi.h"
#include "bt_api.h"
#include "bt_net_service.h"

#ifdef ESP_PLATFORM
#include "esp_http_server.h"
#include "esp_log.h"
#include "mdns.h"
#include "cJSON.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *TAG = "bt_webui";
static httpd_handle_t s_srv = NULL;

static void set_security_headers(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
}

static esp_err_t send_json(httpd_req_t *req, const char *json)
{
    set_security_headers(req);
    httpd_resp_set_type(req, "application/json");
    /* Same-origin only: NO Access-Control-Allow-Origin wildcard */
    return httpd_resp_send(req, json ? json : "{}", HTTPD_RESP_USE_STRLEN);
}

static bool check_csrf_post(httpd_req_t *req, bool require_json_ct)
{
    /* Verify Origin matches Host if Origin header is present */
    char origin[128] = { 0 };
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) == ESP_OK && origin[0]) {
        char host[96] = { 0 };
        if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK || !host[0]) {
            return false;
        }
        const char *ohost = strstr(origin, "://");
        ohost = ohost ? (ohost + 3) : origin;
        if (strncasecmp(ohost, host, strlen(host)) != 0) {
            ESP_LOGW(TAG, "Blocked cross-origin POST: Origin=%s Host=%s", origin, host);
            return false;
        }
    }

    char action[16] = { 0 };
    bool has_action = (httpd_req_get_hdr_value_str(req, "X-BT-Action", action, sizeof(action)) == ESP_OK &&
                       action[0] == '1');

    if (require_json_ct) {
        char ct[64] = { 0 };
        bool has_json = (httpd_req_get_hdr_value_str(req, "Content-Type", ct, sizeof(ct)) == ESP_OK &&
                         strncasecmp(ct, "application/json", 16) == 0);
        return has_json && has_action;
    }
    return has_action;
}

static char *read_body(httpd_req_t *req)
{
    int len = req->content_len;
    if (len <= 0 || len > 8192) return NULL;
    char *buf = malloc((size_t)len + 1);
    if (!buf) return NULL;
    int got = 0;
    while (got < len) {
        int r = httpd_req_recv(req, buf + got, (size_t)(len - got));
        if (r <= 0) { free(buf); return NULL; }
        got += r;
    }
    buf[len] = '\0';
    return buf;
}

static esp_err_t h_index(httpd_req_t *req)
{
    set_security_headers(req);
    httpd_resp_set_hdr(req, "Content-Security-Policy", "default-src 'self' 'unsafe-inline'");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, BT_WEBUI_INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_get_config(httpd_req_t *req)
{
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (!cfg) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
    bt_state_get_settings(cfg);
    char *json = bt_webui_config_to_json(cfg);
    free(cfg);
    esp_err_t err = send_json(req, json);
    free(json);
    return err;
}

static esp_err_t h_post_config(httpd_req_t *req)
{
    if (!check_csrf_post(req, true)) {
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Forbidden");
    }
    char *body = read_body(req);
    if (!body) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad body");
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (!cfg) { free(body); return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM"); }
    bt_state_get_settings(cfg);
    bool prev_rot = cfg->rotate_180;
    char prev_tz[48];
    snprintf(prev_tz, sizeof(prev_tz), "%s", cfg->tz_posix);

    bool ok = bt_webui_config_apply_json(cfg, body);
    free(body);
    if (!ok) { free(cfg); return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON"); }

    bt_state_set_settings(cfg, true);
    if (strcmp(prev_tz, cfg->tz_posix) != 0) bt_sntp_set_tz(cfg->tz_posix);
    bt_net_service_request_chart(cfg->chart_timeframe);
    bt_net_service_request_refresh();
    bool rot_changed = (prev_rot != cfg->rotate_180);
    free(cfg);

    esp_err_t res = send_json(req, rot_changed ? "{\"ok\":true,\"rebooting\":true}" : "{\"ok\":true}");
    if (rot_changed) {
        bt_event_t ev = { .type = BT_EVT_REBOOT_REQUESTED };
        bt_state_emit(&ev);
    }
    return res;
}

static esp_err_t h_get_status(httpd_req_t *req)
{
    bt_state_t *st = calloc(1, sizeof(*st));
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (!st || !cfg) {
        free(st); free(cfg);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
    }
    bt_state_get(st);
    bt_state_get_settings(cfg);
    char *json = bt_webui_status_to_json(st, cfg);
    free(st);
    free(cfg);
    esp_err_t err = send_json(req, json);
    free(json);
    return err;
}

static esp_err_t h_sound_test(httpd_req_t *req)
{
    if (!check_csrf_post(req, false)) {
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Forbidden");
    }
    bt_audio_test(BT_SOUND_NEW_BLOCK);
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_wifi_scan(httpd_req_t *req)
{
    bt_wifi_ap_t *aps = calloc(BT_WIFI_SCAN_MAX, sizeof(*aps));
    if (!aps) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
    int n = bt_wifi_scan(aps, BT_WIFI_SCAN_MAX);
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ssid", aps[i].ssid);
        cJSON_AddNumberToObject(o, "rssi", aps[i].rssi);
        cJSON_AddBoolToObject(o, "secure", aps[i].secure);
        cJSON_AddItemToArray(arr, o);
    }
    free(aps);
    char *json = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    esp_err_t err = send_json(req, json);
    free(json);
    return err;
}

static esp_err_t h_wifi_connect(httpd_req_t *req)
{
    if (!check_csrf_post(req, true)) {
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Forbidden");
    }
    char *body = read_body(req);
    if (!body) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad body");
    cJSON *r = cJSON_Parse(body);
    free(body);
    if (!r) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");

    const cJSON *ssid = cJSON_GetObjectItemCaseSensitive(r, "ssid");
    const cJSON *pass = cJSON_GetObjectItemCaseSensitive(r, "password");
    if (!cJSON_IsString(ssid) || !ssid->valuestring) {
        cJSON_Delete(r);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing SSID");
    }
    size_t slen = strlen(ssid->valuestring);
    if (slen < 1 || slen > 32) {
        cJSON_Delete(r);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid SSID length");
    }

    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (!cfg) { cJSON_Delete(r); return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM"); }
    bt_state_get_settings(cfg);

    /* Preserve existing password if "password" key is omitted */
    if (pass != NULL) {
        if (!cJSON_IsString(pass) || !pass->valuestring) {
            free(cfg); cJSON_Delete(r);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid password");
        }
        size_t plen = strlen(pass->valuestring);
        if (plen != 0 && (plen < 8 || plen > 63)) {
            free(cfg); cJSON_Delete(r);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Password must be 0 or 8..63 chars");
        }
        snprintf(cfg->wifi_pass, sizeof(cfg->wifi_pass), "%s", pass->valuestring);
    }
    snprintf(cfg->wifi_ssid, sizeof(cfg->wifi_ssid), "%s", ssid->valuestring);
    bt_state_set_settings(cfg, true);

    /* Respond HTTP 200 FIRST, then trigger delayed async connect (600 ms) so response completes cleanly */
    esp_err_t res = send_json(req, "{\"ok\":true,\"connecting\":true}");
    bt_wifi_request_connect(cfg->wifi_ssid, cfg->wifi_pass, 600);
    free(cfg);
    cJSON_Delete(r);
    return res;
}

static esp_err_t h_reboot(httpd_req_t *req)
{
    if (!check_csrf_post(req, false)) {
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Forbidden");
    }
    esp_err_t res = send_json(req, "{\"ok\":true}");
    bt_event_t ev = { .type = BT_EVT_REBOOT_REQUESTED };
    bt_state_emit(&ev);
    return res;
}

bool bt_webui_start(void)
{
    if (s_srv) return true;

    if (mdns_init() == ESP_OK) {
        mdns_hostname_set(BT_HOSTNAME);
        mdns_instance_name_set(BT_PRODUCT_NAME);
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
        ESP_LOGI(TAG, "mDNS ready: http://%s.local", BT_HOSTNAME);
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 12;
    cfg.stack_size = 10240;
    if (httpd_start(&s_srv, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return false;
    }

    static const httpd_uri_t uris[] = {
        { "/",                HTTP_GET,  h_index,        NULL },
        { "/api/config",      HTTP_GET,  h_get_config,   NULL },
        { "/api/config",      HTTP_POST, h_post_config,  NULL },
        { "/api/status",      HTTP_GET,  h_get_status,   NULL },
        { "/api/sound/test",  HTTP_POST, h_sound_test,   NULL },
        { "/api/wifi/scan",   HTTP_GET,  h_wifi_scan,    NULL },
        { "/api/wifi/connect",HTTP_POST, h_wifi_connect, NULL },
        { "/api/reboot",      HTTP_POST, h_reboot,       NULL },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(s_srv, &uris[i]);
    }
    ESP_LOGI(TAG, "WebUI started on port 80 (hardened, same-origin)");
    return true;
}

void bt_webui_stop(void)
{
    if (s_srv) {
        httpd_stop(s_srv);
        s_srv = NULL;
    }
    mdns_free();
}

#else

bool bt_webui_start(void) { return true; }
void bt_webui_stop(void) {}

#endif
