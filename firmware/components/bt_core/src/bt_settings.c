#include "bt_settings.h"
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <math.h>

#ifdef ESP_PLATFORM
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
static const char *TAG = "bt_settings";
#define BT_NVS_NAMESPACE "bt_cfg"
#define BT_NVS_KEY       "settings_v4"
#define BT_NVS_KEY_V3    "settings_v3"
#else
static bool s_host_nvs_valid = false;
#endif

#define BT_SETTINGS_MAGIC      0x42544331u /* "BTC1" */
#define BT_SETTINGS_VERSION_V3 3u
#define BT_SETTINGS_VERSION    4u
#define BT_PAGE_COUNT_V3       9

/* Frozen exact v3 layout for lossless NVS v3 -> v4 migration (preserves Wi-Fi credentials!). */
typedef struct {
    bt_currency_t currency;
    bool split_screen;
    bt_currency_t secondary_currency;
    uint16_t page_visible_mask;
    uint8_t page_order[BT_PAGE_COUNT_V3];
    bt_timeframe_t chart_timeframe;
    uint16_t auto_rotate_sec;
    uint8_t brightness;
    bool rotate_180;
    bool block_classic_mode;
    bool clock_world_mode;
    char language[4];

    bool nightmode_enabled;
    uint8_t night_start_hour;
    uint8_t night_start_min;
    uint8_t night_end_hour;
    uint8_t night_end_min;
    uint8_t night_dim_percent;

    bool alert_enabled;
    double alert_high;
    double alert_low;
    uint16_t alert_cooldown_sec;

    uint8_t node_mode;
    char mempool_url[128];
    char node_rpc_url[128];
    char node_rpc_user[48];
    char node_rpc_pass[64];
    bool node_fallback_public;
    char tz_posix[48];
    char wifi_ssid[33];
    char wifi_pass[65];

    bt_miner_cfg_t miners[BT_MAX_MINERS];
    bt_city_cfg_t cities[BT_MAX_WORLD_CITIES];

    bool sound_master;
    uint8_t sound_volume;
    bool sound_new_block;
    bool sound_price_alert;
    bool sound_bitaxe_warn;
    bool sound_touch_click;
    bool sound_mute_night;

    bool battery_mode;
    uint16_t auto_dim_sec;
    uint16_t auto_sleep_sec;
    uint8_t polling_multiplier;

    int64_t saved_sats;
} bt_settings_v3_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t crc;
    bt_settings_v3_t cfg;
} bt_settings_blob_v3_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t crc;
    bt_settings_t cfg;
} bt_settings_blob_t;

#ifndef ESP_PLATFORM
static bt_settings_blob_t s_host_nvs_blob;
#endif

uint32_t bt_crc32(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
        }
    }
    return ~crc;
}

static bool is_valid_host_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '-' || c == ':';
}

bool bt_validate_url(const char *url)
{
    if (!url || url[0] == '\0') return false;
    const char *host = NULL;
    if (strncmp(url, "https://", 8) == 0) host = url + 8;
    else if (strncmp(url, "http://", 7) == 0) host = url + 7;
    else return false;
    if (host[0] == '\0' || host[0] == '/' || host[0] == ':') return false;

    bool in_path = false;
    size_t host_len = 0;
    for (const char *p = url; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= 0x20 || c >= 0x7F || c == '"' || c == '\'' || c == '\\' || c == '<' || c == '>') {
            return false;
        }
    }
    for (const char *p = host; *p; p++) {
        if (*p == '/') { in_path = true; continue; }
        if (!in_path) {
            if (!is_valid_host_char(*p)) return false;
            host_len++;
        }
    }
    return host_len > 0;
}

bool bt_validate_host(const char *host)
{
    if (!host || host[0] == '\0') return true; /* empty = miner slot disabled */
    if (strstr(host, "://") != NULL) return false;
    if (strchr(host, '/') != NULL) return false;
    size_t len = 0;
    for (const char *p = host; *p; p++) {
        if (!is_valid_host_char(*p)) return false;
        len++;
    }
    return (len > 0 && len < 64 && host[0] != '.' && host[0] != ':');
}

