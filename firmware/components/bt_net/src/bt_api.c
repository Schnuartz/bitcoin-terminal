#include "bt_api.h"
#include "bt_parsers.h"
#include "bt_settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_sntp.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include <sys/time.h>

static const char *TAG = "bt_api";
static SemaphoreHandle_t s_ka_mtx = NULL;
static esp_http_client_handle_t s_kraken_client = NULL;

static void ka_lock(void)
{
    if (!s_ka_mtx) s_ka_mtx = xSemaphoreCreateMutex();
    if (s_ka_mtx) xSemaphoreTake(s_ka_mtx, portMAX_DELAY);
}

static void ka_unlock(void)
{
    if (s_ka_mtx) xSemaphoreGive(s_ka_mtx);
}

static void seed_clock_if_unsynced(int64_t server_epoch)
{
    if (server_epoch < 1700000000LL) return;
    if (time(NULL) < 1700000000LL) {
        struct timeval tv = { .tv_sec = (time_t)server_epoch, .tv_usec = 0 };
        settimeofday(&tv, NULL);
        ESP_LOGI(TAG, "Clock seeded from API epoch=%lld (awaiting SNTP fine-sync)", (long long)server_epoch);
    }
}

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    esp_http_client_handle_t client;
} http_buf_t;

static esp_err_t http_evt(esp_http_client_event_t *e)
{
    http_buf_t *b = (http_buf_t *)e->user_data;
    if (e->event_id == HTTP_EVENT_REDIRECT && b) {
        b->len = 0;
        if (b->buf) b->buf[0] = '\0';
        return ESP_OK;
    }
    if (e->event_id == HTTP_EVENT_ON_DATA && b && e->data && e->data_len > 0) {
        /* Stop buffering immediately on HTTP error responses (>= 300) */
        int status = b->client ? esp_http_client_get_status_code(b->client) : 200;
        if (status >= 300) return ESP_FAIL;

        size_t need = b->len + (size_t)e->data_len + 1;
        if (need > b->cap) {
            size_t ncap = b->cap ? b->cap * 2 : 4096;
            while (ncap < need) ncap *= 2;
            if (ncap > 524288) return ESP_FAIL;
            char *nb = heap_caps_realloc(b->buf, ncap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!nb) nb = realloc(b->buf, ncap);
            if (!nb) return ESP_FAIL;
            b->buf = nb;
            b->cap = ncap;
        }
        memcpy(b->buf + b->len, e->data, (size_t)e->data_len);
        b->len += (size_t)e->data_len;
        b->buf[b->len] = '\0';
    }
    return ESP_OK;
}

static char *http_get_json(const char *url, int timeout_ms)
{
    if (!bt_validate_url(url)) {
        ESP_LOGW(TAG, "Rejected invalid URL: %s", url ? url : "(null)");
        return NULL;
    }
    bool is_https = (strncmp(url, "https://", 8) == 0);
    http_buf_t b = { 0 };
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = timeout_ms,
        .event_handler = http_evt,
        .user_data = &b,
        .crt_bundle_attach = is_https ? esp_crt_bundle_attach : NULL,
        .user_agent = "BitcoinTerminal/" BT_FW_VERSION,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
        .keep_alive_enable = true,
        .keep_alive_idle = 15,
        .keep_alive_interval = 5,
        .keep_alive_count = 3,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;
    b.client = c;
    esp_err_t err = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    if (err != ESP_OK || status < 200 || status >= 300 || !b.buf) {
        ESP_LOGW(TAG, "GET %s failed (err=%s status=%d)", url, esp_err_to_name(err), status);
        free(b.buf);
        return NULL;
    }
    return b.buf;
}

static http_buf_t s_kraken_buf = { 0 };

void bt_api_reset_keepalive(void)
{
    ka_lock();
    if (s_kraken_client) {
        esp_http_client_cleanup(s_kraken_client);
        s_kraken_client = NULL;
    }
    ka_unlock();
}

