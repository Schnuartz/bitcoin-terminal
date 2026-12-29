#include "bt_wifi.h"
#include "bt_settings.h"
#include "bt_state.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>

static atomic_bool s_connected = false;
static atomic_bool s_ap_mode = false;
#ifdef ESP_PLATFORM
static atomic_bool s_connecting = false;
static atomic_bool s_auth_failed = false;
static atomic_bool s_scanning = false;
#endif
static atomic_int s_ap_req = 0; /* 0=none, +1=start manual AP, -1=stop AP */
static atomic_bool s_scan_req = false;
static atomic_bool s_conn_req = false;
static atomic_uint_fast32_t s_conn_due_ms = 0;

static char s_pending_ssid[33];
static char s_pending_pass[65];

static uint32_t wifi_now_ms(void);

#ifdef ESP_PLATFORM
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_log.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "bt_wifi";
static int s_retry_count = 0;
static esp_netif_t *s_sta_netif = NULL;
static esp_netif_t *s_ap_netif = NULL;
static SemaphoreHandle_t s_wifi_mu = NULL;
static char s_softap_pass[16] = { 0 };
static atomic_bool s_gw_healed = false;
static atomic_bool s_net_verified = false;

static uint32_t wifi_now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void wifi_lock(void)   { if (s_wifi_mu) xSemaphoreTake(s_wifi_mu, portMAX_DELAY); }
static void wifi_unlock(void) { if (s_wifi_mu) xSemaphoreGive(s_wifi_mu); }