void bt_softap_derive_pass(const uint8_t mac[6], char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    static const uint8_t fallback[6] = { 0x21, 0x00, 0x00, 0xAB, 0xCD, 0xEF };
    const uint8_t *m = mac ? mac : fallback;
    /* Deterministic 8-char WPA2 passphrase derived from unique chip MAC */
    uint32_t h = bt_crc32(m, 6);
    snprintf(out, out_len, "bt%06lx", (unsigned long)(h & 0xFFFFFFu));
}

static void set_default_city(bt_city_cfg_t *c, const char *name, const char *tz, float lat, float lon, int16_t off_min)
{
    snprintf(c->name, sizeof(c->name), "%s", name);
    snprintf(c->tz_posix, sizeof(c->tz_posix), "%s", tz);
    c->lat = lat;
    c->lon = lon;
    c->utc_offset_min = off_min;
}

void bt_settings_defaults(bt_settings_t *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));

    cfg->currency = BT_CUR_EUR;
    cfg->split_screen = false;
    cfg->secondary_currency = BT_CUR_USD;
    cfg->page_visible_mask = (uint16_t)((1u << BT_PAGE_COUNT) - 1u);
    for (int i = 0; i < BT_PAGE_COUNT; i++) {
        cfg->page_order[i] = (uint8_t)i;
    }
    cfg->chart_timeframe = BT_TF_24H;
    cfg->auto_rotate_sec = 0;
    cfg->brightness = 85;
    cfg->rotate_180 = false;
    cfg->block_classic_mode = false;
    cfg->clock_world_mode = false;
    snprintf(cfg->language, sizeof(cfg->language), "de");

    cfg->nightmode_enabled = true;
    cfg->night_start_hour = 22;
    cfg->night_start_min = 30;
    cfg->night_end_hour = 7;
    cfg->night_end_min = 0;
    cfg->night_dim_percent = 12;

    cfg->alert_enabled = false;
    cfg->alert_high = 100000.0;
    cfg->alert_low = 70000.0;
    cfg->alert_cooldown_sec = 300;

    cfg->node_mode = BT_NODE_PUBLIC;
    snprintf(cfg->mempool_url, sizeof(cfg->mempool_url), "%s", BT_DEFAULT_MEMPOOL);
    cfg->node_rpc_url[0] = '\0';
    cfg->node_rpc_user[0] = '\0';
    cfg->node_rpc_pass[0] = '\0';
    cfg->node_fallback_public = true;
    snprintf(cfg->tz_posix, sizeof(cfg->tz_posix), "CET-1CEST,M3.5.0,M10.5.0/3");

    set_default_city(&cfg->cities[0], "Berlin",   "CET-1CEST,M3.5.0,M10.5.0/3",  52.52f,  13.40f,  60);
    set_default_city(&cfg->cities[1], "New York", "EST5EDT,M3.2.0,M11.1.0",      40.71f, -74.01f, -300);
    set_default_city(&cfg->cities[2], "Tokyo",    "JST-9",                        35.68f, 139.69f, 540);
    set_default_city(&cfg->cities[3], "Lugano",   "CET-1CEST,M3.5.0,M10.5.0/3",  46.00f,   8.95f,  60);

    cfg->sound_master = true;
    cfg->sound_volume = 70;
    cfg->sound_new_block = true;
    cfg->sound_price_alert = true;
    cfg->sound_bitaxe_warn = true;
    cfg->sound_touch_click = true;
    cfg->sound_mute_night = true;

    cfg->battery_mode = false;
    cfg->auto_dim_sec = 60;
    cfg->auto_sleep_sec = 300;
    cfg->polling_multiplier = 3;

    cfg->saved_sats = 2100000; /* 0.021 BTC */
    cfg->slideshow_interval_sec = 10;
    cfg->slideshow_shuffle = false;
}

