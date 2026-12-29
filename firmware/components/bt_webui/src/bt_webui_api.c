#include "bt_webui_api.h"
#include "bt_settings.h"
#include "cJSON.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static void jcopy_str(const cJSON *obj, const char *key, char *dst, size_t dst_len)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(it) && it->valuestring) {
        snprintf(dst, dst_len, "%s", it->valuestring);
    }
}

static void jcopy_bool(const cJSON *obj, const char *key, bool *dst)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsBool(it)) *dst = cJSON_IsTrue(it);
}

static void jcopy_u8(const cJSON *obj, const char *key, uint8_t *dst)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(it)) *dst = (uint8_t)it->valueint;
}

static void jcopy_u16(const cJSON *obj, const char *key, uint16_t *dst)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(it)) *dst = (uint16_t)it->valueint;
}

static void jcopy_dbl(const cJSON *obj, const char *key, double *dst)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(it) && isfinite(it->valuedouble)) *dst = it->valuedouble;
}

char *bt_webui_config_to_json(const bt_settings_t *cfg)
{
    if (!cfg) return NULL;
    cJSON *r = cJSON_CreateObject();
    if (!r) return NULL;

    cJSON_AddStringToObject(r, "currency", bt_currency_code(cfg->currency));
    cJSON_AddBoolToObject(r, "split_screen", cfg->split_screen);
    cJSON_AddStringToObject(r, "secondary_currency", bt_currency_code(cfg->secondary_currency));
    cJSON_AddNumberToObject(r, "page_visible_mask", cfg->page_visible_mask);
    cJSON *order = cJSON_CreateArray();
    for (int i = 0; i < BT_PAGE_COUNT; i++) {
        cJSON_AddItemToArray(order, cJSON_CreateNumber(cfg->page_order[i]));
    }
    cJSON_AddItemToObject(r, "page_order", order);

    cJSON_AddStringToObject(r, "chart_timeframe", bt_timeframe_label(cfg->chart_timeframe));
    cJSON_AddNumberToObject(r, "auto_rotate_sec", cfg->auto_rotate_sec);
    cJSON_AddNumberToObject(r, "brightness", cfg->brightness);
    cJSON_AddBoolToObject(r, "rotate_180", cfg->rotate_180);
    cJSON_AddBoolToObject(r, "block_classic_mode", cfg->block_classic_mode);
    cJSON_AddBoolToObject(r, "clock_world_mode", cfg->clock_world_mode);
    cJSON_AddStringToObject(r, "language", cfg->language);

    cJSON_AddBoolToObject(r, "nightmode_enabled", cfg->nightmode_enabled);
    char nt[8];
    snprintf(nt, sizeof(nt), "%02u:%02u", cfg->night_start_hour, cfg->night_start_min);
    cJSON_AddStringToObject(r, "night_start", nt);
    snprintf(nt, sizeof(nt), "%02u:%02u", cfg->night_end_hour, cfg->night_end_min);
    cJSON_AddStringToObject(r, "night_end", nt);
    cJSON_AddNumberToObject(r, "night_dim_percent", cfg->night_dim_percent);

    cJSON_AddBoolToObject(r, "alert_enabled", cfg->alert_enabled);
    cJSON_AddNumberToObject(r, "alert_high", cfg->alert_high);
    cJSON_AddNumberToObject(r, "alert_low", cfg->alert_low);
    cJSON_AddNumberToObject(r, "alert_cooldown_sec", cfg->alert_cooldown_sec);

    cJSON_AddNumberToObject(r, "node_mode", cfg->node_mode);
    cJSON_AddStringToObject(r, "mempool_url", cfg->mempool_url);
    cJSON_AddStringToObject(r, "node_rpc_url", cfg->node_rpc_url);
    cJSON_AddStringToObject(r, "node_rpc_user", cfg->node_rpc_user);
    cJSON_AddBoolToObject(r, "node_rpc_pass_set", cfg->node_rpc_pass[0] != '\0');
    cJSON_AddBoolToObject(r, "node_fallback_public", cfg->node_fallback_public);
    cJSON_AddStringToObject(r, "tz_posix", cfg->tz_posix);
    cJSON_AddStringToObject(r, "wifi_ssid", cfg->wifi_ssid);
    cJSON_AddBoolToObject(r, "wifi_pass_set", cfg->wifi_pass[0] != '\0');

    cJSON *miners = cJSON_CreateArray();
    for (int i = 0; i < BT_MAX_MINERS; i++) {
        cJSON *m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "label", cfg->miners[i].label);
        cJSON_AddStringToObject(m, "host", cfg->miners[i].host);
        cJSON_AddItemToArray(miners, m);
    }
    cJSON_AddItemToObject(r, "miners", miners);

    cJSON_AddBoolToObject(r, "sound_master", cfg->sound_master);
    cJSON_AddNumberToObject(r, "sound_volume", cfg->sound_volume);
    cJSON_AddBoolToObject(r, "sound_new_block", cfg->sound_new_block);
    cJSON_AddBoolToObject(r, "sound_price_alert", cfg->sound_price_alert);
    cJSON_AddBoolToObject(r, "sound_bitaxe_warn", cfg->sound_bitaxe_warn);
    cJSON_AddBoolToObject(r, "sound_touch_click", cfg->sound_touch_click);
    cJSON_AddBoolToObject(r, "sound_mute_night", cfg->sound_mute_night);

    cJSON_AddBoolToObject(r, "battery_mode", cfg->battery_mode);
    cJSON_AddNumberToObject(r, "auto_dim_sec", cfg->auto_dim_sec);
    cJSON_AddNumberToObject(r, "auto_sleep_sec", cfg->auto_sleep_sec);
    cJSON_AddNumberToObject(r, "polling_multiplier", cfg->polling_multiplier);
    cJSON_AddNumberToObject(r, "slideshow_interval_sec", cfg->slideshow_interval_sec);
    cJSON_AddBoolToObject(r, "slideshow_shuffle", cfg->slideshow_shuffle);
    /* Privacy: intentionally do NOT expose saved_sats over HTTP API */

    char *out = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    return out;
}

