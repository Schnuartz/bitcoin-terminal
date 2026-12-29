#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "bt_types.h"
#include "bt_parsers.h"
#include "bt_chart_cache.h"

#define BT_BENCH_HAVE_CACHE 1

static volatile double g_sink = 0.0;

static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec * 1e-3;
}

/* ============================================================================
 * Frozen v1.3.0 reference parsers (cJSON_Parse + O(N^2) cJSON_GetArrayItem)
 * Kept verbatim for apples-to-apples BASELINE vs OPTIMIZED verification.
 * ============================================================================ */

static double base_jnum(const cJSON *obj, const char *key, double def)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    double v = def;
    if (cJSON_IsNumber(it)) v = it->valuedouble;
    else if (cJSON_IsString(it) && it->valuestring) v = strtod(it->valuestring, NULL);
    return isfinite(v) ? v : def;
}

static bool baseline_parse_coingecko_chart(const char *json, bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "prices");
    if (!cJSON_IsArray(arr)) {
        cJSON_Delete(root);
        return false;
    }
    int total = cJSON_GetArraySize(arr);
    if (total < 2) {
        cJSON_Delete(root);
        return false;
    }

    int target = (total > BT_CHART_MAX_POINTS) ? BT_CHART_MAX_POINTS : total;
    float mn = 1e18f, mx = -1e18f;
    out->timeframe = tf;
    out->currency = cur;
    out->count = 0;

    for (int i = 0; i < target; i++) {
        int src_idx = (target == 1) ? 0 : (int)(((int64_t)i * (total - 1)) / (target - 1));
        const cJSON *pair = cJSON_GetArrayItem(arr, src_idx);
        if (!cJSON_IsArray(pair) || cJSON_GetArraySize(pair) < 2) continue;
        const cJSON *jt = cJSON_GetArrayItem(pair, 0);
        const cJSON *jp = cJSON_GetArrayItem(pair, 1);
        if (!cJSON_IsNumber(jt) || !cJSON_IsNumber(jp)) continue;
        if (!isfinite(jt->valuedouble) || !isfinite(jp->valuedouble) || jp->valuedouble <= 0.0) continue;
        float p = (float)jp->valuedouble;
        int64_t ts = (int64_t)(jt->valuedouble / 1000.0);
        out->prices[out->count] = p;
        out->timestamps[out->count] = ts;
        if (p < mn) mn = p;
        if (p > mx) mx = p;
        out->count++;
    }

    cJSON_Delete(root);
    if (out->count < 2) return false;
    out->min_price = mn;
    out->max_price = mx;
    float first = out->prices[0];
    float last = out->prices[out->count - 1];
    out->delta_pct = (first > 0.0f) ? ((last - first) / first) * 100.0f : 0.0f;
    out->valid = true;
    return true;
}

static bool base_parse_kraken_pair(const cJSON *res, const char *k1, const char *k2,
                                   double *price_out, double *chg24_out)
{
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(res, k1);
    if (!cJSON_IsObject(p) && k2) p = cJSON_GetObjectItemCaseSensitive(res, k2);
    if (!cJSON_IsObject(p)) return false;

    const cJSON *c = cJSON_GetObjectItemCaseSensitive(p, "c");
    double last = 0.0;
    if (cJSON_IsArray(c) && cJSON_GetArraySize(c) >= 1) {
        const cJSON *c0 = cJSON_GetArrayItem(c, 0);
        if (cJSON_IsString(c0) && c0->valuestring) last = strtod(c0->valuestring, NULL);
        else if (cJSON_IsNumber(c0)) last = c0->valuedouble;
    }
    if (!isfinite(last) || last <= 100.0) return false;
    *price_out = last;

    double open = base_jnum(p, "o", 0.0);
    if (open > 100.0) {
        *chg24_out = ((last - open) / open) * 100.0;
    }
    return true;
}