void bt_settings_validate(bt_settings_t *cfg)
{
    if (!cfg) return;
    if (cfg->currency >= BT_CUR_COUNT) cfg->currency = BT_CUR_EUR;
    if (cfg->secondary_currency >= BT_CUR_COUNT) cfg->secondary_currency = BT_CUR_USD;
    if (cfg->chart_timeframe >= BT_TF_COUNT) cfg->chart_timeframe = BT_TF_24H;
    if (cfg->brightness < 5) cfg->brightness = 5;
    if (cfg->brightness > 100) cfg->brightness = 100;
    if (cfg->night_start_hour > 23) cfg->night_start_hour = 22;
    if (cfg->night_start_min > 59) cfg->night_start_min = 0;
    if (cfg->night_end_hour > 23) cfg->night_end_hour = 7;
    if (cfg->night_end_min > 59) cfg->night_end_min = 0;
    if (cfg->night_dim_percent > 50) cfg->night_dim_percent = 50;
    if (cfg->sound_volume > 100) cfg->sound_volume = 100;
    if (cfg->polling_multiplier < 1) cfg->polling_multiplier = 1;
    if (cfg->polling_multiplier > 10) cfg->polling_multiplier = 10;
    if (cfg->auto_dim_sec < 10) cfg->auto_dim_sec = 10;
    uint32_t min_sleep = (uint32_t)cfg->auto_dim_sec + 30u;
    if (min_sleep > 65500u) min_sleep = 65500u;
    if ((uint32_t)cfg->auto_sleep_sec < (uint32_t)cfg->auto_dim_sec) {
        cfg->auto_sleep_sec = (uint16_t)min_sleep;
    }
    if (cfg->alert_cooldown_sec < 10) cfg->alert_cooldown_sec = 10;
    if (cfg->alert_high < 0 || !isfinite(cfg->alert_high)) cfg->alert_high = 0;
    if (cfg->alert_low < 0 || !isfinite(cfg->alert_low)) cfg->alert_low = 0;
    if (cfg->saved_sats < 0) cfg->saved_sats = 0;
    if (cfg->saved_sats > 2100000000000000LL) cfg->saved_sats = 2100000000000000LL;
    if (cfg->slideshow_interval_sec < 3) cfg->slideshow_interval_sec = 3;
    if (cfg->slideshow_interval_sec > 3600) cfg->slideshow_interval_sec = 3600;

    /* Null-terminate all string buffers defensively before inspection */
    cfg->language[sizeof(cfg->language) - 1] = '\0';
    cfg->mempool_url[sizeof(cfg->mempool_url) - 1] = '\0';
    cfg->node_rpc_url[sizeof(cfg->node_rpc_url) - 1] = '\0';
    cfg->node_rpc_user[sizeof(cfg->node_rpc_user) - 1] = '\0';
    cfg->node_rpc_pass[sizeof(cfg->node_rpc_pass) - 1] = '\0';
    cfg->tz_posix[sizeof(cfg->tz_posix) - 1] = '\0';
    cfg->wifi_ssid[sizeof(cfg->wifi_ssid) - 1] = '\0';
    cfg->wifi_pass[sizeof(cfg->wifi_pass) - 1] = '\0';
    if (cfg->node_mode > BT_NODE_BITCOIN_RPC) cfg->node_mode = BT_NODE_PUBLIC;
    if (cfg->node_rpc_url[0] != '\0') {
        size_t rlen = strlen(cfg->node_rpc_url);
        while (rlen > 8 && cfg->node_rpc_url[rlen - 1] == '/') cfg->node_rpc_url[--rlen] = '\0';
        if (!bt_validate_url(cfg->node_rpc_url)) cfg->node_rpc_url[0] = '\0';
    }
    for (int i = 0; i < BT_MAX_MINERS; i++) {
        cfg->miners[i].label[sizeof(cfg->miners[i].label) - 1] = '\0';
        cfg->miners[i].host[sizeof(cfg->miners[i].host) - 1] = '\0';
        size_t hlen = strlen(cfg->miners[i].host);
        while (hlen > 0 && cfg->miners[i].host[hlen - 1] == '/') cfg->miners[i].host[--hlen] = '\0';
        if (!bt_validate_host(cfg->miners[i].host)) {
            cfg->miners[i].host[0] = '\0';
        }
    }
    for (int i = 0; i < BT_MAX_WORLD_CITIES; i++) {
        cfg->cities[i].name[sizeof(cfg->cities[i].name) - 1] = '\0';
        cfg->cities[i].tz_posix[sizeof(cfg->cities[i].tz_posix) - 1] = '\0';
    }

    if (cfg->mempool_url[0] == '\0' || !bt_validate_url(cfg->mempool_url)) {
        snprintf(cfg->mempool_url, sizeof(cfg->mempool_url), "%s", BT_DEFAULT_MEMPOOL);
    } else {
        /* strip trailing slash */
        size_t len = strlen(cfg->mempool_url);
        while (len > 8 && cfg->mempool_url[len - 1] == '/') {
            cfg->mempool_url[--len] = '\0';
        }
    }
    if (cfg->tz_posix[0] == '\0') {
        snprintf(cfg->tz_posix, sizeof(cfg->tz_posix), "CET-1CEST,M3.5.0,M10.5.0/3");
    }
    if (strcmp(cfg->language, "en") != 0 && strcmp(cfg->language, "de") != 0) {
        snprintf(cfg->language, sizeof(cfg->language), "de");
    }

    /* Guarantee page_order is a valid permutation of 0..BT_PAGE_COUNT-1 */
    bool seen[BT_PAGE_COUNT] = { false };
    bool ok = true;
    for (int i = 0; i < BT_PAGE_COUNT; i++) {
        uint8_t p = cfg->page_order[i];
        if (p >= BT_PAGE_COUNT || seen[p]) {
            ok = false;
            break;
        }
        seen[p] = true;
    }
    if (!ok) {
        for (int i = 0; i < BT_PAGE_COUNT; i++) cfg->page_order[i] = (uint8_t)i;
    }

    /* Always keep CONFIG visible and at least one page visible */
    cfg->page_visible_mask |= (uint16_t)(1u << BT_PAGE_CONFIG);
    cfg->page_visible_mask &= (uint16_t)((1u << BT_PAGE_COUNT) - 1u);
    if ((cfg->page_visible_mask & (uint16_t)~(1u << BT_PAGE_CONFIG)) == 0) {
        cfg->page_visible_mask |= (uint16_t)(1u << BT_PAGE_PRICE);
    }
    /* Null-terminate strings defensively */
    cfg->mempool_url[sizeof(cfg->mempool_url) - 1] = '\0';
    cfg->tz_posix[sizeof(cfg->tz_posix) - 1] = '\0';
    cfg->wifi_ssid[sizeof(cfg->wifi_ssid) - 1] = '\0';
    cfg->wifi_pass[sizeof(cfg->wifi_pass) - 1] = '\0';
}