bool bt_webui_config_apply_json(bt_settings_t *cfg, const char *json)
{
    if (!cfg || !json) return false;
    cJSON *r = cJSON_Parse(json);
    if (!cJSON_IsObject(r)) {
        cJSON_Delete(r);
        return false;
    }

    const cJSON *it = cJSON_GetObjectItemCaseSensitive(r, "currency");
    if (cJSON_IsString(it)) cfg->currency = bt_currency_parse(it->valuestring);
    jcopy_bool(r, "split_screen", &cfg->split_screen);
    it = cJSON_GetObjectItemCaseSensitive(r, "secondary_currency");
    if (cJSON_IsString(it)) cfg->secondary_currency = bt_currency_parse(it->valuestring);

    jcopy_u16(r, "page_visible_mask", &cfg->page_visible_mask);
    const cJSON *order = cJSON_GetObjectItemCaseSensitive(r, "page_order");
    if (cJSON_IsArray(order) && cJSON_GetArraySize(order) == BT_PAGE_COUNT) {
        bool valid_arr = true;
        uint8_t tmp[BT_PAGE_COUNT];
        for (int i = 0; i < BT_PAGE_COUNT; i++) {
            const cJSON *el = cJSON_GetArrayItem(order, i);
            if (!cJSON_IsNumber(el) || el->valueint < 0 || el->valueint >= BT_PAGE_COUNT) {
                valid_arr = false;
                break;
            }
            tmp[i] = (uint8_t)el->valueint;
        }
        if (valid_arr) memcpy(cfg->page_order, tmp, sizeof(tmp));
    }

    it = cJSON_GetObjectItemCaseSensitive(r, "chart_timeframe");
    if (cJSON_IsString(it)) cfg->chart_timeframe = bt_timeframe_parse(it->valuestring);
    jcopy_u16(r, "auto_rotate_sec", &cfg->auto_rotate_sec);
    jcopy_u8(r, "brightness", &cfg->brightness);
    jcopy_bool(r, "rotate_180", &cfg->rotate_180);
    jcopy_bool(r, "block_classic_mode", &cfg->block_classic_mode);
    jcopy_bool(r, "clock_world_mode", &cfg->clock_world_mode);
    jcopy_str(r, "language", cfg->language, sizeof(cfg->language));

    jcopy_bool(r, "nightmode_enabled", &cfg->nightmode_enabled);
    it = cJSON_GetObjectItemCaseSensitive(r, "night_start");
    if (cJSON_IsString(it) && it->valuestring) {
        unsigned h = 0, m = 0;
        if (sscanf(it->valuestring, "%u:%u", &h, &m) == 2 && h < 24 && m < 60) {
            cfg->night_start_hour = (uint8_t)h;
            cfg->night_start_min = (uint8_t)m;
        }
    }
    it = cJSON_GetObjectItemCaseSensitive(r, "night_end");
    if (cJSON_IsString(it) && it->valuestring) {
        unsigned h = 0, m = 0;
        if (sscanf(it->valuestring, "%u:%u", &h, &m) == 2 && h < 24 && m < 60) {
            cfg->night_end_hour = (uint8_t)h;
            cfg->night_end_min = (uint8_t)m;
        }
    }
    jcopy_u8(r, "night_dim_percent", &cfg->night_dim_percent);

    jcopy_bool(r, "alert_enabled", &cfg->alert_enabled);
    jcopy_dbl(r, "alert_high", &cfg->alert_high);
    jcopy_dbl(r, "alert_low", &cfg->alert_low);
    jcopy_u16(r, "alert_cooldown_sec", &cfg->alert_cooldown_sec);

    jcopy_u8(r, "node_mode", &cfg->node_mode);
    jcopy_str(r, "mempool_url", cfg->mempool_url, sizeof(cfg->mempool_url));
    jcopy_str(r, "node_rpc_url", cfg->node_rpc_url, sizeof(cfg->node_rpc_url));
    jcopy_str(r, "node_rpc_user", cfg->node_rpc_user, sizeof(cfg->node_rpc_user));
    it = cJSON_GetObjectItemCaseSensitive(r, "node_rpc_pass");
    if (cJSON_IsString(it) && it->valuestring && it->valuestring[0] != '\0') {
        snprintf(cfg->node_rpc_pass, sizeof(cfg->node_rpc_pass), "%s", it->valuestring);
    }
    jcopy_bool(r, "node_fallback_public", &cfg->node_fallback_public);
    jcopy_str(r, "tz_posix", cfg->tz_posix, sizeof(cfg->tz_posix));

    const cJSON *miners = cJSON_GetObjectItemCaseSensitive(r, "miners");
    if (cJSON_IsArray(miners)) {
        int n = cJSON_GetArraySize(miners);
        if (n > BT_MAX_MINERS) n = BT_MAX_MINERS;
        for (int i = 0; i < n; i++) {
            const cJSON *m = cJSON_GetArrayItem(miners, i);
            if (!cJSON_IsObject(m)) continue;
            jcopy_str(m, "label", cfg->miners[i].label, sizeof(cfg->miners[i].label));
            jcopy_str(m, "host", cfg->miners[i].host, sizeof(cfg->miners[i].host));
        }
    }

    jcopy_bool(r, "sound_master", &cfg->sound_master);
    jcopy_u8(r, "sound_volume", &cfg->sound_volume);
    jcopy_bool(r, "sound_new_block", &cfg->sound_new_block);
    jcopy_bool(r, "sound_price_alert", &cfg->sound_price_alert);
    jcopy_bool(r, "sound_bitaxe_warn", &cfg->sound_bitaxe_warn);
    jcopy_bool(r, "sound_touch_click", &cfg->sound_touch_click);
    jcopy_bool(r, "sound_mute_night", &cfg->sound_mute_night);

    jcopy_bool(r, "battery_mode", &cfg->battery_mode);
    jcopy_u16(r, "auto_dim_sec", &cfg->auto_dim_sec);
    jcopy_u16(r, "auto_sleep_sec", &cfg->auto_sleep_sec);
    jcopy_u8(r, "polling_multiplier", &cfg->polling_multiplier);
    jcopy_u16(r, "slideshow_interval_sec", &cfg->slideshow_interval_sec);
    jcopy_bool(r, "slideshow_shuffle", &cfg->slideshow_shuffle);

    /* Privacy/Safety: ignore saved_sats updates over unauthenticated LAN HTTP */
    cJSON_Delete(r);
    bt_settings_validate(cfg);
    return true;
}