static void update_sys_wifi(bool conn, bool ap, const char *ip, int8_t rssi)
{
    bt_state_t *st = bt_state_lock();
    st->sys.wifi_connected = conn;
    st->sys.wifi_connecting = atomic_load(&s_connecting);
    st->sys.wifi_auth_failed = atomic_load(&s_auth_failed);
    st->sys.ap_mode = ap;
    if (ip) snprintf(st->sys.ip_addr, sizeof(st->sys.ip_addr), "%s", ip);
    if (ap && s_softap_pass[0]) {
        snprintf(st->sys.softap_pass, sizeof(st->sys.softap_pass), "%s", s_softap_pass);
    } else if (!ap) {
        st->sys.softap_pass[0] = '\0';
    }
    st->sys.wifi_rssi = rssi;
    bt_state_unlock(true);

    bt_event_t evt = { .type = BT_EVT_WIFI_CHANGED };
    bt_state_emit(&evt);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        bt_settings_t *cfg = calloc(1, sizeof(*cfg));
        if (cfg) {
            bt_state_get_settings(cfg);
            if (cfg->wifi_ssid[0] != '\0') {
                atomic_store(&s_connecting, true);
                atomic_store(&s_auth_failed, false);
                esp_wifi_connect();
            }
            free(cfg);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        atomic_store(&s_connected, false);
        atomic_store(&s_net_verified, false);
        if (atomic_exchange(&s_gw_healed, false) && s_sta_netif) {
            esp_netif_dhcpc_start(s_sta_netif);
        }
        bool ap = atomic_load(&s_ap_mode);

        /* Do not fight an active on-device Wi-Fi scan */
        if (atomic_load(&s_scanning)) {
            atomic_store(&s_connecting, false);
            update_sys_wifi(false, ap, ap ? "192.168.4.1" : "", 0);
            return;
        }

        /* Only auto-retry when a target SSID is actually configured */
        bt_settings_t *cfg = calloc(1, sizeof(*cfg));
        bool has_ssid = false;
        if (cfg) {
            bt_state_get_settings(cfg);
            has_ssid = (cfg->wifi_ssid[0] != '\0');
            free(cfg);
        }

        if (has_ssid && s_retry_count < 5) {
            s_retry_count++;
            atomic_store(&s_connecting, true);
            atomic_store(&s_auth_failed, false);
            ESP_LOGW(TAG, "Wi-Fi disconnected, retry %d/5", s_retry_count);
            update_sys_wifi(false, ap, ap ? "192.168.4.1" : "", 0);
            esp_wifi_connect();
        } else {
            atomic_store(&s_connecting, false);
            if (has_ssid) {
                atomic_store(&s_auth_failed, true);
                ESP_LOGW(TAG, "Wi-Fi connect failed after 5 retries (automatic SoftAP disabled)");
            }
            /* NEVER start SoftAP automatically — user configures Wi-Fi directly on the touchscreen! */
            update_sys_wifi(false, ap, ap ? "192.168.4.1" : "", 0);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        char ip[20];
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&e->ip_info.ip));
        wifi_ap_record_t ap_info;
        int8_t rssi = 0;
        if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) rssi = ap_info.rssi;
        bool was_ap = atomic_load(&s_ap_mode);
        atomic_store(&s_connected, true);
        atomic_store(&s_connecting, false);
        atomic_store(&s_auth_failed, false);
        if (!atomic_load(&s_gw_healed)) {
            atomic_store(&s_net_verified, false);
        }
        if (was_ap) {
            /* Cleanly disable any manually started SoftAP once STA has IP */
            atomic_store(&s_ap_req, -1);
        }
        if (s_sta_netif) {
            esp_netif_set_default_netif(s_sta_netif);
            esp_netif_dns_info_t dm = { 0 }, db = { 0 };
            esp_netif_get_dns_info(s_sta_netif, ESP_NETIF_DNS_MAIN, &dm);
            esp_netif_get_dns_info(s_sta_netif, ESP_NETIF_DNS_BACKUP, &db);
            ESP_LOGI(TAG, "Connected! IP=%s GW=" IPSTR " DNS1=" IPSTR " DNS2=" IPSTR " RSSI=%d",
                     ip, IP2STR(&e->ip_info.gw),
                     IP2STR(&dm.ip.u_addr.ip4), IP2STR(&db.ip.u_addr.ip4), rssi);

            /* Always ensure public DNS backup/fallback servers are populated */
            if (dm.ip.u_addr.ip4.addr == 0) {
                esp_netif_dns_info_t d1 = { .ip.type = ESP_IPADDR_TYPE_V4 };
                d1.ip.u_addr.ip4.addr = ipaddr_addr("1.1.1.1");
                esp_netif_set_dns_info(s_sta_netif, ESP_NETIF_DNS_MAIN, &d1);
            }
            if (db.ip.u_addr.ip4.addr == 0) {
                esp_netif_dns_info_t d2 = { .ip.type = ESP_IPADDR_TYPE_V4 };
                d2.ip.u_addr.ip4.addr = ipaddr_addr("1.1.1.1");
                esp_netif_set_dns_info(s_sta_netif, ESP_NETIF_DNS_BACKUP, &d2);
            }
            esp_netif_dns_info_t df = { .ip.type = ESP_IPADDR_TYPE_V4 };
            df.ip.u_addr.ip4.addr = ipaddr_addr("8.8.8.8");
            esp_netif_set_dns_info(s_sta_netif, ESP_NETIF_DNS_FALLBACK, &df);
        } else {
            ESP_LOGI(TAG, "Connected! IP=%s RSSI=%d", ip, rssi);
        }
        s_retry_count = 0;
        update_sys_wifi(true, false, ip, rssi);
    }
}