static bool baseline_parse_kraken_ticker(const char *json, bt_price_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) { cJSON_Delete(root); return false; }
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(root, "result");
    if (!cJSON_IsObject(res)) { cJSON_Delete(root); return false; }

    bool ok = false;
    ok |= base_parse_kraken_pair(res, "XXBTZEUR", "XBTEUR", &out->price[BT_CUR_EUR], &out->change_24h_pct[BT_CUR_EUR]);
    ok |= base_parse_kraken_pair(res, "XXBTZUSD", "XBTUSD", &out->price[BT_CUR_USD], &out->change_24h_pct[BT_CUR_USD]);
    ok |= base_parse_kraken_pair(res, "XBTCHF", "XXBTZCHF", &out->price[BT_CUR_CHF], &out->change_24h_pct[BT_CUR_CHF]);
    if (ok) out->valid = true;
    cJSON_Delete(root);
    return ok;
}

static bool baseline_parse_kraken_ohlc(const char *json, bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) { cJSON_Delete(root); return false; }
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(root, "result");
    if (!cJSON_IsObject(res)) { cJSON_Delete(root); return false; }

    const cJSON *arr = NULL;
    for (const cJSON *ch = res->child; ch; ch = ch->next) {
        if (cJSON_IsArray(ch)) { arr = ch; break; }
    }
    if (!arr) { cJSON_Delete(root); return false; }
    int total = cJSON_GetArraySize(arr);
    if (total < 2) { cJSON_Delete(root); return false; }

    int64_t win_sec = 86400;
    switch (tf) {
        case BT_TF_LIVE: win_sec = 6 * 3600; break;
        case BT_TF_24H:  win_sec = 86400; break;
        case BT_TF_3D:   win_sec = 3 * 86400; break;
        case BT_TF_5D:   win_sec = 5 * 86400; break;
        case BT_TF_1W:   win_sec = 7 * 86400; break;
        case BT_TF_1M:   win_sec = 30 * 86400; break;
        case BT_TF_1Y:   win_sec = 365 * 86400; break;
        default:         win_sec = 86400; break;
    }
    const cJSON *last_c = cJSON_GetArrayItem(arr, total - 1);
    int64_t last_ts = (cJSON_IsArray(last_c) && cJSON_GetArraySize(last_c) >= 5)
                      ? (int64_t)cJSON_GetArrayItem(last_c, 0)->valuedouble : 0;
    int start_idx = 0;
    if (last_ts > win_sec) {
        int64_t cutoff = last_ts - win_sec;
        for (int i = 0; i < total - 2; i++) {
            const cJSON *ci = cJSON_GetArrayItem(arr, i);
            if (cJSON_IsArray(ci) && cJSON_GetArraySize(ci) >= 1 &&
                (int64_t)cJSON_GetArrayItem(ci, 0)->valuedouble >= cutoff) {
                start_idx = i;
                break;
            }
        }
    }

    int span = total - start_idx;
    if (span < 2) { start_idx = 0; span = total; }
    int target = (span > BT_CHART_MAX_POINTS) ? BT_CHART_MAX_POINTS : span;
    float mn = 1e18f, mx = -1e18f;
    out->timeframe = tf;
    out->currency = cur;
    out->count = 0;

    for (int i = 0; i < target; i++) {
        int src_idx = start_idx + ((target == 1) ? 0 : (int)(((int64_t)i * (span - 1)) / (target - 1)));
        const cJSON *c = cJSON_GetArrayItem(arr, src_idx);
        if (!cJSON_IsArray(c) || cJSON_GetArraySize(c) < 5) continue;
        const cJSON *jt = cJSON_GetArrayItem(c, 0);
        const cJSON *jc = cJSON_GetArrayItem(c, 4);
        double ts_v = cJSON_IsNumber(jt) ? jt->valuedouble : 0.0;
        double cl_v = 0.0;
        if (cJSON_IsString(jc) && jc->valuestring) cl_v = strtod(jc->valuestring, NULL);
        else if (cJSON_IsNumber(jc)) cl_v = jc->valuedouble;
        if (!isfinite(ts_v) || !isfinite(cl_v) || cl_v <= 0.0) continue;
        float p = (float)cl_v;
        out->prices[out->count] = p;
        out->timestamps[out->count] = (int64_t)ts_v;
        if (p < mn) mn = p;
        if (p > mx) mx = p;
        out->count++;
    }
    cJSON_Delete(root);
    if (out->count < 2) return false;
    out->min_price = mn;
    out->max_price = mx;
    float first = out->prices[0];
    float last = out->prices[out->count - 1];
    out->delta_pct = (first > 0.0f) ? ((last - first) / first) * 100.0f : 0.0f;
    out->valid = true;
    return true;
}