/* Persistent TLS keep-alive GET for api.kraken.com (saves ~300ms TLS handshake per bundle!) */
static char *http_get_json_kraken(const char *url, int timeout_ms)
{
    if (!bt_validate_url(url)) return NULL;
    ka_lock();
    char *result = NULL;
    for (int attempt = 0; attempt < 2; attempt++) {
        memset(&s_kraken_buf, 0, sizeof(s_kraken_buf));
        if (!s_kraken_client) {
            esp_http_client_config_t cfg = {
                .url = url,
                .timeout_ms = timeout_ms,
                .event_handler = http_evt,
                .user_data = &s_kraken_buf,
                .crt_bundle_attach = esp_crt_bundle_attach,
                .user_agent = "BitcoinTerminal/" BT_FW_VERSION,
                .buffer_size = 4096,
                .buffer_size_tx = 2048,
                .keep_alive_enable = true,
                .keep_alive_idle = 15,
                .keep_alive_interval = 5,
                .keep_alive_count = 3,
            };
            s_kraken_client = esp_http_client_init(&cfg);
            if (!s_kraken_client) break;
        } else {
            esp_http_client_set_url(s_kraken_client, url);
            esp_http_client_set_timeout_ms(s_kraken_client, timeout_ms);
        }
        s_kraken_buf.client = s_kraken_client;
        esp_err_t err = esp_http_client_perform(s_kraken_client);
        int status = esp_http_client_get_status_code(s_kraken_client);
        if (err == ESP_OK && status >= 200 && status < 300 && s_kraken_buf.buf) {
            result = s_kraken_buf.buf;
            s_kraken_buf.buf = NULL;
            break;
        }
        /* Tear down broken/idle-closed socket and retry once cleanly */
        free(s_kraken_buf.buf);
        s_kraken_buf.buf = NULL;
        esp_http_client_cleanup(s_kraken_client);
        s_kraken_client = NULL;
        if (attempt == 1 || (status >= 400 && status < 500)) {
            ESP_LOGW(TAG, "Kraken GET %s failed (err=%s status=%d)", url, esp_err_to_name(err), status);
            break;
        }
    }
    ka_unlock();
    return result;
}

static char *http_post_rpc(const char *url, const char *user, const char *pass,
                           const char *method, int timeout_ms)
{
    if (!bt_validate_url(url) || !method) return NULL;
    bool is_https = (strncmp(url, "https://", 8) == 0);
    http_buf_t b = { 0 };
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = timeout_ms,
        .event_handler = http_evt,
        .user_data = &b,
        .crt_bundle_attach = is_https ? esp_crt_bundle_attach : NULL,
        .auth_type = (user && user[0]) ? HTTP_AUTH_TYPE_BASIC : HTTP_AUTH_TYPE_NONE,
        .username = (user && user[0]) ? user : NULL,
        .password = (pass && pass[0]) ? pass : NULL,
        .user_agent = "BitcoinTerminal/" BT_FW_VERSION,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;
    b.client = c;
    char body[128];
    snprintf(body, sizeof(body),
             "{\"jsonrpc\":\"1.0\",\"id\":\"bt\",\"method\":\"%s\",\"params\":[]}", method);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_post_field(c, body, (int)strlen(body));
    esp_err_t err = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    if (err != ESP_OK || status < 200 || status >= 300 || !b.buf) {
        ESP_LOGW(TAG, "RPC %s failed (err=%s status=%d)", method, esp_err_to_name(err), status);
        free(b.buf);
        return NULL;
    }
    return b.buf;
}

void bt_sntp_set_tz(const char *tz_posix)
{
    if (tz_posix && tz_posix[0]) {
        setenv("TZ", tz_posix, 1);
        tzset();
    }
}

void bt_sntp_init(const char *tz_posix)
{
    bt_sntp_set_tz(tz_posix);
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.cloudflare.com");
    esp_sntp_init();
}