bool bt_wifi_init(void)
{
    if (!s_wifi_mu) s_wifi_mu = xSemaphoreCreateMutex();

    uint8_t mac[6] = { 0 };
    esp_efuse_mac_get_default(mac);
    bt_softap_derive_pass(mac, s_softap_pass, sizeof(s_softap_pass));

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event loop failed: %s", esp_err_to_name(err));
        return false;
    }
    if (!s_sta_netif) s_sta_netif = esp_netif_create_default_wifi_sta();
    if (s_sta_netif) esp_netif_set_default_netif(s_sta_netif);

    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&wcfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_init failed (%s) — C6 coprocessor not ready?", esp_err_to_name(err));
        return false;
    }

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL);

    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    bool has_ssid = false;
    if (cfg) {
        bt_state_get_settings(cfg);
        has_ssid = (cfg->wifi_ssid[0] != '\0');
        if (has_ssid) bt_wifi_connect(cfg->wifi_ssid, cfg->wifi_pass);
        free(cfg);
    }
    if (!has_ssid) {
        /* Start Wi-Fi in STA-only mode so touchscreen Scan works immediately — NO automatic SoftAP! */
        wifi_lock();
        esp_wifi_set_mode(WIFI_MODE_STA);
        esp_wifi_start();
        atomic_store(&s_ap_mode, false);
        atomic_store(&s_connected, false);
        atomic_store(&s_connecting, false);
        atomic_store(&s_auth_failed, false);
        wifi_unlock();
        update_sys_wifi(false, false, "", 0);
        ESP_LOGI(TAG, "Wi-Fi STA ready (no saved SSID; automatic SoftAP disabled)");
    }
    return true;
}

bool bt_wifi_connect(const char *ssid, const char *password)
{
    if (!ssid || ssid[0] == '\0') return false;
    wifi_lock();
    wifi_config_t w = { 0 };
    snprintf((char *)w.sta.ssid, sizeof(w.sta.ssid), "%s", ssid);
    if (password) snprintf((char *)w.sta.password, sizeof(w.sta.password), "%s", password);
    w.sta.threshold.authmode = (password && password[0]) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    s_retry_count = 0;
    atomic_store(&s_connected, false);
    atomic_store(&s_connecting, true);
    atomic_store(&s_auth_failed, false);

    /* Keep APSTA mode only if user manually enabled AP */
    wifi_mode_t mode = atomic_load(&s_ap_mode) ? WIFI_MODE_APSTA : WIFI_MODE_STA;
    esp_wifi_set_mode(mode);
    esp_wifi_set_config(WIFI_IF_STA, &w);
    esp_err_t err = esp_wifi_start();
    if (err == ESP_OK) {
        esp_wifi_disconnect();
        err = esp_wifi_connect();
    }
    wifi_unlock();
    bool ap = atomic_load(&s_ap_mode);
    update_sys_wifi(false, ap, ap ? "192.168.4.1" : "", 0);
    return err == ESP_OK;
}

bool bt_wifi_start_ap(void)
{
    wifi_lock();
    if (!s_ap_netif) s_ap_netif = esp_netif_create_default_wifi_ap();
    if (s_softap_pass[0] == '\0') {
        uint8_t mac[6] = { 0 };
        esp_efuse_mac_get_default(mac);
        bt_softap_derive_pass(mac, s_softap_pass, sizeof(s_softap_pass));
    }
    wifi_config_t ap = { 0 };
    snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "%s", BT_SOFTAP_SSID);
    ap.ap.ssid_len = (uint8_t)strlen(BT_SOFTAP_SSID);
    snprintf((char *)ap.ap.password, sizeof(ap.ap.password), "%s", s_softap_pass);
    ap.ap.channel = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;

    esp_wifi_stop();
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    esp_err_t err = esp_wifi_start();
    if (err == ESP_OK) {
        atomic_store(&s_ap_mode, true);
        atomic_store(&s_connected, false);
        atomic_store(&s_connecting, false);
        update_sys_wifi(false, true, "192.168.4.1", 0);
        ESP_LOGI(TAG, "Manual SoftAP WPA2 ready: SSID=%s PASS=%s @ http://192.168.4.1",
                 BT_SOFTAP_SSID, s_softap_pass);
    }
    wifi_unlock();
    return err == ESP_OK;
}

bool bt_wifi_stop_ap(void)
{
    wifi_lock();
    bool was_ap = atomic_exchange(&s_ap_mode, false);
    if (!was_ap) {
        wifi_unlock();
        return true;
    }
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Manual SoftAP stopped (STA-only mode)");
    }
    wifi_unlock();
    bool conn = atomic_load(&s_connected);
    if (!conn) {
        update_sys_wifi(false, false, "", 0);
    }
    return err == ESP_OK;
}