bool bt_settings_migrate_v3_blob(const void *raw, size_t blob_len, bt_settings_t *out)
{
    if (!raw || !out || blob_len != sizeof(bt_settings_blob_v3_t)) return false;
    const bt_settings_blob_v3_t *b3 = (const bt_settings_blob_v3_t *)raw;
    if (b3->magic != BT_SETTINGS_MAGIC ||
        b3->version != BT_SETTINGS_VERSION_V3 ||
        b3->crc != bt_crc32(&b3->cfg, sizeof(b3->cfg))) {
        return false;
    }
    const bt_settings_v3_t *s = &b3->cfg;
    bt_settings_defaults(out);
    out->currency = s->currency;
    out->split_screen = s->split_screen;
    out->secondary_currency = s->secondary_currency;
    out->page_visible_mask = (uint16_t)(s->page_visible_mask | (1u << BT_PAGE_SLIDESHOW));
    for (int i = 0; i < BT_PAGE_COUNT_V3; i++) {
        out->page_order[i] = s->page_order[i];
    }
    out->page_order[BT_PAGE_COUNT_V3] = BT_PAGE_SLIDESHOW;
    out->chart_timeframe = s->chart_timeframe;
    out->auto_rotate_sec = s->auto_rotate_sec;
    out->brightness = s->brightness;
    out->rotate_180 = s->rotate_180;
    out->block_classic_mode = s->block_classic_mode;
    out->clock_world_mode = s->clock_world_mode;
    memcpy(out->language, s->language, sizeof(out->language));
    out->nightmode_enabled = s->nightmode_enabled;
    out->night_start_hour = s->night_start_hour;
    out->night_start_min = s->night_start_min;
    out->night_end_hour = s->night_end_hour;
    out->night_end_min = s->night_end_min;
    out->night_dim_percent = s->night_dim_percent;
    out->alert_enabled = s->alert_enabled;
    out->alert_high = s->alert_high;
    out->alert_low = s->alert_low;
    out->alert_cooldown_sec = s->alert_cooldown_sec;
    out->node_mode = s->node_mode;
    memcpy(out->mempool_url, s->mempool_url, sizeof(out->mempool_url));
    memcpy(out->node_rpc_url, s->node_rpc_url, sizeof(out->node_rpc_url));
    memcpy(out->node_rpc_user, s->node_rpc_user, sizeof(out->node_rpc_user));
    memcpy(out->node_rpc_pass, s->node_rpc_pass, sizeof(out->node_rpc_pass));
    out->node_fallback_public = s->node_fallback_public;
    memcpy(out->tz_posix, s->tz_posix, sizeof(out->tz_posix));
    memcpy(out->wifi_ssid, s->wifi_ssid, sizeof(out->wifi_ssid));
    memcpy(out->wifi_pass, s->wifi_pass, sizeof(out->wifi_pass));
    memcpy(out->miners, s->miners, sizeof(out->miners));
    memcpy(out->cities, s->cities, sizeof(out->cities));
    out->sound_master = s->sound_master;
    out->sound_volume = s->sound_volume;
    out->sound_new_block = s->sound_new_block;
    out->sound_price_alert = s->sound_price_alert;
    out->sound_bitaxe_warn = s->sound_bitaxe_warn;
    out->sound_touch_click = s->sound_touch_click;
    out->sound_mute_night = s->sound_mute_night;
    out->battery_mode = s->battery_mode;
    out->auto_dim_sec = s->auto_dim_sec;
    out->auto_sleep_sec = s->auto_sleep_sec;
    out->polling_multiplier = s->polling_multiplier;
    out->saved_sats = s->saved_sats;
    out->slideshow_interval_sec = 10;
    out->slideshow_shuffle = false;
    bt_settings_validate(out);
    return true;
}