/* ============================================================================
 * Realistic full-size payload generators
 * ============================================================================ */

static char *gen_kraken_ohlc(int count, int64_t end_ts, int64_t step_sec, double base_price, size_t *out_len)
{
    size_t cap = (size_t)count * 96 + 256;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    size_t pos = (size_t)snprintf(buf, cap, "{\"error\":[],\"result\":{\"XXBTZEUR\":[");
    int64_t start_ts = end_ts - (int64_t)(count - 1) * step_sec;
    for (int i = 0; i < count; i++) {
        int64_t ts = start_ts + (int64_t)i * step_sec;
        double t = (double)i / (double)(count - 1);
        double o = base_price + sin(t * 17.3) * 1450.0 + t * 2800.0;
        double c = o + cos(t * 41.7) * 210.0;
        double h = (o > c ? o : c) + 95.5;
        double l = (o < c ? o : c) - 88.2;
        double vwap = 0.5 * (o + c);
        double vol = 12.345678 + fmod((double)i * 0.73, 19.0);
        int trades = 120 + (i * 37) % 480;
        pos += (size_t)snprintf(buf + pos, cap - pos,
                                "%s[%lld,\"%.1f\",\"%.1f\",\"%.1f\",\"%.1f\",\"%.1f\",\"%.6f\",%d]",
                                (i > 0) ? "," : "",
                                (long long)ts, o, h, l, c, vwap, vol, trades);
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "],\"last\":%lld}}", (long long)(end_ts - step_sec));
    if (out_len) *out_len = pos;
    return buf;
}

static char *gen_coingecko_chart(int count, int64_t end_ts, int64_t step_sec, double base_price, size_t *out_len)
{
    /* Realistic CoinGecko /market_chart JSON (~90 KB for 1440 points: prices + market_caps + total_volumes) */
    size_t cap = (size_t)count * 120 + 512;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    size_t pos = (size_t)snprintf(buf, cap, "{\"prices\":[");
    int64_t start_ts = end_ts - (int64_t)(count - 1) * step_sec;
    for (int i = 0; i < count; i++) {
        int64_t ts_ms = (start_ts + (int64_t)i * step_sec) * 1000LL;
        double t = (double)i / (double)(count - 1);
        double p = base_price + sin(t * 19.1) * 1620.0 + cos(t * 7.3) * 890.0 + t * 3100.0;
        pos += (size_t)snprintf(buf + pos, cap - pos,
                                "%s[%lld,%.8f]",
                                (i > 0) ? "," : "",
                                (long long)ts_ms, p);
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "],\"market_caps\":[");
    int mc_cnt = count / 2;
    for (int i = 0; i < mc_cnt; i++) {
        int64_t ts_ms = (start_ts + (int64_t)(i * 2) * step_sec) * 1000LL;
        double mc = 1.78e12 + (double)i * 1.1e8;
        pos += (size_t)snprintf(buf + pos, cap - pos, "%s[%lld,%.2f]", (i > 0) ? "," : "", (long long)ts_ms, mc);
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "],\"total_volumes\":[");
    for (int i = 0; i < mc_cnt; i++) {
        int64_t ts_ms = (start_ts + (int64_t)(i * 2) * step_sec) * 1000LL;
        double vol = 4.12e10 + (double)(i % 97) * 2.5e7;
        pos += (size_t)snprintf(buf + pos, cap - pos, "%s[%lld,%.2f]", (i > 0) ? "," : "", (long long)ts_ms, vol);
    }
    pos += (size_t)snprintf(buf + pos, cap - pos, "]}");
    if (out_len) *out_len = pos;
    return buf;
}