static int cmp_ap_rssi_desc(const void *a, const void *b)
{
    const bt_wifi_ap_t *pa = (const bt_wifi_ap_t *)a;
    const bt_wifi_ap_t *pb = (const bt_wifi_ap_t *)b;
    return (int)pb->rssi - (int)pa->rssi;
}

int bt_wifi_scan(bt_wifi_ap_t *out_aps, int max_aps)
{
    if (!out_aps || max_aps <= 0) return 0;
    wifi_lock();
    atomic_store(&s_scanning, true);

    /* Ensure STA interface is started and idle before scanning */
    wifi_mode_t mode = WIFI_MODE_NULL;
    if (esp_wifi_get_mode(&mode) != ESP_OK || mode == WIFI_MODE_NULL) {
        esp_wifi_set_mode(WIFI_MODE_STA);
        esp_wifi_start();
    } else if (mode == WIFI_MODE_AP) {
        esp_wifi_set_mode(WIFI_MODE_APSTA);
    }
    if (!atomic_load(&s_connected)) {
        /* Stop any ongoing connect attempt so esp_wifi_scan_start() never returns ESP_ERR_WIFI_STATE */
        esp_wifi_disconnect();
    }

    wifi_scan_config_t sc = { .show_hidden = false };
    esp_err_t err = esp_wifi_scan_start(&sc, true);
    int out_n = 0;
    if (err == ESP_OK) {
        uint16_t raw_cnt = 24;
        wifi_ap_record_t *recs = calloc(raw_cnt, sizeof(*recs));
        if (recs && esp_wifi_scan_get_ap_records(&raw_cnt, recs) == ESP_OK) {
            for (uint16_t i = 0; i < raw_cnt; i++) {
                const char *ssid = (const char *)recs[i].ssid;
                if (!ssid[0]) continue;
                /* Deduplicate SSID keeping strongest RSSI */
                int dup = -1;
                for (int j = 0; j < out_n; j++) {
                    if (strcmp(out_aps[j].ssid, ssid) == 0) { dup = j; break; }
                }
                if (dup >= 0) {
                    if (recs[i].rssi > out_aps[dup].rssi) out_aps[dup].rssi = recs[i].rssi;
                    continue;
                }
                if (out_n >= max_aps) continue;
                snprintf(out_aps[out_n].ssid, sizeof(out_aps[out_n].ssid), "%s", ssid);
                out_aps[out_n].rssi = recs[i].rssi;
                out_aps[out_n].secure = (recs[i].authmode != WIFI_AUTH_OPEN);
                out_n++;
            }
            if (out_n > 1) qsort(out_aps, (size_t)out_n, sizeof(bt_wifi_ap_t), cmp_ap_rssi_desc);
        }
        free(recs);
    } else {
        ESP_LOGW(TAG, "esp_wifi_scan_start failed: %s", esp_err_to_name(err));
    }

    atomic_store(&s_scanning, false);
    wifi_unlock();
    return out_n;
}

void bt_wifi_watchdog_tick(void)
{
    if (atomic_load(&s_scanning) || atomic_load(&s_ap_mode)) return;
    if (atomic_load(&s_connected)) {
        wifi_ap_record_t info;
        if (esp_wifi_sta_get_ap_info(&info) == ESP_OK) {
            bt_state_t *st = bt_state_lock();
            st->sys.wifi_rssi = info.rssi;
            bt_state_unlock(false);
        }
        return;
    }
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) {
        bt_state_get_settings(cfg);
        if (cfg->wifi_ssid[0] != '\0') {
            s_retry_count = 0;
            atomic_store(&s_connecting, true);
            esp_wifi_connect();
        }
        free(cfg);
    }
}