bool bt_api_fetch_price(bt_price_data_t *out)
{
    if (!out) return false;
    bool ok = false;
    const char *src = "none";

    /* 1. Primary: CoinGecko (gives EUR/USD/CHF + 24h % + market cap + 24h vol) */
    char *body = http_get_json(
        "https://api.coingecko.com/api/v3/simple/price?ids=bitcoin"
        "&vs_currencies=eur,usd,chf&include_24hr_change=true"
        "&include_market_cap=true&include_24hr_vol=true", 10000);
    if (body) {
        ok = bt_parse_coingecko_price(body, out);
        free(body);
        if (ok) src = "coingecko";
    }

    /* 2. Fallback 1: Kraken public Ticker (no rate limits, gives exact EUR/USD/CHF + 24h %) */
    if (!ok) {
        body = http_get_json("https://api.kraken.com/0/public/Ticker?pair=XBTEUR,XBTUSD,XBTCHF", 9000);
        if (body) {
            ok = bt_parse_kraken_ticker(body, out);
            free(body);
            if (ok) src = "kraken";
        }
    }

    /* 3. Fallback 2: mempool.space /api/v1/prices (also seeds clock if NTP hasn't synced yet!) */
    if (!ok || time(NULL) < 1700000000LL) {
        body = http_get_json("https://mempool.space/api/v1/prices", 8000);
        if (body) {
            bt_price_data_t mp_p = *out;
            if (bt_parse_mempool_prices(body, &mp_p)) {
                seed_clock_if_unsynced(mp_p.updated_epoch);
                if (!ok) {
                    *out = mp_p;
                    ok = true;
                    src = "mempool";
                }
            }
            free(body);
        }
    }

    /* 4. Compute exact 7D % change (cached 30 min) via 220-byte mempool.space historical-price */
    static int64_t s_last_7d_fetch = 0;
    int64_t now_ep = (int64_t)time(NULL);
    if (ok && now_ep > 1700000000LL &&
        (s_last_7d_fetch == 0 || (now_ep - s_last_7d_fetch) >= 1800)) {
        char hurl[128];
        snprintf(hurl, sizeof(hurl), "https://mempool.space/api/v1/historical-price?timestamp=%lld",
                 (long long)(now_ep - 604800LL));
        body = http_get_json(hurl, 8000);
        if (body) {
            if (bt_parse_mempool_hist_7d(body, out)) {
                s_last_7d_fetch = now_ep;
            }
            free(body);
        }
    }

    if (ok) {
        out->updated_epoch = (int64_t)time(NULL);
        ESP_LOGI(TAG, "Price OK (%s): EUR=%.0f USD=%.0f CHF=%.0f | 24h=%+.1f%% 7d=%+.1f%%",
                 src, out->price[BT_CUR_EUR], out->price[BT_CUR_USD], out->price[BT_CUR_CHF],
                 out->change_24h_pct[BT_CUR_EUR], out->change_7d_pct[BT_CUR_EUR]);
    }
    return ok;
}

bool bt_api_fetch_price_fast(bt_price_data_t *out)
{
    if (!out) return false;
    int64_t t0 = esp_timer_get_time();
    bool ok = false;
    const char *src = "none";

    /* 1. Primary: Kraken Ticker (~875 B, zero 429 rate-limits, persistent TLS keep-alive!) */
    char *body = http_get_json_kraken(
        "https://api.kraken.com/0/public/Ticker?pair=XBTEUR,XBTUSD,XBTCHF", 5000);
    if (body) {
        int64_t tp0 = esp_timer_get_time();
        ok = bt_parse_kraken_ticker(body, out);
        int64_t parse_us = esp_timer_get_time() - tp0;
        free(body);
        if (ok) {
            src = "kraken";
            ESP_LOGI(TAG, "Fast price OK (%s): EUR=%.0f USD=%.0f CHF=%.0f | 24h=%+.1f%% (%lldms, parse=%lldus)",
                     src, out->price[BT_CUR_EUR], out->price[BT_CUR_USD], out->price[BT_CUR_CHF],
                     out->change_24h_pct[BT_CUR_EUR],
                     (long long)((esp_timer_get_time() - t0) / 1000LL),
                     (long long)parse_us);
        }
    }

    /* 2. Fallback 1: mempool.space /api/v1/prices (also seeds clock if unsynced) */
    if (!ok) {
        body = http_get_json("https://mempool.space/api/v1/prices", 5000);
        if (body) {
            bt_price_data_t mp_p = *out;
            if (bt_parse_mempool_prices(body, &mp_p)) {
                seed_clock_if_unsynced(mp_p.updated_epoch);
                *out = mp_p;
                ok = true;
                src = "mempool";
            }
            free(body);
        }
    }

    /* 3. Fallback 2: CoinGecko simple/price */
    if (!ok) {
        body = http_get_json(
            "https://api.coingecko.com/api/v3/simple/price?ids=bitcoin"
            "&vs_currencies=eur,usd,chf&include_24hr_change=true", 6000);
        if (body) {
            ok = bt_parse_coingecko_price(body, out);
            free(body);
            if (ok) src = "coingecko";
        }
    }

    if (ok) {
        out->updated_epoch = (int64_t)time(NULL);
        if (strcmp(src, "kraken") != 0) {
            ESP_LOGI(TAG, "Fast price OK (%s): EUR=%.0f USD=%.0f CHF=%.0f (%lldms)",
                     src, out->price[BT_CUR_EUR], out->price[BT_CUR_USD], out->price[BT_CUR_CHF],
                     (long long)((esp_timer_get_time() - t0) / 1000LL));
        }
    }
    return ok;
}