size_t bt_settings_test_make_v3_blob(const bt_settings_t *src, void *out_buf, size_t out_cap)
{
    if (!src || !out_buf || out_cap < sizeof(bt_settings_blob_v3_t)) return 0;
    bt_settings_blob_v3_t b3;
    memset(&b3, 0, sizeof(b3));
    b3.magic = BT_SETTINGS_MAGIC;
    b3.version = BT_SETTINGS_VERSION_V3;
    b3.cfg.currency = src->currency;
    b3.cfg.split_screen = src->split_screen;
    b3.cfg.secondary_currency = src->secondary_currency;
    b3.cfg.page_visible_mask = (uint16_t)(src->page_visible_mask & ((1u << BT_PAGE_COUNT_V3) - 1u));
    for (int i = 0; i < BT_PAGE_COUNT_V3; i++) b3.cfg.page_order[i] = (uint8_t)i;
    b3.cfg.chart_timeframe = src->chart_timeframe;
    b3.cfg.auto_rotate_sec = src->auto_rotate_sec;
    b3.cfg.brightness = src->brightness;
    b3.cfg.rotate_180 = src->rotate_180;
    b3.cfg.block_classic_mode = src->block_classic_mode;
    b3.cfg.clock_world_mode = src->clock_world_mode;
    memcpy(b3.cfg.language, src->language, sizeof(b3.cfg.language));
    b3.cfg.nightmode_enabled = src->nightmode_enabled;
    b3.cfg.night_start_hour = src->night_start_hour;
    b3.cfg.night_start_min = src->night_start_min;
    b3.cfg.night_end_hour = src->night_end_hour;
    b3.cfg.night_end_min = src->night_end_min;
    b3.cfg.night_dim_percent = src->night_dim_percent;
    b3.cfg.alert_enabled = src->alert_enabled;
    b3.cfg.alert_high = src->alert_high;
    b3.cfg.alert_low = src->alert_low;
    b3.cfg.alert_cooldown_sec = src->alert_cooldown_sec;
    b3.cfg.node_mode = src->node_mode;
    memcpy(b3.cfg.mempool_url, src->mempool_url, sizeof(b3.cfg.mempool_url));
    memcpy(b3.cfg.node_rpc_url, src->node_rpc_url, sizeof(b3.cfg.node_rpc_url));
    memcpy(b3.cfg.node_rpc_user, src->node_rpc_user, sizeof(b3.cfg.node_rpc_user));
    memcpy(b3.cfg.node_rpc_pass, src->node_rpc_pass, sizeof(b3.cfg.node_rpc_pass));
    b3.cfg.node_fallback_public = src->node_fallback_public;
    memcpy(b3.cfg.tz_posix, src->tz_posix, sizeof(b3.cfg.tz_posix));
    memcpy(b3.cfg.wifi_ssid, src->wifi_ssid, sizeof(b3.cfg.wifi_ssid));
    memcpy(b3.cfg.wifi_pass, src->wifi_pass, sizeof(b3.cfg.wifi_pass));
    memcpy(b3.cfg.miners, src->miners, sizeof(b3.cfg.miners));
    memcpy(b3.cfg.cities, src->cities, sizeof(b3.cfg.cities));
    b3.cfg.sound_master = src->sound_master;
    b3.cfg.sound_volume = src->sound_volume;
    b3.cfg.sound_new_block = src->sound_new_block;
    b3.cfg.sound_price_alert = src->sound_price_alert;
    b3.cfg.sound_bitaxe_warn = src->sound_bitaxe_warn;
    b3.cfg.sound_touch_click = src->sound_touch_click;
    b3.cfg.sound_mute_night = src->sound_mute_night;
    b3.cfg.battery_mode = src->battery_mode;
    b3.cfg.auto_dim_sec = src->auto_dim_sec;
    b3.cfg.auto_sleep_sec = src->auto_sleep_sec;
    b3.cfg.polling_multiplier = src->polling_multiplier;
    b3.cfg.saved_sats = src->saved_sats;
    b3.crc = bt_crc32(&b3.cfg, sizeof(b3.cfg));
    memcpy(out_buf, &b3, sizeof(b3));
    return sizeof(b3);
}