static bool probe_dns_resolve(const char *host)
{
    struct addrinfo hints = { 0 };
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = NULL;
    int rc = getaddrinfo(host, NULL, &hints, &res);
    if (res) freeaddrinfo(res);
    return (rc == 0);
}

static void set_sta_dns(uint32_t d1_addr, uint32_t d2_addr, uint32_t d3_addr)
{
    if (!s_sta_netif) return;
    esp_netif_dns_info_t d = { .ip.type = ESP_IPADDR_TYPE_V4 };
    if (d1_addr) {
        d.ip.u_addr.ip4.addr = d1_addr;
        esp_netif_set_dns_info(s_sta_netif, ESP_NETIF_DNS_MAIN, &d);
    }
    if (d2_addr) {
        d.ip.u_addr.ip4.addr = d2_addr;
        esp_netif_set_dns_info(s_sta_netif, ESP_NETIF_DNS_BACKUP, &d);
    }
    if (d3_addr) {
        d.ip.u_addr.ip4.addr = d3_addr;
        esp_netif_set_dns_info(s_sta_netif, ESP_NETIF_DNS_FALLBACK, &d);
    }
}

bool bt_wifi_ensure_internet(void)
{
    if (!atomic_load(&s_connected) || !s_sta_netif) return false;
    if (atomic_load(&s_net_verified)) return true;

    /* 1. Fast path: test DHCP-assigned DNS & gateway */
    if (probe_dns_resolve("mempool.space")) {
        atomic_store(&s_net_verified, true);
        ESP_LOGI(TAG, "DNS/Internet check OK (DHCP route)");
        return true;
    }

    /* 2. DHCP DNS timed out -> try direct public DNS 1.1.1.1 / 8.8.8.8 over current gateway */
    ESP_LOGW(TAG, "DHCP DNS failed; probing public DNS 1.1.1.1 / 8.8.8.8...");
    uint32_t cf = ipaddr_addr("1.1.1.1");
    uint32_t gg = ipaddr_addr("8.8.8.8");
    set_sta_dns(cf, gg, cf);
    if (probe_dns_resolve("mempool.space")) {
        atomic_store(&s_net_verified, true);
        esp_sntp_restart();
        ESP_LOGI(TAG, "DNS auto-healed -> 1.1.1.1 / 8.8.8.8 (OK!)");
        return true;
    }

    /* 3. Gateway itself may be a secondary/broken DHCP responder (e.g. .167 while real router is .1) */
    esp_netif_ip_info_t orig = { 0 };
    if (esp_netif_get_ip_info(s_sta_netif, &orig) == ESP_OK && orig.ip.addr != 0 && orig.netmask.addr != 0) {
        uint32_t dot1 = (orig.ip.addr & orig.netmask.addr) | htonl(1U);
        if (dot1 != orig.gw.addr && dot1 != orig.ip.addr) {
            esp_netif_ip_info_t healed = orig;
            healed.gw.addr = dot1;
            ESP_LOGW(TAG, "Gateway " IPSTR " cannot reach Internet; trying LAN router " IPSTR "...",
                     IP2STR(&orig.gw), IP2STR(&healed.gw));

            atomic_store(&s_gw_healed, true);
            esp_netif_dhcpc_stop(s_sta_netif);
            esp_netif_set_ip_info(s_sta_netif, &healed);
            esp_netif_set_default_netif(s_sta_netif);
            set_sta_dns(dot1, cf, gg);
            vTaskDelay(pdMS_TO_TICKS(150));

            if (probe_dns_resolve("mempool.space")) {
                atomic_store(&s_net_verified, true);
                esp_sntp_restart();
                ESP_LOGI(TAG, "Auto-healed LAN gateway -> " IPSTR " (DNS & Internet OK!)", IP2STR(&healed.gw));
                return true;
            }
            /* Also try 1.1.1.1 through .1 gateway */
            set_sta_dns(cf, gg, dot1);
            if (probe_dns_resolve("mempool.space")) {
                atomic_store(&s_net_verified, true);
                esp_sntp_restart();
                ESP_LOGI(TAG, "Auto-healed LAN gateway -> " IPSTR " + DNS 1.1.1.1 (OK!)", IP2STR(&healed.gw));
                return true;
            }

            /* Neither worked — restore original DHCP cleanly */
            ESP_LOGW(TAG, "LAN router " IPSTR " also unreachable; restoring DHCP", IP2STR(&healed.gw));
            atomic_store(&s_gw_healed, false);
            esp_netif_set_ip_info(s_sta_netif, &orig);
            esp_netif_dhcpc_start(s_sta_netif);
        }
    }
    return false;
}