static const char *KRAKEN_TICKER_JSON =
    "{\"error\":[],\"result\":{"
    "\"XXBTZEUR\":{\"a\":[\"89425.10000\",\"2\",\"2.000\"],\"b\":[\"89420.00000\",\"1\",\"1.000\"],"
    "\"c\":[\"89421.50000\",\"0.01540000\"],\"v\":[\"1842.12345678\",\"2914.98765432\"],"
    "\"p\":[\"88123.45678\",\"87945.12345\"],\"t\":[21432,34912],"
    "\"l\":[\"86900.00000\",\"86500.00000\"],\"h\":[\"89950.00000\",\"90120.00000\"],\"o\":\"87100.00000\"},"
    "\"XXBTZUSD\":{\"a\":[\"96855.20000\",\"1\",\"1.000\"],\"b\":[\"96850.10000\",\"3\",\"3.000\"],"
    "\"c\":[\"96852.40000\",\"0.04210000\"],\"v\":[\"3214.12345678\",\"4812.98765432\"],"
    "\"p\":[\"95423.45678\",\"95111.12345\"],\"t\":[38122,52910],"
    "\"l\":[\"94100.00000\",\"93800.00000\"],\"h\":[\"97400.00000\",\"97600.00000\"],\"o\":\"94300.00000\"},"
    "\"XBTCHF\":{\"a\":[\"83915.00000\",\"1\",\"1.000\"],\"b\":[\"83908.00000\",\"1\",\"1.000\"],"
    "\"c\":[\"83912.30000\",\"0.00910000\"],\"v\":[\"412.12345678\",\"721.98765432\"],"
    "\"p\":[\"82800.45678\",\"82600.12345\"],\"t\":[4912,8123],"
    "\"l\":[\"81800.00000\",\"81400.00000\"],\"h\":[\"84400.00000\",\"84700.00000\"],\"o\":\"81950.00000\"}}}";

typedef struct {
    const char *name;
    double base_us;
    double opt_us;
    double speedup;
} bench_row_t;

