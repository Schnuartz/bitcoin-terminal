#include "bt_net_service.h"
#include "bt_api.h"
#include "bt_wifi.h"
#include "bt_state.h"
#include "bt_chart_cache.h"
#include "bt_alerts.h"
#include "bt_audio.h"
#include "bt_power.h"
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

static int64_t current_epoch_or_state(const bt_state_t *st)
{
    int64_t t = (int64_t)time(NULL);
    if (t > 1700000000LL) return t;
    if (st && st->sys.now_epoch > 1000000LL) return st->sys.now_epoch;
    if (st && st->price.updated_epoch > 1000000LL) return st->price.updated_epoch;
    return 0;
}

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

static const char *TAG = "bt_net";

#define CHART_NOTIFY_DEMAND (1u << 0)
#define CHART_NOTIFY_CUR    (1u << 1)
#define CHART_NOTIFY_FORCE  (1u << 2)
#define CHART_NOTIFY_WIFI   (1u << 3)

static TaskHandle_t s_chart_task = NULL;
static atomic_bool s_force_refresh = false;
static atomic_bool s_force_ota = false;
static atomic_int s_demand_tf = -1;
static atomic_int s_demand_cur = -1;
static atomic_uint s_demand_seq = 0;
static atomic_int s_last_known_cur = -1;

static bt_alert_state_t s_alert_state;
static SemaphoreHandle_t s_alert_mtx = NULL;
static uint32_t s_last_block_height = 0;

static void eval_price_alerts(const bt_settings_t *cfg, const bt_price_data_t *pr)
{
    if (!cfg || !pr || !pr->valid) return;
    if (!s_alert_mtx) s_alert_mtx = xSemaphoreCreateMutex();
    if (s_alert_mtx) xSemaphoreTake(s_alert_mtx, portMAX_DELAY);
    bt_alert_result_t ar = bt_alert_evaluate(&s_alert_state, cfg,
                                             pr->price[cfg->currency], (int64_t)time(NULL));
    if (s_alert_mtx) xSemaphoreGive(s_alert_mtx);

    if (ar == BT_ALERT_HIGH) {
        bt_audio_play(BT_SOUND_PRICE_ALERT_UP);
        bt_event_t ev = { .type = BT_EVT_PRICE_ALERT_HIGH, .data.alert_price = pr->price[cfg->currency] };
        bt_state_emit(&ev);
    } else if (ar == BT_ALERT_LOW) {
        bt_audio_play(BT_SOUND_PRICE_ALERT_DOWN);
        bt_event_t ev = { .type = BT_EVT_PRICE_ALERT_LOW, .data.alert_price = pr->price[cfg->currency] };
        bt_state_emit(&ev);
    }
}

static void wake_chart_task(uint32_t bits)
{
    TaskHandle_t h = s_chart_task;
    if (h) xTaskNotify(h, bits, eSetBits);
}

static void on_net_settings_event(const bt_event_t *evt, void *ctx)
{
    (void)ctx;
    if (!evt || evt->type != BT_EVT_SETTINGS_CHANGED) return;
    bt_settings_t cfg;
    bt_state_get_settings(&cfg);
    int prev = atomic_exchange(&s_last_known_cur, (int)cfg.currency);
    if (prev >= 0 && prev != (int)cfg.currency) {
        atomic_store(&s_demand_cur, (int)cfg.currency);
        atomic_store(&s_demand_tf, (int)cfg.chart_timeframe);
        atomic_fetch_add(&s_demand_seq, 1u);
        wake_chart_task(CHART_NOTIFY_CUR | CHART_NOTIFY_DEMAND);
    }
}

/* Publish cached chart for (cur, tf) into global bt_state if available */
static bool publish_active_chart(bt_currency_t cur, bt_timeframe_t tf, bt_chart_data_t *scratch)
{
    bt_state_t *st = bt_state_lock();
    double live_p = st->price.valid ? st->price.price[cur] : 0.0;
    int64_t now_ep = current_epoch_or_state(st);
    bt_state_unlock(false);

    if (!bt_chart_cache_get(cur, tf, live_p, now_ep, scratch)) {
        return false;
    }

    bt_settings_t cfg;
    bt_state_get_settings(&cfg);
    /* Only overwrite st->chart if this still matches user's active currency & timeframe */
    if (cfg.currency == cur && cfg.chart_timeframe == tf) {
        st = bt_state_lock();
        st->chart = *scratch;
        bt_state_unlock(true);
        return true;
    }
    return false;
}

