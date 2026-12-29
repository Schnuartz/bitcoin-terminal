#include "bt_state.h"
#include "bt_settings.h"
#include "bt_chart_cache.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdatomic.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static SemaphoreHandle_t s_mutex = NULL;
static void lock_impl(void)   { if (s_mutex) xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY); }
static void unlock_impl(void) { if (s_mutex) xSemaphoreGiveRecursive(s_mutex); }
#else
#include <pthread.h>
static pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;
static void lock_impl(void)   { pthread_mutex_lock(&s_mutex); }
static void unlock_impl(void) { pthread_mutex_unlock(&s_mutex); }
#endif

#define BT_MAX_SUBSCRIBERS 12

typedef struct {
    bt_event_cb_t cb;
    void *ctx;
    bool used;
} sub_slot_t;

static bt_state_t s_state;
static bt_settings_t s_settings;
static sub_slot_t s_subs[BT_MAX_SUBSCRIBERS];
static bool s_inited = false;
static atomic_bool s_nvs_dirty = false;
static atomic_uint_fast32_t s_nvs_dirty_since_ms = 0;

#ifdef ESP_PLATFORM
static uint32_t now_ms_stub(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}
#endif

void bt_state_init(void)
{
#ifdef ESP_PLATFORM
    if (!s_mutex) s_mutex = xSemaphoreCreateRecursiveMutex();
#endif
    lock_impl();
    memset(&s_state, 0, sizeof(s_state));
    memset(s_subs, 0, sizeof(s_subs));
    bt_settings_defaults(&s_settings);
    s_inited = true;
    unlock_impl();
    bt_chart_cache_init();
}

void bt_state_get(bt_state_t *out)
{
    if (!out) return;
    if (!s_inited) bt_state_init();
    lock_impl();
    *out = s_state;
    unlock_impl();
}

void bt_state_get_settings(bt_settings_t *out)
{
    if (!out) return;
    if (!s_inited) bt_state_init();
    lock_impl();
    *out = s_settings;
    unlock_impl();
}

void bt_state_set_settings(const bt_settings_t *cfg, bool persist)
{
    if (!cfg) return;
    if (!s_inited) bt_state_init();
    bt_settings_t clean = *cfg;
    bt_settings_validate(&clean);
    lock_impl();
    s_settings = clean;
    s_state.seq++;
    unlock_impl();
    if (persist) {
#ifdef ESP_PLATFORM
        /* Debounce NVS writes off the LVGL PSRAM stack; supervisor_task flushes safely. */
        atomic_store(&s_nvs_dirty_since_ms, now_ms_stub());
        atomic_store(&s_nvs_dirty, true);
#else
        bt_settings_save(&clean);
#endif
    }
    bt_event_t evt = { .type = BT_EVT_SETTINGS_CHANGED };
    bt_state_emit(&evt);
}

bool bt_state_nvs_flush_if_due(uint32_t now_ms, bool force)
{
    if (!atomic_load(&s_nvs_dirty)) return false;
    uint32_t since = (uint32_t)atomic_load(&s_nvs_dirty_since_ms);
    if (!force && (uint32_t)(now_ms - since) < 1200u) return false;

    bt_settings_t copy;
    lock_impl();
    copy = s_settings;
    atomic_store(&s_nvs_dirty, false);
    unlock_impl();
    return bt_settings_save(&copy);
}

void bt_state_load_initial_hw(bt_state_t *st, const bt_settings_t *cfg)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    (void)cfg;
    st->sys.wifi_connected = false;
    st->sys.ap_mode = false;
    st->sys.ip_addr[0] = '\0';
    st->sys.battery_pct = 255;
    st->sys.power_state = BT_POWER_ACTIVE;
    snprintf(st->ota.latest_version, sizeof(st->ota.latest_version), "%s", BT_FW_VERSION);
    for (int i = 0; i < BT_MAX_MINERS; i++) {
        if (cfg && cfg->miners[i].host[0] != '\0') {
            st->miners[i].configured = true;
            st->miners[i].online = false;
            snprintf(st->miners[i].ip, sizeof(st->miners[i].ip), "%s", cfg->miners[i].host);
            snprintf(st->miners[i].hostname, sizeof(st->miners[i].hostname), "%s",
                     cfg->miners[i].label[0] ? cfg->miners[i].label : "Bitaxe");
        }
    }
    st->seq = 1;
}