bool bt_api_fetch_chart_bundle(bt_currency_t cur, bt_chart_span_t span,
                               bt_raw_candle_t *out, uint16_t max_out, uint16_t *out_count)
{
    if (!out || max_out < 2 || !out_count) return false;
    *out_count = 0;

    int k_interval = 15;
    const char *cg_days = "7";
    switch (span) {
        case BT_CHART_SPAN_LIVE:   k_interval = 5;    cg_days = "1";   break;
        case BT_CHART_SPAN_SHORT:  k_interval = 15;   cg_days = "7";   break;
        case BT_CHART_SPAN_MEDIUM: k_interval = 240;  cg_days = "30";  break;
        case BT_CHART_SPAN_LONG:   k_interval = 1440; cg_days = "365"; break;
        default:                   k_interval = 15;   cg_days = "7";   break;
    }

    const char *kpair = (cur == BT_CUR_USD) ? "XBTUSD" : (cur == BT_CUR_CHF ? "XBTCHF" : "XBTEUR");
    const char *vs    = (cur == BT_CUR_USD) ? "usd"    : (cur == BT_CUR_CHF ? "chf"    : "eur");
    char url[220];
    int64_t t0 = esp_timer_get_time();
    int64_t parse_us = 0;
    uint16_t cnt = 0;
    const char *src = "none";

    /* 1. Primary: Kraken OHLC FIRST (no 429 limits, compact ~50KB, 15m populates 5 timeframes!) */
    snprintf(url, sizeof(url), "https://api.kraken.com/0/public/OHLC?pair=%s&interval=%d",
             kpair, k_interval);
    char *body = http_get_json_kraken(url, 6000);
    if (body) {
        int64_t tp0 = esp_timer_get_time();
        cnt = bt_parse_kraken_ohlc_raw(body, out, max_out);
        parse_us = esp_timer_get_time() - tp0;
        free(body);
        if (cnt >= 2) src = "kraken";
    }

    /* 2. Fallback: CoinGecko market_chart */
    if (cnt < 2) {
        snprintf(url, sizeof(url),
                 "https://api.coingecko.com/api/v3/coins/bitcoin/market_chart?vs_currency=%s&days=%s",
                 vs, cg_days);
        body = http_get_json(url, 6000);
        if (body) {
            int64_t tp0 = esp_timer_get_time();
            cnt = bt_parse_coingecko_chart_raw(body, out, max_out);
            parse_us = esp_timer_get_time() - tp0;
            free(body);
            if (cnt >= 2) src = "coingecko";
        }
    }

    if (cnt >= 2) {
        *out_count = cnt;
        seed_clock_if_unsynced((int64_t)out[cnt - 1].ts);
        ESP_LOGI(TAG, "Chart bundle OK (%s cur=%s span=%d): %u candles in %lldms (parse=%lldus)",
                 src, vs, (int)span, (unsigned)cnt,
                 (long long)((esp_timer_get_time() - t0) / 1000LL),
                 (long long)parse_us);
        return true;
    }
    return false;
}

bool bt_api_fetch_chart(bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out)
{
    if (!out) return false;
    const char *days = "1";
    int k_interval = 15;
    switch (tf) {
        case BT_TF_LIVE: days = "1";   k_interval = 5;    break;
        case BT_TF_24H:  days = "1";   k_interval = 15;   break;
        case BT_TF_3D:   days = "3";   k_interval = 15;   break;
        case BT_TF_5D:   days = "5";   k_interval = 15;   break;
        case BT_TF_1W:   days = "7";   k_interval = 15;   break;
        case BT_TF_1M:   days = "30";  k_interval = 240;  break;
        case BT_TF_1Y:   days = "365"; k_interval = 1440; break;
        default:         days = "1";   k_interval = 15;   break;
    }
    const char *vs    = (cur == BT_CUR_USD) ? "usd"    : (cur == BT_CUR_CHF ? "chf"    : "eur");
    const char *kpair = (cur == BT_CUR_USD) ? "XBTUSD" : (cur == BT_CUR_CHF ? "XBTCHF" : "XBTEUR");
    char url[220];
    bool ok = false;

    /* 1. Primary: Kraken OHLC (zero 429, persistent TLS keep-alive, zero-alloc parser) */
    snprintf(url, sizeof(url), "https://api.kraken.com/0/public/OHLC?pair=%s&interval=%d",
             kpair, k_interval);
    char *body = http_get_json_kraken(url, 6000);
    if (body) {
        ok = bt_parse_kraken_ohlc(body, tf, cur, out);
        free(body);
    }

    /* 2. Fallback: CoinGecko market_chart */
    if (!ok) {
        snprintf(url, sizeof(url),
                 "https://api.coingecko.com/api/v3/coins/bitcoin/market_chart?vs_currency=%s&days=%s",
                 vs, days);
        body = http_get_json(url, 6000);
        if (body) {
            ok = bt_parse_coingecko_chart(body, tf, cur, out);
            free(body);
        }
    }
    if (ok) {
        ESP_LOGI(TAG, "Chart OK (tf=%d cur=%s): %d pts delta=%+.2f%%", (int)tf, vs, out->count, out->delta_pct);
    }
    return ok;
}