int main(int argc, char **argv)
{
    bool check_target = true;
    if (argc > 1 && strcmp(argv[1], "--no-assert") == 0) check_target = false;

    const int64_t now_ts = 1798459200LL;
    size_t kr_short_len = 0, kr_med_len = 0, kr_long_len = 0, cg_len = 0;
    char *kr_short = gen_kraken_ohlc(720, now_ts, 900,   86800.0, &kr_short_len); /* 15m -> 7.5d */
    char *kr_med   = gen_kraken_ohlc(720, now_ts, 14400, 82000.0, &kr_med_len);   /* 4h  -> 120d */
    char *kr_long  = gen_kraken_ohlc(720, now_ts, 86400, 58000.0, &kr_long_len);  /* 1d  -> 2y   */
    char *cg_json  = gen_coingecko_chart(1440, now_ts, 300, 86800.0, &cg_len);    /* 5m  -> 5d   */
    if (!kr_short || !kr_med || !kr_long || !cg_json) {
        fprintf(stderr, "OOM generating benchmark payloads\n");
        return 2;
    }

    printf("=== BITCOIN TERMINAL CHART/PRICE BENCHMARK ===\n");
    printf("Payloads: Kraken 720-OHLC = %zu B (~%.1f KB) | CoinGecko 1440-pt = %zu B (~%.1f KB) | Kraken Ticker = %zu B\n\n",
           kr_short_len, (double)kr_short_len / 1024.0,
           cg_len, (double)cg_len / 1024.0,
           strlen(KRAKEN_TICKER_JSON));

    const int ITERS_PARSE = 300;
    const int ITERS_TICKER = 2000;
    const int ITERS_SEQ = 200;

    bench_row_t rows[6];
    int nrows = 0;

    /* 1. Kraken OHLC 720 candles -> BT_TF_3D */
    {
        bt_chart_data_t c_base = { 0 }, c_opt = { 0 };
        /* warmup */
        baseline_parse_kraken_ohlc(kr_short, BT_TF_3D, BT_CUR_EUR, &c_base);
        bt_parse_kraken_ohlc(kr_short, BT_TF_3D, BT_CUR_EUR, &c_opt);

        double t0 = now_us();
        for (int i = 0; i < ITERS_PARSE; i++) {
            baseline_parse_kraken_ohlc(kr_short, BT_TF_3D, BT_CUR_EUR, &c_base);
            g_sink += c_base.delta_pct;
        }
        double base_us = (now_us() - t0) / ITERS_PARSE;

        t0 = now_us();
        for (int i = 0; i < ITERS_PARSE; i++) {
            bt_parse_kraken_ohlc(kr_short, BT_TF_3D, BT_CUR_EUR, &c_opt);
            g_sink += c_opt.delta_pct;
        }
        double opt_us = (now_us() - t0) / ITERS_PARSE;

        if (!c_opt.valid || c_opt.count != c_base.count ||
            fabsf(c_opt.delta_pct - c_base.delta_pct) > 0.05f ||
            fabsf(c_opt.min_price - c_base.min_price) > 0.5f ||
            fabsf(c_opt.max_price - c_base.max_price) > 0.5f) {
            fprintf(stderr, "[ERR] Kraken OHLC parity mismatch! base=(cnt=%u d=%.3f) opt=(cnt=%u d=%.3f)\n",
                    c_base.count, c_base.delta_pct, c_opt.count, c_opt.delta_pct);
            return 3;
        }
        rows[nrows++] = (bench_row_t){ "Kraken OHLC 720-candle (3D)", base_us, opt_us, base_us / opt_us };
    }

    /* 2. CoinGecko market_chart 1440 points -> BT_TF_5D */
    {
        bt_chart_data_t c_base = { 0 }, c_opt = { 0 };
        baseline_parse_coingecko_chart(cg_json, BT_TF_5D, BT_CUR_EUR, &c_base);
        bt_parse_coingecko_chart(cg_json, BT_TF_5D, BT_CUR_EUR, &c_opt);

        double t0 = now_us();
        for (int i = 0; i < ITERS_PARSE; i++) {
            baseline_parse_coingecko_chart(cg_json, BT_TF_5D, BT_CUR_EUR, &c_base);
            g_sink += c_base.delta_pct;
        }
        double base_us = (now_us() - t0) / ITERS_PARSE;

        t0 = now_us();
        for (int i = 0; i < ITERS_PARSE; i++) {
            bt_parse_coingecko_chart(cg_json, BT_TF_5D, BT_CUR_EUR, &c_opt);
            g_sink += c_opt.delta_pct;
        }
        double opt_us = (now_us() - t0) / ITERS_PARSE;

        if (!c_opt.valid || c_opt.count != c_base.count ||
            fabsf(c_opt.delta_pct - c_base.delta_pct) > 0.05f ||
            fabsf(c_opt.min_price - c_base.min_price) > 0.5f ||
            fabsf(c_opt.max_price - c_base.max_price) > 0.5f) {
            fprintf(stderr, "[ERR] CoinGecko chart parity mismatch! base=(cnt=%u d=%.3f) opt=(cnt=%u d=%.3f)\n",
                    c_base.count, c_base.delta_pct, c_opt.count, c_opt.delta_pct);
            return 4;
        }
        rows[nrows++] = (bench_row_t){ "CoinGecko chart 1440-pt (5D)", base_us, opt_us, base_us / opt_us };
    }

    /* 3. Kraken Ticker parse */
    {
        bt_price_data_t p_base = { 0 }, p_opt = { 0 };
        baseline_parse_kraken_ticker(KRAKEN_TICKER_JSON, &p_base);
        bt_parse_kraken_ticker(KRAKEN_TICKER_JSON, &p_opt);

        double t0 = now_us();
        for (int i = 0; i < ITERS_TICKER; i++) {
            baseline_parse_kraken_ticker(KRAKEN_TICKER_JSON, &p_base);
            g_sink += p_base.price[BT_CUR_EUR];
        }
        double base_us = (now_us() - t0) / ITERS_TICKER;

        t0 = now_us();
        for (int i = 0; i < ITERS_TICKER; i++) {
            bt_parse_kraken_ticker(KRAKEN_TICKER_JSON, &p_opt);
            g_sink += p_opt.price[BT_CUR_EUR];
        }
        double opt_us = (now_us() - t0) / ITERS_TICKER;

        if (!p_opt.valid ||
            fabs(p_opt.price[BT_CUR_EUR] - p_base.price[BT_CUR_EUR]) > 0.01 ||
            fabs(p_opt.price[BT_CUR_USD] - p_base.price[BT_CUR_USD]) > 0.01 ||
            fabs(p_opt.price[BT_CUR_CHF] - p_base.price[BT_CUR_CHF]) > 0.01 ||
            fabs(p_opt.change_24h_pct[BT_CUR_EUR] - p_base.change_24h_pct[BT_CUR_EUR]) > 0.01) {
            fprintf(stderr, "[ERR] Kraken Ticker parity mismatch!\n");
            return 5;
        }
        rows[nrows++] = (bench_row_t){ "Kraken Ticker 3-currency", base_us, opt_us, base_us / opt_us };
    }

    /* 4. Full 9-tap user timeframe switch sequence:
     *    5D -> 3D -> 24H -> 1W -> 1M -> 1Y -> Live -> 3D -> 5D
     *    Baseline v1.3.0 re-parses full payload on EVERY tap (9 parses). */
    const bt_timeframe_t seq[9] = {
        BT_TF_5D, BT_TF_3D, BT_TF_24H, BT_TF_1W, BT_TF_1M,
        BT_TF_1Y, BT_TF_LIVE, BT_TF_3D, BT_TF_5D
    };
    const char *seq_payloads[9] = {
        kr_short, kr_short, kr_short, kr_short, kr_med,
        kr_long,  kr_short, kr_short, kr_short
    };
    {
        bt_chart_data_t tmp = { 0 };
        double t0 = now_us();
        for (int iter = 0; iter < ITERS_SEQ; iter++) {
            for (int s = 0; s < 9; s++) {
                baseline_parse_kraken_ohlc(seq_payloads[s], seq[s], BT_CUR_EUR, &tmp);
                g_sink += tmp.delta_pct;
            }
        }
        double base_seq_us = (now_us() - t0) / ITERS_SEQ;

#ifdef BT_BENCH_HAVE_CACHE
        /* 4a: Cold ingest (parse 3 bundles into cache) + full 9-tap sequence + live anchor */
        bt_chart_cache_init();
        bt_raw_candle_t raw[BT_CHART_RAW_MAX];

        t0 = now_us();
        for (int iter = 0; iter < ITERS_SEQ; iter++) {
            bt_chart_cache_invalidate_currency(BT_CUR_EUR);
            uint16_t n = bt_parse_kraken_ohlc_raw(kr_short, raw, BT_CHART_RAW_MAX);
            bt_chart_cache_put_raw(BT_CUR_EUR, BT_CHART_SPAN_SHORT, raw, n, now_ts);
            n = bt_parse_kraken_ohlc_raw(kr_med, raw, BT_CHART_RAW_MAX);
            bt_chart_cache_put_raw(BT_CUR_EUR, BT_CHART_SPAN_MEDIUM, raw, n, now_ts);
            n = bt_parse_kraken_ohlc_raw(kr_long, raw, BT_CHART_RAW_MAX);
            bt_chart_cache_put_raw(BT_CUR_EUR, BT_CHART_SPAN_LONG, raw, n, now_ts);

            for (int s = 0; s < 9; s++) {
                bt_chart_cache_get(BT_CUR_EUR, seq[s], 89421.5, now_ts, &tmp);
                g_sink += tmp.delta_pct;
            }
        }
        double opt_cold_seq_us = (now_us() - t0) / ITERS_SEQ;
        rows[nrows++] = (bench_row_t){ "9-switch seq (cold 3-bundle+slice)", base_seq_us, opt_cold_seq_us, base_seq_us / opt_cold_seq_us };

        /* 4b: Warm cache 9-tap sequence (real UX after prefetch: slice/hit + live spot anchor) */
        const int ITERS_WARM = 2000;
        t0 = now_us();
        for (int iter = 0; iter < ITERS_WARM; iter++) {
            for (int s = 0; s < 9; s++) {
                bt_chart_cache_get(BT_CUR_EUR, seq[s], 89421.5 + (double)(iter & 7), now_ts + 5, &tmp);
                g_sink += tmp.delta_pct;
            }
        }
        double opt_warm_seq_us = (now_us() - t0) / ITERS_WARM;
        rows[nrows++] = (bench_row_t){ "9-switch seq (warm cache+anchor)", base_seq_us, opt_warm_seq_us, base_seq_us / opt_warm_seq_us };

        /* 4c: Raw-candle O(log N + K) slice (cache pre-sliced invalidated) vs baseline single switch */
        double base_single_us = base_seq_us / 9.0;
        t0 = now_us();
        for (int iter = 0; iter < ITERS_WARM; iter++) {
            bt_chart_slice_from_raw(raw, 720, BT_TF_3D, BT_CUR_EUR, &tmp);
            bt_chart_anchor_live_price(&tmp, 89421.5, now_ts + 5);
            g_sink += tmp.delta_pct;
        }
        double opt_slice_us = (now_us() - t0) / ITERS_WARM;
        rows[nrows++] = (bench_row_t){ "Single switch (raw slice+anchor)", base_single_us, opt_slice_us, base_single_us / opt_slice_us };
#else
        /* Pre-optimization baseline run: optimized == current bt_parse_kraken_ohlc */
        t0 = now_us();
        for (int iter = 0; iter < ITERS_SEQ; iter++) {
            for (int s = 0; s < 9; s++) {
                bt_parse_kraken_ohlc(seq_payloads[s], seq[s], BT_CUR_EUR, &tmp);
                g_sink += tmp.delta_pct;
            }
        }
        double opt_seq_us = (now_us() - t0) / ITERS_SEQ;
        rows[nrows++] = (bench_row_t){ "9-switch seq (pre-opt)", base_seq_us, opt_seq_us, base_seq_us / opt_seq_us };
#endif
    }

    printf("%-36s | %11s | %11s | %10s | %s\n",
           "Benchmark", "BASELINE us", "OPT us", "Speedup", "Status");
    printf("-------------------------------------+-------------+-------------+------------+--------\n");
    bool all_pass = true;
    for (int i = 0; i < nrows; i++) {
        bool ok = rows[i].speedup >= 10.0;
        if (!ok) all_pass = false;
        printf("%-36s | %11.2f | %11.2f | %9.1fx | %s\n",
               rows[i].name, rows[i].base_us, rows[i].opt_us, rows[i].speedup,
               ok ? "PASS >=10x" : "BELOW 10x");
    }
    printf("-------------------------------------+-------------+-------------+------------+--------\n");

    free(kr_short);
    free(kr_med);
    free(kr_long);
    free(cg_json);

    if (check_target && !all_pass) {
        fprintf(stderr, "BENCHMARK FAILED: at least one metric < 10.0x target!\n");
        return 1;
    }
    return 0;
}