bt_state_t *bt_state_lock(void)
{
    if (!s_inited) bt_state_init();
    lock_impl();
    return &s_state;
}

void bt_state_unlock(bool notify_updated)
{
    if (notify_updated) {
        s_state.seq++;
    }
    unlock_impl();
    if (notify_updated) {
        bt_event_t evt = { .type = BT_EVT_STATE_UPDATED };
        bt_state_emit(&evt);
    }
}

int bt_state_subscribe(bt_event_cb_t cb, void *user_ctx)
{
    if (!cb) return -1;
    if (!s_inited) bt_state_init();
    int slot = -1;
    lock_impl();
    for (int i = 0; i < BT_MAX_SUBSCRIBERS; i++) {
        if (!s_subs[i].used) {
            s_subs[i].cb = cb;
            s_subs[i].ctx = user_ctx;
            s_subs[i].used = true;
            slot = i;
            break;
        }
    }
    unlock_impl();
    return slot;
}

void bt_state_unsubscribe(int slot)
{
    if (slot < 0 || slot >= BT_MAX_SUBSCRIBERS) return;
    lock_impl();
    s_subs[slot].used = false;
    s_subs[slot].cb = NULL;
    s_subs[slot].ctx = NULL;
    unlock_impl();
}

void bt_state_emit(const bt_event_t *evt)
{
    if (!evt) return;
    sub_slot_t copy[BT_MAX_SUBSCRIBERS];
    lock_impl();
    memcpy(copy, s_subs, sizeof(copy));
    unlock_impl();
    for (int i = 0; i < BT_MAX_SUBSCRIBERS; i++) {
        if (copy[i].used && copy[i].cb) {
            copy[i].cb(evt, copy[i].ctx);
        }
    }
}