#else /* Host stubs */

static uint32_t wifi_now_ms(void) { return 0; }
bool bt_wifi_init(void) { atomic_store(&s_ap_mode, false); return true; }
bool bt_wifi_connect(const char *s, const char *p) { (void)s; (void)p; return true; }
bool bt_wifi_start_ap(void) { atomic_store(&s_ap_mode, true); return true; }
bool bt_wifi_stop_ap(void) { atomic_store(&s_ap_mode, false); return true; }
int bt_wifi_scan(bt_wifi_ap_t *out, int max_aps) { (void)out; (void)max_aps; return 0; }
void bt_wifi_watchdog_tick(void) {}
bool bt_wifi_ensure_internet(void) { return true; }

#endif

bool bt_wifi_is_connected(void) { return atomic_load(&s_connected); }
bool bt_wifi_is_ap_mode(void) { return atomic_load(&s_ap_mode); }

void bt_wifi_request_ap(bool enable)
{
    atomic_store(&s_ap_req, enable ? 1 : -1);
}

void bt_wifi_request_scan(void)
{
    bt_state_t *st = bt_state_lock();
    st->sys.scan_state = BT_WIFI_SCAN_RUNNING;
    bt_state_unlock(true);
    atomic_store(&s_scan_req, true);
}

void bt_wifi_request_connect(const char *ssid, const char *password, uint32_t delay_ms)
{
    if (!ssid || !ssid[0]) return;
    snprintf(s_pending_ssid, sizeof(s_pending_ssid), "%s", ssid);
    snprintf(s_pending_pass, sizeof(s_pending_pass), "%s", password ? password : "");
    atomic_store(&s_conn_due_ms, wifi_now_ms() + delay_ms);
    atomic_store(&s_conn_req, true);
}

void bt_wifi_service_pending(void)
{
    int ap_cmd = atomic_exchange(&s_ap_req, 0);
    if (ap_cmd > 0) {
        bt_wifi_start_ap();
    } else if (ap_cmd < 0) {
        bt_wifi_stop_ap();
    }
    if (atomic_exchange(&s_scan_req, false)) {
        bt_wifi_ap_t *aps = calloc(BT_WIFI_SCAN_MAX, sizeof(*aps));
        if (aps) {
            int n = bt_wifi_scan(aps, BT_WIFI_SCAN_MAX);
            bt_state_t *st = bt_state_lock();
            st->sys.scan_count = (uint8_t)(n > 0 ? n : 0);
            if (n > 0) memcpy(st->sys.scan_aps, aps, (size_t)n * sizeof(*aps));
            st->sys.scan_state = BT_WIFI_SCAN_DONE;
            bt_state_unlock(true);
            free(aps);
        } else {
            bt_state_t *st = bt_state_lock();
            st->sys.scan_state = BT_WIFI_SCAN_ERROR;
            bt_state_unlock(true);
        }
    }
    if (atomic_load(&s_conn_req)) {
        uint32_t now = wifi_now_ms();
        uint32_t due = (uint32_t)atomic_load(&s_conn_due_ms);
        if ((int32_t)(now - due) >= 0) {
            atomic_store(&s_conn_req, false);
            bt_wifi_connect(s_pending_ssid, s_pending_pass);
        }
    }
}