char *bt_webui_status_to_json(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!st || !cfg) return NULL;
    cJSON *r = cJSON_CreateObject();
    if (!r) return NULL;

    cJSON_AddStringToObject(r, "product", BT_PRODUCT_NAME);
    cJSON_AddStringToObject(r, "version", BT_FW_VERSION);
    cJSON_AddBoolToObject(r, "wifi_connected", st->sys.wifi_connected);
    cJSON_AddBoolToObject(r, "ap_mode", st->sys.ap_mode);
    cJSON_AddStringToObject(r, "ip", st->sys.ip_addr);
    cJSON_AddNumberToObject(r, "rssi", st->sys.wifi_rssi);
    cJSON_AddBoolToObject(r, "nightmode_active", st->sys.nightmode_active);
    cJSON_AddBoolToObject(r, "on_battery", st->sys.on_battery);
    cJSON_AddNumberToObject(r, "battery_pct", st->sys.battery_pct);
    cJSON_AddBoolToObject(r, "sd_mounted", st->sys.sd_mounted);
    cJSON_AddNumberToObject(r, "sd_media_count", st->sys.sd_media_count);

    cJSON_AddNumberToObject(r, "price_eur", st->price.price[BT_CUR_EUR]);
    cJSON_AddNumberToObject(r, "price_usd", st->price.price[BT_CUR_USD]);
    cJSON_AddNumberToObject(r, "price_chf", st->price.price[BT_CUR_CHF]);
    cJSON_AddNumberToObject(r, "block_height", st->mempool.tip_height);
    cJSON_AddNumberToObject(r, "fastest_fee", st->mempool.fees.fastest_fee);
    cJSON_AddNumberToObject(r, "fng_score", st->fng.score);
    cJSON_AddStringToObject(r, "fng_label", st->fng.label);

    cJSON *miners = cJSON_CreateArray();
    for (int i = 0; i < BT_MAX_MINERS; i++) {
        cJSON *m = cJSON_CreateObject();
        cJSON_AddBoolToObject(m, "configured", st->miners[i].configured);
        cJSON_AddBoolToObject(m, "online", st->miners[i].online);
        cJSON_AddStringToObject(m, "hostname", st->miners[i].hostname);
        cJSON_AddStringToObject(m, "ip", st->miners[i].ip);
        cJSON_AddNumberToObject(m, "hashrate_ghs", st->miners[i].hashrate_ghs);
        cJSON_AddNumberToObject(m, "temp_c", st->miners[i].temp_c);
        cJSON_AddNumberToObject(m, "vr_temp_c", st->miners[i].vr_temp_c);
        cJSON_AddNumberToObject(m, "power_w", st->miners[i].power_w);
        cJSON_AddItemToArray(miners, m);
    }
    cJSON_AddItemToObject(r, "miners", miners);

    cJSON *node = cJSON_CreateObject();
    cJSON_AddBoolToObject(node, "active", st->node.active);
    cJSON_AddBoolToObject(node, "reachable", st->node.reachable);
    cJSON_AddStringToObject(node, "source", st->node.source_label);
    cJSON_AddStringToObject(node, "chain", st->node.chain);
    cJSON_AddNumberToObject(node, "blocks", st->node.blocks);
    cJSON_AddNumberToObject(node, "headers", st->node.headers);
    cJSON_AddNumberToObject(node, "sync_pct", st->node.sync_pct);
    cJSON_AddNumberToObject(node, "peers", st->node.peers);
    cJSON_AddNumberToObject(node, "mempool_tx", st->node.mempool_tx);
    cJSON_AddNumberToObject(node, "mempool_mb", st->node.mempool_mb);
    cJSON_AddStringToObject(node, "subversion", st->node.subversion);
    cJSON_AddBoolToObject(node, "pruned", st->node.pruned);
    cJSON_AddItemToObject(r, "node", node);

    cJSON *ota = cJSON_CreateObject();
    cJSON_AddBoolToObject(ota, "update_available", st->ota.update_available);
    cJSON_AddStringToObject(ota, "latest_version", st->ota.latest_version);
    cJSON_AddItemToObject(r, "ota", ota);

    char *out = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    return out;
}