static bool fetch_and_cache_span(bt_currency_t cur, bt_chart_span_t span,
                                 bt_raw_candle_t *raw, bt_chart_data_t *scratch,
                                 bt_settings_t *cfg)
{
    uint16_t cnt = 0;
    if (!bt_api_fetch_chart_bundle(cur, span, raw, BT_CHART_RAW_MAX, &cnt) || cnt < 2) {
        return false;
    }
    int64_t now_ep = (int64_t)time(NULL);
    if (now_ep < 1700000000LL) now_ep = (int64_t)raw[cnt - 1].ts;
    bt_chart_cache_put_raw(cur, span, raw, cnt, now_ep);

    /* Immediately push updated chart to UI if this span feeds the active timeframe */
    bt_state_get_settings(cfg);
    if (cfg->currency == cur) {
        publish_active_chart(cfg->currency, cfg->chart_timeframe, scratch);
    }
    return true;
}

static void chart_task(void *arg)
{
    (void)arg;
    bt_settings_t *cfg = heap_caps_calloc(1, sizeof(*cfg), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bt_raw_candle_t *raw = heap_caps_calloc(BT_CHART_RAW_MAX, sizeof(*raw), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bt_chart_data_t *ch = heap_caps_calloc(1, sizeof(*ch), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cfg || !raw || !ch) {
        ESP_LOGE(TAG, "OOM allocating bt_chart task buffers");
        free(cfg); free(raw); free(ch);
        vTaskDelete(NULL);
        return;
    }

    bool was_connected = false;
    bt_currency_t last_cur = (bt_currency_t)255;
    int64_t last_fast_price_ms = 0;
    uint32_t seen_seq = 0;

    while (1) {
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(1000));

        if (!bt_wifi_is_connected()) {
            if (was_connected) {
                was_connected = false;
                bt_api_reset_keepalive();
            }
            continue;
        }

        bt_state_get_settings(cfg);
        bt_state_t *st_ro = bt_state_lock();
        bool on_bat = st_ro->sys.on_battery;
        bt_price_data_t pr_snap = st_ro->price;
        bt_state_unlock(false);

        uint32_t mult = (cfg->battery_mode && on_bat && cfg->polling_multiplier > 1)
                        ? (uint32_t)cfg->polling_multiplier : 1u;

        bool just_connected = !was_connected || ((bits & CHART_NOTIFY_WIFI) != 0);
        bool cur_changed = (cfg->currency != last_cur) || ((bits & CHART_NOTIFY_CUR) != 0);
        bool force = ((bits & CHART_NOTIFY_FORCE) != 0);
        uint32_t cur_seq = atomic_load(&s_demand_seq);
        bool has_demand = ((bits & CHART_NOTIFY_DEMAND) != 0) || (cur_seq != seen_seq);

        if (just_connected) {
            was_connected = true;
            bt_api_reset_keepalive();
        }
        last_cur = cfg->currency;

        int64_t now_ms = esp_timer_get_time() / 1000LL;
        int64_t price_period_ms = (int64_t)bt_power_poll_interval(cfg, on_bat, 15) * 1000LL;

        /* 1. Express Live Spot Price every 15s (Kraken Ticker ~875 B keep-alive!) */
        if (just_connected || force || last_fast_price_ms == 0 ||
            (now_ms - last_fast_price_ms) >= price_period_ms) {
            bt_price_data_t pr = pr_snap;
            if (bt_api_fetch_price_fast(&pr)) {
                last_fast_price_ms = esp_timer_get_time() / 1000LL;
                bt_state_t *st = bt_state_lock();
                for (int i = 0; i < BT_CUR_COUNT; i++) {
                    if (pr.price[i] > 100.0) st->price.price[i] = pr.price[i];
                    if (pr.change_24h_pct[i] != 0.0 || !st->price.valid) {
                        st->price.change_24h_pct[i] = pr.change_24h_pct[i];
                    }
                }
                st->price.valid = true;
                st->price.updated_epoch = pr.updated_epoch;
                /* Anchor live spot price directly onto displayed chart so price & delta stay 100% synced! */
                if (st->chart.valid && st->chart.currency == cfg->currency) {
                    bt_chart_anchor_live_price(&st->chart, st->price.price[cfg->currency],
                                               current_epoch_or_state(st));
                }
                pr_snap = st->price;
                bt_state_unlock(true);
                eval_price_alerts(cfg, &pr_snap);
            } else {
                /* Retry in 5s rather than busy-spinning */
                last_fast_price_ms = now_ms - price_period_ms + 5000LL;
            }
        }

        /* 2. Priority demand handling: fetch the exact span needed for tapped timeframe FIRST */
        if (has_demand) {
            seen_seq = cur_seq;
            int d_tf = atomic_exchange(&s_demand_tf, -1);
            int d_cur = atomic_exchange(&s_demand_cur, -1);
            bt_timeframe_t req_tf = (d_tf >= 0 && d_tf < BT_TF_COUNT) ? (bt_timeframe_t)d_tf : cfg->chart_timeframe;
            bt_currency_t req_cur = (d_cur >= 0 && d_cur < BT_CUR_COUNT) ? (bt_currency_t)d_cur : cfg->currency;
            bt_chart_span_t req_span = (req_tf == BT_TF_LIVE) ? BT_CHART_SPAN_SHORT : bt_chart_primary_span(req_tf);
            int64_t ep = (int64_t)time(NULL);
            if (force || bt_chart_cache_span_needs_refresh(req_cur, req_span, ep, mult)) {
                fetch_and_cache_span(req_cur, req_span, raw, ch, cfg);
            } else {
                publish_active_chart(req_cur, req_tf, ch);
            }
        }

        /* 3. Background multi-resolution prefetch & TTL refresh:
         *    Priority order: active span -> SHORT (5 TFs!) -> MEDIUM (1M) -> LONG (1Y) -> LIVE (5m) */
        bt_state_get_settings(cfg);
        bt_chart_span_t active_sp = bt_chart_primary_span(cfg->chart_timeframe);
        bt_chart_span_t order[BT_CHART_SPAN_COUNT] = {
            active_sp,
            BT_CHART_SPAN_SHORT,
            BT_CHART_SPAN_MEDIUM,
            BT_CHART_SPAN_LONG
        };
        /* Append LIVE ultra-fine span if active_sp wasn't LIVE (dedup below) */
        int64_t t_pref0 = (just_connected || cur_changed) ? esp_timer_get_time() : 0;
        bool fetched_any = false;

        bt_chart_span_t all_spans[BT_CHART_SPAN_COUNT + 1] = {
            order[0], order[1], order[2], order[3], BT_CHART_SPAN_LIVE
        };
        bool visited[BT_CHART_SPAN_COUNT] = { false };

        for (int i = 0; i < BT_CHART_SPAN_COUNT + 1; i++) {
            bt_chart_span_t sp = all_spans[i];
            if (visited[sp]) continue;
            visited[sp] = true;

            /* Yield immediately if user tapped another timeframe mid-prefetch! */
            if (atomic_load(&s_demand_seq) != seen_seq) break;
            if (!bt_wifi_is_connected()) break;

            /* Keep LIVE 5m bundle optional unless on Live or idle prefetch already has SHORT/MED/LONG */
            int64_t ep = (int64_t)time(NULL);
            if (force || bt_chart_cache_span_needs_refresh(cfg->currency, sp, ep, mult)) {
                if (fetch_and_cache_span(cfg->currency, sp, raw, ch, cfg)) {
                    fetched_any = true;
                }
            }
        }

        if (t_pref0 > 0 && fetched_any) {
            ESP_LOGI(TAG, "Chart prefetch complete (cur=%d) in %lldms (all 7 timeframes cached!)",
                     (int)cfg->currency,
                     (long long)((esp_timer_get_time() - t_pref0) / 1000LL));
        }
    }
}

static void net_task(void *arg)
{
    (void)arg;
    bt_alert_init(&s_alert_state);

    bt_settings_t *cfg = heap_caps_calloc(1, sizeof(*cfg), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bt_state_t *snap = heap_caps_calloc(1, sizeof(*snap), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bt_mempool_data_t *mp = heap_caps_calloc(1, sizeof(*mp), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cfg || !snap || !mp) {
        ESP_LOGE(TAG, "OOM allocating net_task buffers");
        free(cfg); free(snap); free(mp);
        vTaskDelete(NULL);
        return;
    }

    uint32_t tick = 0;
    bool ota_checked_once = false;
    bool was_connected = false;
    uint32_t last_price_meta = 0, last_mp_fast = 0, last_mp_slow = 0, last_fng = 0, last_bitaxe = 0, last_node = 0, last_wifi = 0;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(250));
        /* Service async Wi-Fi scan / delayed connect / manual AP toggle responsively */
        bt_wifi_service_pending();

        static uint32_t sub = 0;
        if ((++sub & 3u) != 0) continue; /* rest runs at 1 Hz */
        tick++;

        bt_state_get_settings(cfg);
        bt_state_get(snap);

        if ((tick - last_wifi) >= 20) {
            last_wifi = tick;
            bt_wifi_watchdog_tick();
        }

        if (!bt_wifi_is_connected()) {
            was_connected = false;
            continue;
        }
        if (!was_connected) {
            was_connected = true;
            /* Verify DNS + gateway routing (auto-heals dead DHCP DNS or broken secondary gateway) */
            bt_wifi_ensure_internet();
            wake_chart_task(CHART_NOTIFY_WIFI);
            last_price_meta = 0; last_mp_fast = 0; last_mp_slow = 0; last_fng = 0;
        }

        bool on_bat = snap->sys.on_battery;
        bool force = atomic_exchange(&s_force_refresh, false);

        /* Full CoinGecko metadata (market cap, 24h vol) + mempool 7D delta every 120s.
         * Express 15s live spot price runs concurrently in bt_chart_task! */
        if (force || last_price_meta == 0 || (tick - last_price_meta) >= bt_power_poll_interval(cfg, on_bat, 120)) {
            last_price_meta = tick;
            bt_price_data_t pr = snap->price;
            if (bt_api_fetch_price(&pr)) {
                int64_t now_ep = (int64_t)time(NULL);
                bt_state_t *st = bt_state_lock();
                bool kraken_fresher = st->price.valid && (now_ep > 0) &&
                                      ((now_ep - st->price.updated_epoch) <= 20);
                for (int i = 0; i < BT_CUR_COUNT; i++) {
                    if (!kraken_fresher && pr.price[i] > 100.0) {
                        st->price.price[i] = pr.price[i];
                        st->price.change_24h_pct[i] = pr.change_24h_pct[i];
                    }
                    if (pr.change_7d_pct[i] != 0.0) st->price.change_7d_pct[i] = pr.change_7d_pct[i];
                    if (pr.market_cap[i] > 0.0)     st->price.market_cap[i] = pr.market_cap[i];
                    if (pr.volume_24h[i] > 0.0)     st->price.volume_24h[i] = pr.volume_24h[i];
                }
                if (!st->price.valid) {
                    st->price.valid = pr.valid;
                    st->price.updated_epoch = pr.updated_epoch;
                }
                bt_price_data_t merged = st->price;
                bt_state_unlock(true);
                if (!kraken_fresher) {
                    eval_price_alerts(cfg, &merged);
                }
            }
        }

        /* Own Bitcoin Node telemetry every 30s (when configured) */
        if (force || last_node == 0 || (tick - last_node) >= bt_power_poll_interval(cfg, on_bat, 30)) {
            last_node = tick;
            if (cfg->node_mode != BT_NODE_PUBLIC) {
                bt_own_node_data_t nd = { 0 };
                bt_api_fetch_own_node(cfg, &nd);
                bt_state_t *st = bt_state_lock();
                st->node = nd;
                bt_state_unlock(true);
            } else if (snap->node.active) {
                bt_state_t *st = bt_state_lock();
                memset(&st->node, 0, sizeof(st->node));
                bt_state_unlock(true);
            }
        }

        /* Fast mempool (blocks, projected blocks, fees) every 45s with optional public fallback */
        if (force || last_mp_fast == 0 || (tick - last_mp_fast) >= bt_power_poll_interval(cfg, on_bat, 45)) {
            last_mp_fast = tick;
            *mp = snap->mempool;
            const char *mp_url = (cfg->node_mode != BT_NODE_PUBLIC && cfg->mempool_url[0])
                                 ? cfg->mempool_url : BT_DEFAULT_MEMPOOL;
            bool ok_mp = bt_api_fetch_mempool_fast(mp_url, mp);
            if (!ok_mp && cfg->node_mode != BT_NODE_PUBLIC && cfg->node_fallback_public &&
                strcmp(mp_url, BT_DEFAULT_MEMPOOL) != 0) {
                ok_mp = bt_api_fetch_mempool_fast(BT_DEFAULT_MEMPOOL, mp);
            }
            if (ok_mp) {
                bool new_blk = (s_last_block_height > 0 && mp->tip_height > s_last_block_height);
                s_last_block_height = mp->tip_height;
                bt_state_t *st = bt_state_lock();
                st->mempool.tip_height = mp->tip_height;
                st->mempool.mined_count = mp->mined_count;
                memcpy(st->mempool.mined, mp->mined, sizeof(mp->mined));
                st->mempool.proj_count = mp->proj_count;
                memcpy(st->mempool.projected, mp->projected, sizeof(mp->projected));
                st->mempool.fees = mp->fees;
                st->mempool.circulating_btc = mp->circulating_btc;
                st->mempool.halving_blocks_left = mp->halving_blocks_left;
                st->mempool.halving_progress_pct = mp->halving_progress_pct;
                st->mempool.halving_days_left = mp->halving_days_left;
                memcpy(st->mempool.halving_est_date, mp->halving_est_date, sizeof(mp->halving_est_date));
                st->mempool.valid = mp->valid;
                st->mempool.updated_epoch = mp->updated_epoch;
                bt_state_unlock(true);
                if (new_blk) {
                    ESP_LOGI(TAG, "NEW BLOCK #%lu", (unsigned long)mp->tip_height);
                    bt_audio_play(BT_SOUND_NEW_BLOCK);
                    bt_event_t ev = { .type = BT_EVT_NEW_BLOCK, .data.block_height = mp->tip_height };
                    bt_state_emit(&ev);
                }
            }
        }

        /* Slow mempool (difficulty, hashrate 3M, pools) staggered every 300s */
        if (force || last_mp_slow == 0 || (tick - last_mp_slow) >= bt_power_poll_interval(cfg, on_bat, 300)) {
            last_mp_slow = tick;
            *mp = snap->mempool;
            const char *mp_url = (cfg->node_mode != BT_NODE_PUBLIC && cfg->mempool_url[0])
                                 ? cfg->mempool_url : BT_DEFAULT_MEMPOOL;
            bool ok_slow = bt_api_fetch_mempool_slow(mp_url, mp);
            if (!ok_slow && cfg->node_mode != BT_NODE_PUBLIC && cfg->node_fallback_public &&
                strcmp(mp_url, BT_DEFAULT_MEMPOOL) != 0) {
                ok_slow = bt_api_fetch_mempool_slow(BT_DEFAULT_MEMPOOL, mp);
            }
            if (ok_slow) {
                bt_state_t *st = bt_state_lock();
                st->mempool.difficulty = mp->difficulty;
                st->mempool.hashrate_ehs = mp->hashrate_ehs;
                st->mempool.hashrate_hist_count = mp->hashrate_hist_count;
                memcpy(st->mempool.hashrate_hist, mp->hashrate_hist, sizeof(mp->hashrate_hist));
                st->mempool.pool_count = mp->pool_count;
                memcpy(st->mempool.pools, mp->pools, sizeof(mp->pools));
                bt_state_unlock(true);
            }
        }

        /* Fear & Greed every 1800s */
        if (force || last_fng == 0 || (tick - last_fng) >= bt_power_poll_interval(cfg, on_bat, 1800)) {
            last_fng = tick;
            bt_fng_data_t fg = { 0 };
            if (bt_api_fetch_fng(&fg)) {
                bt_state_t *st = bt_state_lock();
                st->fng = fg;
                bt_state_unlock(true);
            }
        }

        /* Bitaxe miners every 15s */
        if (force || last_bitaxe == 0 || (tick - last_bitaxe) >= bt_power_poll_interval(cfg, on_bat, 15)) {
            last_bitaxe = tick;
            for (int i = 0; i < BT_MAX_MINERS; i++) {
                if (cfg->miners[i].host[0] == '\0') {
                    bt_state_t *st = bt_state_lock();
                    st->miners[i].configured = false;
                    st->miners[i].online = false;
                    bt_state_unlock(false);
                    continue;
                }
                bt_bitaxe_info_t mi = { 0 };
                bool ok = bt_api_fetch_bitaxe(cfg->miners[i].host, &mi);
                bt_state_t *st = bt_state_lock();
                bool prev_warn = st->miners[i].overheat_warn;
                st->miners[i] = mi;
                bt_state_unlock(true);
                if (ok && mi.overheat_warn && !prev_warn) {
                    bt_audio_play(BT_SOUND_BITAXE_WARN);
                    bt_event_t ev = { .type = BT_EVT_BITAXE_WARN, .data.miner_index = (uint8_t)i };
                    bt_state_emit(&ev);
                }
            }
        }

        /* OTA check once at startup and when requested */
        if (!ota_checked_once || atomic_exchange(&s_force_ota, false)) {
            ota_checked_once = true;
            bt_ota_status_t ota = { 0 };
            if (bt_api_check_ota(&ota)) {
                bt_state_t *st = bt_state_lock();
                st->ota = ota;
                bt_state_unlock(true);
            }
        }
    }
}

bool bt_net_service_start(void)
{
    bt_chart_cache_init();
    bt_settings_t cfg;
    bt_state_get_settings(&cfg);
    atomic_store(&s_last_known_cur, (int)cfg.currency);
    bt_state_subscribe(on_net_settings_event, NULL);

    /* Dedicated high-priority Express Chart/Price task (priority 4 > bt_net priority 3, 12 KB PSRAM stack) */
    if (xTaskCreatePinnedToCoreWithCaps(chart_task, "bt_chart", 12288, NULL, 4, &s_chart_task, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        xTaskCreatePinnedToCore(chart_task, "bt_chart", 10240, NULL, 4, &s_chart_task, 0);
    }

    if (xTaskCreatePinnedToCoreWithCaps(net_task, "bt_net", 16384, NULL, 3, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        xTaskCreatePinnedToCore(net_task, "bt_net", 10240, NULL, 3, NULL, 0);
    }
    return true;
}

bool bt_net_service_select_chart(bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *instant_out)
{
    if ((unsigned)tf >= BT_TF_COUNT || (unsigned)cur >= BT_CUR_COUNT || !instant_out) return false;

    bt_state_t *st = bt_state_lock();
    double live_p = st->price.valid ? st->price.price[cur] : 0.0;
    int64_t now_ep = current_epoch_or_state(st);
    bool on_bat = st->sys.on_battery;
    bt_state_unlock(false);

    bool hit = bt_chart_cache_get(cur, tf, live_p, now_ep, instant_out);

    bt_settings_t cfg;
    bt_state_get_settings(&cfg);
    uint32_t mult = (cfg.battery_mode && on_bat && cfg.polling_multiplier > 1)
                    ? (uint32_t)cfg.polling_multiplier : 1u;

    if (!hit || !bt_chart_cache_is_fresh(cur, tf, now_ep, mult)) {
        atomic_store(&s_demand_tf, (int)tf);
        atomic_store(&s_demand_cur, (int)cur);
        atomic_fetch_add(&s_demand_seq, 1u);
        wake_chart_task(CHART_NOTIFY_DEMAND);
    }
    return hit;
}

void bt_net_service_request_chart(bt_timeframe_t tf)
{
    bt_settings_t cfg;
    bt_state_get_settings(&cfg);
    bt_chart_data_t tmp;
    if (bt_net_service_select_chart(tf, cfg.currency, &tmp)) {
        bt_state_t *st = bt_state_lock();
        st->chart = tmp;
        bt_state_unlock(true);
    }
}

void bt_net_service_request_ota(void) { atomic_store(&s_force_ota, true); }
void bt_net_service_request_refresh(void)
{
    atomic_store(&s_force_refresh, true);
    wake_chart_task(CHART_NOTIFY_FORCE);
}

#else /* Host implementation backed directly by bt_chart_cache */

bool bt_net_service_start(void)
{
    bt_chart_cache_init();
    return true;
}

bool bt_net_service_select_chart(bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *instant_out)
{
    if ((unsigned)tf >= BT_TF_COUNT || (unsigned)cur >= BT_CUR_COUNT || !instant_out) return false;
    bt_state_t *st = bt_state_lock();
    double live_p = st->price.valid ? st->price.price[cur] : 0.0;
    int64_t now_ep = current_epoch_or_state(st);
    bt_state_unlock(false);
    return bt_chart_cache_get(cur, tf, live_p, now_ep, instant_out);
}

void bt_net_service_request_chart(bt_timeframe_t tf)
{
    bt_settings_t cfg;
    bt_state_get_settings(&cfg);
    bt_chart_data_t tmp;
    if (bt_net_service_select_chart(tf, cfg.currency, &tmp)) {
        bt_state_t *st = bt_state_lock();
        st->chart = tmp;
        bt_state_unlock(true);
    }
}

void bt_net_service_request_ota(void) {}
void bt_net_service_request_refresh(void) {}

#endif