bool bt_settings_load(bt_settings_t *cfg)
{
    if (!cfg) return false;
    bt_settings_defaults(cfg);
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    esp_err_t err = nvs_open(BT_NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "No saved settings yet (%s), using defaults", esp_err_to_name(err));
        return false;
    }
    bt_settings_blob_t blob;
    size_t sz = sizeof(blob);
    err = nvs_get_blob(h, BT_NVS_KEY, &blob, &sz);
    if (err == ESP_OK && sz == sizeof(blob) &&
        blob.magic == BT_SETTINGS_MAGIC && blob.version == BT_SETTINGS_VERSION &&
        blob.crc == bt_crc32(&blob.cfg, sizeof(blob.cfg))) {
        nvs_close(h);
        *cfg = blob.cfg;
        bt_settings_validate(cfg);
        return true;
    }

    /* Lossless NVS v3 -> v4 migration (preserves Wi-Fi SSID/password, node config, miners, cities!) */
    bt_settings_blob_v3_t b3;
    size_t sz3 = sizeof(b3);
    err = nvs_get_blob(h, BT_NVS_KEY_V3, &b3, &sz3);
    nvs_close(h);
    if (err == ESP_OK && bt_settings_migrate_v3_blob(&b3, sz3, cfg)) {
        ESP_LOGI(TAG, "Migrated NVS settings v3 -> v4 cleanly (Wi-Fi SSID='%s' preserved)", cfg->wifi_ssid);
        bt_settings_save(cfg);
        return true;
    }

    ESP_LOGW(TAG, "Settings blob missing/corrupt/version mismatch, using defaults");
    bt_settings_defaults(cfg);
    return false;
#else
    if (!s_host_nvs_valid) return false;
    if (s_host_nvs_blob.magic != BT_SETTINGS_MAGIC ||
        s_host_nvs_blob.version != BT_SETTINGS_VERSION ||
        s_host_nvs_blob.crc != bt_crc32(&s_host_nvs_blob.cfg, sizeof(s_host_nvs_blob.cfg))) {
        return false;
    }
    *cfg = s_host_nvs_blob.cfg;
    bt_settings_validate(cfg);
    return true;
#endif
}