void bt_state_load_demo_data(bt_state_t *st, const bt_settings_t *cfg)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));

    const int64_t now = 1798459200LL; /* 2026-12-28 ~12:00 CET */

    st->price.price[BT_CUR_EUR] = 89420.0;
    st->price.price[BT_CUR_USD] = 96850.0;
    st->price.price[BT_CUR_CHF] = 83910.0;
    st->price.change_24h_pct[BT_CUR_EUR] = 2.84;
    st->price.change_24h_pct[BT_CUR_USD] = 3.12;
    st->price.change_24h_pct[BT_CUR_CHF] = 2.45;
    st->price.change_7d_pct[BT_CUR_EUR] = 6.18;
    st->price.change_7d_pct[BT_CUR_USD] = 6.74;
    st->price.change_7d_pct[BT_CUR_CHF] = 5.92;
    st->price.market_cap[BT_CUR_EUR] = 1.79e12;
    st->price.market_cap[BT_CUR_USD] = 1.94e12;
    st->price.market_cap[BT_CUR_CHF] = 1.68e12;
    st->price.volume_24h[BT_CUR_EUR] = 42.3e9;
    st->price.volume_24h[BT_CUR_USD] = 45.8e9;
    st->price.volume_24h[BT_CUR_CHF] = 39.7e9;
    st->price.valid = true;
    st->price.updated_epoch = now;

    /* Populate multi-resolution demo chart cache (all 3 currencies & all 7 timeframes) */
    bt_chart_cache_populate_demo(BT_CUR_EUR, st->price.price[BT_CUR_EUR], now);
    bt_chart_cache_populate_demo(BT_CUR_USD, st->price.price[BT_CUR_USD], now);
    bt_chart_cache_populate_demo(BT_CUR_CHF, st->price.price[BT_CUR_CHF], now);

    bt_timeframe_t demo_tf = cfg ? cfg->chart_timeframe : BT_TF_24H;
    bt_currency_t demo_cur = cfg ? cfg->currency : BT_CUR_EUR;
    if (!bt_chart_cache_get(demo_cur, demo_tf, st->price.price[demo_cur], now, &st->chart)) {
        st->chart.timeframe = demo_tf;
        st->chart.currency = demo_cur;
        st->chart.valid = false;
    }

    /* Mempool & Blocks */
    st->mempool.tip_height = 981992;
    st->mempool.proj_count = 4;
    const float pf[4] = { 18.6f, 8.4f, 3.5f, 1.9f };
    const float pmin[4] = { 9.2f, 5.1f, 2.4f, 1.1f };
    const float pmax[4] = { 48.0f, 9.1f, 5.0f, 2.3f };
    const uint32_t ptx[4] = { 3180, 2940, 2610, 2120 };
    const float pv[4] = { 1.00f, 1.00f, 0.99f, 0.72f };
    for (int i = 0; i < 4; i++) {
        st->mempool.projected[i].median_fee_sat_vb = pf[i];
        st->mempool.projected[i].fee_min_sat_vb = pmin[i];
        st->mempool.projected[i].fee_max_sat_vb = pmax[i];
        st->mempool.projected[i].tx_count = ptx[i];
        st->mempool.projected[i].vsize_mb = pv[i];
        st->mempool.projected[i].total_fee_btc = 0.04f + (3 - i) * 0.045f;
    }

    st->mempool.mined_count = 4;
    const char *mpools[4] = { "Foundry USA", "AntPool", "F2Pool", "MARA Pool" };
    const float mf[4] = { 14.2f, 11.6f, 8.9f, 7.4f };
    const float mtot[4] = { 0.194f, 0.162f, 0.128f, 0.111f };
    const uint16_t mtx[4] = { 3412, 3198, 2876, 3041 };
    const float msz[4] = { 1.72f, 1.68f, 1.54f, 1.63f };
    for (int i = 0; i < 4; i++) {
        st->mempool.mined[i].height = 981992u - (uint32_t)i;
        snprintf(st->mempool.mined[i].pool, sizeof(st->mempool.mined[i].pool), "%s", mpools[i]);
        st->mempool.mined[i].median_fee_sat_vb = mf[i];
        st->mempool.mined[i].fee_min_sat_vb = mf[i] * 0.55f;
        st->mempool.mined[i].fee_max_sat_vb = mf[i] * 3.2f;
        st->mempool.mined[i].total_fee_btc = mtot[i];
        st->mempool.mined[i].tx_count = mtx[i];
        st->mempool.mined[i].size_mb = msz[i];
        st->mempool.mined[i].timestamp = now - (i * 610 + 180);
    }

    st->mempool.fees.fastest_fee = 12.4f;
    st->mempool.fees.half_hour_fee = 8.2f;
    st->mempool.fees.hour_fee = 5.1f;
    st->mempool.fees.economy_fee = 2.6f;
    st->mempool.fees.minimum_fee = 1.2f;
    st->mempool.fees.valid = true;

    st->mempool.difficulty.progress_pct = 64.2f;
    st->mempool.difficulty.change_pct = 3.45f;
    st->mempool.difficulty.remaining_days = 4.9f;
    st->mempool.difficulty.remaining_blocks = 722;
    st->mempool.difficulty.avg_block_time_min = 9.67f;
    st->mempool.difficulty.valid = true;

    st->mempool.hashrate_ehs = 842.6f;
    st->mempool.hashrate_hist_count = 24;
    for (int i = 0; i < 24; i++) {
        float t = (float)i / 23.0f;
        st->mempool.hashrate_hist[i] = 760.0f + t * 82.0f + sinf(t * 9.0f) * 18.0f;
    }

    st->mempool.pool_count = 5;
    const char *pnames[5] = { "Foundry", "AntPool", "ViaBTC", "F2Pool", "Andere" };
    const float pshares[5] = { 31.4f, 22.8f, 14.2f, 11.6f, 20.0f };
    const uint32_t pcols[5] = { 0xF7931A, 0x3B82F6, 0x22C55E, 0xA855F7, 0x4B5563 };
    for (int i = 0; i < 5; i++) {
        snprintf(st->mempool.pools[i].name, sizeof(st->mempool.pools[i].name), "%s", pnames[i]);
        st->mempool.pools[i].share_pct = pshares[i];
        st->mempool.pools[i].color_hex = pcols[i];
        st->mempool.pools[i].block_count = (uint32_t)(pshares[i] * 10.0f);
    }

    st->mempool.circulating_btc = 20131228.125;
    st->mempool.halving_blocks_left = 68008;
    st->mempool.halving_progress_pct = 67.6f;
    st->mempool.halving_days_left = 472.0f;
    snprintf(st->mempool.halving_est_date, sizeof(st->mempool.halving_est_date), "Apr 2028");
    st->mempool.valid = true;
    st->mempool.updated_epoch = now;

    /* Fear & Greed */
    st->fng.score = 68;
    snprintf(st->fng.label, sizeof(st->fng.label), "Greed");
    st->fng.yesterday = 64;
    st->fng.last_week = 52;
    st->fng.last_month = 41;
    st->fng.valid = true;
    st->fng.updated_epoch = now;

    /* Bitaxe Miner Demo */
    st->miners[0].configured = true;
    st->miners[0].online = true;
    snprintf(st->miners[0].hostname, sizeof(st->miners[0].hostname), "Bitaxe Gamma");
    snprintf(st->miners[0].ip, sizeof(st->miners[0].ip), "192.168.1.42");
    st->miners[0].hashrate_ghs = 1245.0f;
    snprintf(st->miners[0].best_diff, sizeof(st->miners[0].best_diff), "418.6M");
    snprintf(st->miners[0].best_session_diff, sizeof(st->miners[0].best_session_diff), "42.1M");
    st->miners[0].network_diff_t = 114.2f;
    st->miners[0].temp_c = 58.4f;
    st->miners[0].vr_temp_c = 63.2f;
    st->miners[0].power_w = 17.8f;
    st->miners[0].fan_rpm = 4820;
    st->miners[0].fan_pct = 62;
    st->miners[0].shares_accepted = 14820;
    st->miners[0].shares_rejected = 14;
    st->miners[0].overheat_warn = false;

    st->miners[1].configured = true;
    st->miners[1].online = true;
    snprintf(st->miners[1].hostname, sizeof(st->miners[1].hostname), "Bitaxe Supra");
    snprintf(st->miners[1].ip, sizeof(st->miners[1].ip), "192.168.1.43");
    st->miners[1].hashrate_ghs = 682.0f;
    snprintf(st->miners[1].best_diff, sizeof(st->miners[1].best_diff), "194.2M");
    snprintf(st->miners[1].best_session_diff, sizeof(st->miners[1].best_session_diff), "18.7M");
    st->miners[1].network_diff_t = 114.2f;
    st->miners[1].temp_c = 54.1f;
    st->miners[1].vr_temp_c = 59.8f;
    st->miners[1].power_w = 12.4f;
    st->miners[1].fan_rpm = 3980;
    st->miners[1].fan_pct = 51;
    st->miners[1].shares_accepted = 9104;
    st->miners[1].shares_rejected = 6;
    st->miners[1].overheat_warn = false;

    st->ota.update_available = false;
    snprintf(st->ota.latest_version, sizeof(st->ota.latest_version), "%s", BT_FW_VERSION);

    st->sys.wifi_connected = true;
    st->sys.ap_mode = false;
    snprintf(st->sys.ip_addr, sizeof(st->sys.ip_addr), "192.168.1.108");
    st->sys.wifi_rssi = -54;
    st->sys.time_synced = true;
    st->sys.now_epoch = now;
    st->sys.on_battery = false;
    st->sys.battery_pct = 255;
    st->sys.nightmode_active = false;
    st->sys.power_state = BT_POWER_ACTIVE;
    st->seq = 1;
}