bool bt_api_fetch_mempool_fast(const char *base_url, bt_mempool_data_t *out)
{
    if (!out) return false;
    const char *base = (base_url && bt_validate_url(base_url)) ? base_url : BT_DEFAULT_MEMPOOL;
    char url[220];
    bool any = false;

    snprintf(url, sizeof(url), "%s/api/v1/blocks", base);
    char *b = http_get_json(url, 8000);
    if (b) {
        if (bt_parse_mempool_blocks(b, out)) {
            any = true;
            if (out->mined_count > 0) seed_clock_if_unsynced(out->mined[0].timestamp);
        }
        free(b);
    }

    snprintf(url, sizeof(url), "%s/api/v1/fees/mempool-blocks", base);
    b = http_get_json(url, 8000);
    if (b) { any |= bt_parse_mempool_projected(b, out); free(b); }

    snprintf(url, sizeof(url), "%s/api/v1/fees/recommended", base);
    b = http_get_json(url, 6000);
    if (b) { any |= bt_parse_mempool_fees(b, &out->fees); free(b); }

    if (out->tip_height > 0) {
        bt_compute_halving_stats(out->tip_height, (int64_t)time(NULL), out);
    }
    if (any) {
        out->updated_epoch = (int64_t)time(NULL);
        ESP_LOGI(TAG, "Mempool fast OK: tip=#%lu proj=%u mined=%u fee=%.1f sat/vB",
                 (unsigned long)out->tip_height, (unsigned)out->proj_count,
                 (unsigned)out->mined_count, out->fees.fastest_fee);
    }
    return any;
}

bool bt_api_fetch_mempool_slow(const char *base_url, bt_mempool_data_t *out)
{
    if (!out) return false;
    const char *base = (base_url && bt_validate_url(base_url)) ? base_url : BT_DEFAULT_MEMPOOL;
    char url[220];
    bool any = false;

    snprintf(url, sizeof(url), "%s/api/v1/difficulty-adjustment", base);
    char *b = http_get_json(url, 8000);
    if (b) { any |= bt_parse_difficulty_adj(b, &out->difficulty); free(b); }

    snprintf(url, sizeof(url), "%s/api/v1/mining/hashrate/3m", base);
    b = http_get_json(url, 10000);
    if (b) { any |= bt_parse_hashrate_3m(b, out); free(b); }

    snprintf(url, sizeof(url), "%s/api/v1/mining/pools/1w", base);
    b = http_get_json(url, 10000);
    if (b) { any |= bt_parse_mining_pools(b, out); free(b); }

    if (any) {
        ESP_LOGI(TAG, "Mempool slow OK: diff=%+.2f%% hr=%.1f EH/s pools=%u",
                 out->difficulty.change_pct, out->hashrate_ehs, (unsigned)out->pool_count);
    }
    return any;
}

bool bt_api_fetch_fng(bt_fng_data_t *out)
{
    if (!out) return false;
    char *b = http_get_json("https://api.alternative.me/fng/?limit=31", 10000);
    if (!b) return false;
    bool ok = bt_parse_fear_greed(b, out);
    free(b);
    if (ok) {
        out->updated_epoch = (int64_t)time(NULL);
        ESP_LOGI(TAG, "Fear&Greed OK: %d (%s)", out->score, out->label);
    }
    return ok;
}

bool bt_api_fetch_bitaxe(const char *host, bt_bitaxe_info_t *out)
{
    if (!host || !host[0] || !out) return false;
    if (!bt_validate_host(host)) {
        out->configured = true;
        out->online = false;
        return false;
    }
    char url[160];
    snprintf(url, sizeof(url), "http://%s/api/system/info", host);
    char *b = http_get_json(url, 3500);
    if (!b) {
        out->configured = true;
        out->online = false;
        snprintf(out->ip, sizeof(out->ip), "%s", host);
        return false;
    }
    bool ok = bt_parse_bitaxe_info(b, host, out);
    free(b);
    return ok;
}