bool bt_settings_save(const bt_settings_t *cfg)
{
    if (!cfg) return false;
    bt_settings_blob_t blob;
    memset(&blob, 0, sizeof(blob));
    blob.magic = BT_SETTINGS_MAGIC;
    blob.version = BT_SETTINGS_VERSION;
    blob.cfg = *cfg;
    bt_settings_validate(&blob.cfg);
    blob.crc = bt_crc32(&blob.cfg, sizeof(blob.cfg));
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    esp_err_t err = nvs_open(BT_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_set_blob(h, BT_NVS_KEY, &blob, sizeof(blob));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs save failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
#else
    s_host_nvs_blob = blob;
    s_host_nvs_valid = true;
    return true;
#endif
}

bool bt_settings_reset(bt_settings_t *cfg)
{
    if (!cfg) return false;
    bt_settings_defaults(cfg);
    return bt_settings_save(cfg);
}

bool bt_settings_is_page_visible(const bt_settings_t *cfg, bt_page_id_t page)
{
    if (!cfg || page >= BT_PAGE_COUNT) return false;
    if (page == BT_PAGE_CONFIG) return true;
    return (cfg->page_visible_mask & (1u << page)) != 0;
}

bool bt_settings_toggle_page_visible(bt_settings_t *cfg, bt_page_id_t page)
{
    if (!cfg || page >= BT_PAGE_COUNT || page == BT_PAGE_CONFIG) return false;
    uint16_t bit = (uint16_t)(1u << page);
    if (cfg->page_visible_mask & bit) {
        uint16_t next = (uint16_t)(cfg->page_visible_mask & ~bit);
        if ((next & (uint16_t)~(1u << BT_PAGE_CONFIG)) == 0) {
            return false; /* cannot hide last page */
        }
        cfg->page_visible_mask = next;
    } else {
        cfg->page_visible_mask |= bit;
    }
    return true;
}

bt_page_id_t bt_settings_next_page(const bt_settings_t *cfg, bt_page_id_t current, int dir)
{
    if (!cfg) return BT_PAGE_PRICE;
    int idx = 0;
    for (int i = 0; i < BT_PAGE_COUNT; i++) {
        if (cfg->page_order[i] == (uint8_t)current) {
            idx = i;
            break;
        }
    }
    int step = (dir >= 0) ? 1 : -1;
    for (int n = 1; n <= BT_PAGE_COUNT; n++) {
        int cand_idx = (idx + n * step + BT_PAGE_COUNT * 2) % BT_PAGE_COUNT;
        bt_page_id_t p = (bt_page_id_t)cfg->page_order[cand_idx];
        if (bt_settings_is_page_visible(cfg, p)) {
            return p;
        }
    }
    return BT_PAGE_PRICE;
}

const char *bt_currency_code(bt_currency_t cur)
{
    switch (cur) {
        case BT_CUR_USD: return "USD";
        case BT_CUR_CHF: return "CHF";
        default:         return "EUR";
    }
}

const char *bt_currency_symbol(bt_currency_t cur)
{
    switch (cur) {
        case BT_CUR_USD: return "$";
        case BT_CUR_CHF: return "CHF";
        default:         return "EUR";
    }
}

bt_currency_t bt_currency_parse(const char *str)
{
    if (!str) return BT_CUR_EUR;
    if (strcasecmp(str, "USD") == 0) return BT_CUR_USD;
    if (strcasecmp(str, "CHF") == 0) return BT_CUR_CHF;
    return BT_CUR_EUR;
}

const char *bt_timeframe_label(bt_timeframe_t tf)
{
    switch (tf) {
        case BT_TF_24H:  return "24H";
        case BT_TF_3D:   return "3D";
        case BT_TF_5D:   return "5D";
        case BT_TF_1W:   return "1W";
        case BT_TF_1M:   return "1M";
        case BT_TF_1Y:   return "1Y";
        case BT_TF_LIVE: return "Live";
        default:         return "24H";
    }
}

bt_timeframe_t bt_timeframe_parse(const char *str)
{
    if (!str) return BT_TF_24H;
    if (strcasecmp(str, "3D") == 0) return BT_TF_3D;
    if (strcasecmp(str, "5D") == 0) return BT_TF_5D;
    if (strcasecmp(str, "1W") == 0) return BT_TF_1W;
    if (strcasecmp(str, "1M") == 0) return BT_TF_1M;
    if (strcasecmp(str, "1Y") == 0) return BT_TF_1Y;
    if (strcasecmp(str, "LIVE") == 0) return BT_TF_LIVE;
    return BT_TF_24H;
}