bool bt_api_fetch_own_node(const bt_settings_t *cfg, bt_own_node_data_t *out)
{
    if (!cfg || !out) return false;
    memset(out, 0, sizeof(*out));
    if (cfg->node_mode == BT_NODE_PUBLIC) return false;

    out->active = true;
    bool ok = false;

    if (cfg->node_mode == BT_NODE_BITCOIN_RPC && cfg->node_rpc_url[0] != '\0') {
        snprintf(out->source_label, sizeof(out->source_label), "Bitcoin Core RPC");
        char *b = http_post_rpc(cfg->node_rpc_url, cfg->node_rpc_user, cfg->node_rpc_pass,
                                "getblockchaininfo", 5000);
        if (b) { ok |= bt_parse_rpc_blockchain_info(b, out); free(b); }
        b = http_post_rpc(cfg->node_rpc_url, cfg->node_rpc_user, cfg->node_rpc_pass,
                          "getnetworkinfo", 5000);
        if (b) { bt_parse_rpc_network_info(b, out); free(b); }
        b = http_post_rpc(cfg->node_rpc_url, cfg->node_rpc_user, cfg->node_rpc_pass,
                          "getmempoolinfo", 5000);
        if (b) { bt_parse_rpc_mempool_info(b, out); free(b); }
    } else if (cfg->node_mode == BT_NODE_MEMPOOL_LOCAL) {
        if (strstr(cfg->mempool_url, "umbrel")) snprintf(out->source_label, sizeof(out->source_label), "Umbrel");
        else if (strstr(cfg->mempool_url, "start")) snprintf(out->source_label, sizeof(out->source_label), "Start9");
        else if (strstr(cfg->mempool_url, "blitz")) snprintf(out->source_label, sizeof(out->source_label), "RaspiBlitz");
        else snprintf(out->source_label, sizeof(out->source_label), "Local Mempool");

        char url[200];
        snprintf(url, sizeof(url), "%s/api/blocks/tip/height", cfg->mempool_url);
        char *b = http_get_json(url, 4000);
        if (b) {
            uint32_t h = (uint32_t)strtoul(b, NULL, 10);
            if (h > 0) {
                out->blocks = h;
                out->headers = h;
                out->sync_pct = 100.0f;
                snprintf(out->chain, sizeof(out->chain), "main");
                ok = true;
            }
            free(b);
        }
    }

    out->reachable = ok;
    return ok;
}

bool bt_api_check_ota(bt_ota_status_t *out)
{
    if (!out) return false;
    char *b = http_get_json(BT_OTA_REPO_API, 10000);
    if (!b) return false;
    bool ok = bt_parse_github_release(b, BT_FW_VERSION, out);
    free(b);
    if (ok) out->checked_epoch = (int64_t)time(NULL);
    return ok;
}

#else /* Host stubs */

void bt_sntp_set_tz(const char *tz) { (void)tz; }
void bt_sntp_init(const char *tz) { (void)tz; }
void bt_api_reset_keepalive(void) {}
bool bt_api_fetch_price(bt_price_data_t *o) { (void)o; return false; }
bool bt_api_fetch_price_fast(bt_price_data_t *o) { (void)o; return false; }
bool bt_api_fetch_chart_bundle(bt_currency_t c, bt_chart_span_t s, bt_raw_candle_t *o, uint16_t m, uint16_t *cnt) { (void)c; (void)s; (void)o; (void)m; if (cnt) *cnt = 0; return false; }
bool bt_api_fetch_chart(bt_timeframe_t tf, bt_currency_t c, bt_chart_data_t *o) { (void)tf; (void)c; (void)o; return false; }
bool bt_api_fetch_mempool_fast(const char *u, bt_mempool_data_t *o) { (void)u; (void)o; return false; }
bool bt_api_fetch_mempool_slow(const char *u, bt_mempool_data_t *o) { (void)u; (void)o; return false; }
bool bt_api_fetch_fng(bt_fng_data_t *o) { (void)o; return false; }
bool bt_api_fetch_bitaxe(const char *h, bt_bitaxe_info_t *o) { (void)h; (void)o; return false; }
bool bt_api_fetch_own_node(const bt_settings_t *c, bt_own_node_data_t *o) { (void)c; (void)o; return false; }
bool bt_api_check_ota(bt_ota_status_t *o) { (void)o; return false; }

#endif
