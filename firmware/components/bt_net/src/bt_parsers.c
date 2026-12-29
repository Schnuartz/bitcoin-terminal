#include "bt_parsers.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

static double jnum(const cJSON *obj, const char *key, double def)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    double v = def;
    if (cJSON_IsNumber(it)) v = it->valuedouble;
    else if (cJSON_IsString(it) && it->valuestring) v = strtod(it->valuestring, NULL);
    return isfinite(v) ? v : def;
}

static int jint_clamp(const cJSON *obj, const char *key, int def, int lo, int hi)
{
    double v = jnum(obj, key, (double)def);
    if (!isfinite(v)) return def;
    if (v < (double)lo) return lo;
    if (v > (double)hi) return hi;
    return (int)llround(v);
}

static const char *jstr(const cJSON *obj, const char *key, const char *def)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

bool bt_parse_mempool_prices(const char *json, bt_price_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;

    double eur = jnum(root, "EUR", 0.0);
    double usd = jnum(root, "USD", 0.0);
    double chf = jnum(root, "CHF", 0.0);
    bool ok = (eur > 100.0 || usd > 100.0);
    if (ok) {
        if (eur > 0.0) out->price[BT_CUR_EUR] = eur;
        if (usd > 0.0) out->price[BT_CUR_USD] = usd;
        if (chf > 0.0) out->price[BT_CUR_CHF] = chf;
        out->valid = true;
        out->updated_epoch = (int64_t)jnum(root, "time", (double)out->updated_epoch);
    }
    cJSON_Delete(root);
    return ok;
}

bool bt_parse_coingecko_price(const char *json, bt_price_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    const cJSON *btc = cJSON_GetObjectItemCaseSensitive(root, "bitcoin");
    if (!cJSON_IsObject(btc)) {
        cJSON_Delete(root);
        return false;
    }

    double eur = jnum(btc, "eur", 0.0);
    double usd = jnum(btc, "usd", 0.0);
    double chf = jnum(btc, "chf", 0.0);
    bool ok = (eur > 100.0 || usd > 100.0);
    if (ok) {
        if (eur > 0.0) out->price[BT_CUR_EUR] = eur;
        if (usd > 0.0) out->price[BT_CUR_USD] = usd;
        if (chf > 0.0) out->price[BT_CUR_CHF] = chf;
        out->change_24h_pct[BT_CUR_EUR] = jnum(btc, "eur_24h_change", out->change_24h_pct[BT_CUR_EUR]);
        out->change_24h_pct[BT_CUR_USD] = jnum(btc, "usd_24h_change", out->change_24h_pct[BT_CUR_USD]);
        out->change_24h_pct[BT_CUR_CHF] = jnum(btc, "chf_24h_change", out->change_24h_pct[BT_CUR_CHF]);
        out->market_cap[BT_CUR_EUR] = jnum(btc, "eur_market_cap", out->market_cap[BT_CUR_EUR]);
        out->market_cap[BT_CUR_USD] = jnum(btc, "usd_market_cap", out->market_cap[BT_CUR_USD]);
        out->market_cap[BT_CUR_CHF] = jnum(btc, "chf_market_cap", out->market_cap[BT_CUR_CHF]);
        out->volume_24h[BT_CUR_EUR] = jnum(btc, "eur_24h_vol", out->volume_24h[BT_CUR_EUR]);
        out->volume_24h[BT_CUR_USD] = jnum(btc, "usd_24h_vol", out->volume_24h[BT_CUR_USD]);
        out->volume_24h[BT_CUR_CHF] = jnum(btc, "chf_24h_vol", out->volume_24h[BT_CUR_CHF]);
        out->valid = true;
    }
    cJSON_Delete(root);
    return ok;
}

/* ============================================================================
 * Zero-allocation single-pass streaming JSON scanner + fast inline ASCII
 * double/uint64 parser for hot price/chart paths (v1.4.0, 0 mallocs, O(N)).
 * ============================================================================ */

static inline const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

static inline const char *skip_json_str(const char *p)
{
    if (*p != '"') return NULL;
    p++;
    while (*p) {
        char c = *p++;
        if (c == '"') return p;
        if (c == '\\') {
            if (!*p) return NULL;
            p++;
        }
    }
    return NULL;
}

static const char *skip_json_val(const char *p)
{
    if (!p) return NULL;
    p = skip_ws(p);
    char c = *p;
    if (c == '"') return skip_json_str(p);
    if (c == '[' || c == '{') {
        int depth = 1;
        p++;
        while (*p && depth > 0) {
            char ch = *p++;
            if (ch == '"') {
                while (*p) {
                    char sc = *p++;
                    if (sc == '"') break;
                    if (sc == '\\') {
                        if (!*p) return NULL;
                        p++;
                    }
                }
            } else if (ch == '[' || ch == '{') {
                if (++depth > 64) return NULL;
            } else if (ch == ']' || ch == '}') {
                depth--;
            }
        }
        return (depth == 0) ? p : NULL;
    }
    if (!c) return NULL;
    const char *start = p;
    while (*p && *p != ',' && *p != ']' && *p != '}' &&
           *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') {
        p++;
    }
    return (p > start) ? p : NULL;
}

/* Fast skip for a flat JSON array `[ ... ]` (candles/pairs), safe against quotes, nesting & truncation. */
static inline const char *skip_flat_array(const char *p)
{
    if (*p != '[') return NULL;
    /* SIMD fast path: compact flat array with no nested `[` and no `"` containing `]` */
    const char *rb = strchr(p + 1, ']');
    if (!rb) return NULL;
    size_t span = (size_t)(rb - (p + 1));
    if (!memchr(p + 1, '[', span) && !memchr(p + 1, '\\', span)) {
        /* Verify quotes are balanced (0 quotes in CoinGecko, even count in Kraken) */
        const char *q = memchr(p + 1, '"', span);
        if (!q) {
            return rb + 1;
        }
        /* Compact Kraken candle fast path: `[<digit>...<digit>],[` with balanced numeric strings */
        if (span >= 2 && rb[1] == ',' && rb[2] == '[' &&
            (unsigned)(p[1] - '0') <= 9u && (unsigned)(rb[-1] - '0') <= 9u) {
            return rb + 1;
        }
    }
    p++;
    int depth = 1;
    while (*p) {
        char c = *p++;
        if (c == ']') {
            if (--depth == 0) return p;
        } else if (c == '"') {
            while (*p) {
                char sc = *p++;
                if (sc == '"') break;
                if (sc == '\\') {
                    if (!*p) return NULL;
                    p++;
                }
            }
        } else if (c == '[') {
            if (++depth > 16) return NULL;
        }
    }
    return NULL;
}

static inline bool fast_parse_u64(const char *p, const char **end_out, uint64_t *val_out)
{
    uint64_t v = 0;
    int digits = 0;
    while ((unsigned)(*p - '0') <= 9u) {
        if (digits >= 19) return false;
        v = v * 10ULL + (uint64_t)(*p - '0');
        digits++;
        p++;
    }
    if (digits == 0) return false;
    if (*p == '.' || *p == 'e' || *p == 'E') return false;
    if (*p != ',' && *p != ']' && *p != '}' && *p != '"' &&
        *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' && *p != '\0') {
        return false;
    }
    if (end_out) *end_out = p;
    *val_out = v;
    return true;
}

static const double s_pow10[19] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,
    1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18
};

static inline bool fast_parse_double(const char *p, const char **end_out, double *val_out)
{
    bool neg = false;
    if (*p == '-') { neg = true; p++; }
    else if (*p == '+') { p++; }

    uint64_t mant = 0;
    int mant_digits = 0;
    int total_digits = 0;
    int exp10 = 0;

    while ((unsigned)(*p - '0') <= 9u) {
        total_digits++;
        if (mant_digits < 18) {
            if (mant != 0 || *p != '0') {
                mant = mant * 10ULL + (uint64_t)(*p - '0');
                mant_digits++;
            }
        } else {
            exp10++;
        }
        p++;
    }

    if (*p == '.') {
        p++;
        while ((unsigned)(*p - '0') <= 9u) {
            total_digits++;
            if (mant_digits < 18) {
                if (mant != 0 || *p != '0') {
                    mant = mant * 10ULL + (uint64_t)(*p - '0');
                    mant_digits++;
                }
                exp10--;
            }
            p++;
        }
    }

    if (total_digits == 0) return false;

    if (*p == 'e' || *p == 'E') {
        p++;
        bool eneg = false;
        if (*p == '-') { eneg = true; p++; }
        else if (*p == '+') { p++; }
        int ev = 0;
        int edigits = 0;
        while ((unsigned)(*p - '0') <= 9u) {
            if (ev < 1000) ev = ev * 10 + (*p - '0');
            edigits++;
            p++;
        }
        if (edigits == 0) return false;
        exp10 += eneg ? -ev : ev;
    }

    double v = (double)mant;
    if (mant != 0) {
        if (exp10 > 0) {
            if (exp10 <= 18) v *= s_pow10[exp10];
            else if (exp10 <= 308) v *= pow(10.0, (double)exp10);
            else return false;
        } else if (exp10 < 0) {
            int ne = -exp10;
            if (ne <= 18) v /= s_pow10[ne];
            else if (ne <= 308) v *= pow(10.0, (double)exp10);
            else v = 0.0;
        }
    }
    if (neg) v = -v;
    if (!isfinite(v)) return false;
    if (end_out) *end_out = p;
    *val_out = v;
    return true;
}

static inline bool parse_num_strict(const char *p, const char **end_out, double *val_out)
{
    p = skip_ws(p);
    const char *e = NULL;
    if (!fast_parse_double(p, &e, val_out)) return false;
    if (*e != ',' && *e != ']' && *e != '}' &&
        *e != ' ' && *e != '\t' && *e != '\n' && *e != '\r' && *e != '\0') {
        return false;
    }
    if (end_out) *end_out = e;
    return true;
}

static inline bool parse_num_or_str(const char *p, const char **end_out, double *val_out)
{
    p = skip_ws(p);
    if (*p == '"') {
        p = skip_ws(p + 1);
        const char *e = NULL;
        if (!fast_parse_double(p, &e, val_out)) return false;
        e = skip_ws(e);
        if (*e != '"') return false;
        if (end_out) *end_out = e + 1;
        return true;
    }
    return parse_num_strict(p, end_out, val_out);
}

/* Find a top-level key inside a JSON object starting at `{`, returning pointer to value. */
static const char *find_obj_key(const char *obj, const char *key, size_t key_len)
{
    const char *p = skip_ws(obj);
    if (*p != '{') return NULL;
    p = skip_ws(p + 1);
    while (*p && *p != '}') {
        if (*p != '"') return NULL;
        const char *ks = p + 1;
        const char *ke = skip_json_str(p);
        if (!ke) return NULL;
        size_t klen = (size_t)((ke - 1) - ks);
        p = skip_ws(ke);
        if (*p != ':') return NULL;
        p = skip_ws(p + 1);
        if (klen == key_len && memcmp(ks, key, key_len) == 0) {
            return p;
        }
        p = skip_json_val(p);
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p == ',') {
            p = skip_ws(p + 1);
        } else if (*p != '}') {
            return NULL;
        }
    }
    return NULL;
}

static inline bool parse_cg_pair(const char *p, int64_t *ts_sec_out, float *price_out)
{
    if (*p != '[') return false;
    p = skip_ws(p + 1);
    int64_t ts_sec = 0;
    uint64_t u = 0;
    const char *e = NULL;
    if (fast_parse_u64(p, &e, &u)) {
        ts_sec = (int64_t)(u / 1000ULL);
    } else {
        double dt = 0.0;
        if (!parse_num_strict(p, &e, &dt) || dt < 0.0) return false;
        ts_sec = (int64_t)(dt / 1000.0);
    }
    p = skip_ws(e);
    if (*p != ',') return false;
    p = skip_ws(p + 1);
    double dp = 0.0;
    if (!parse_num_strict(p, &e, &dp) || dp <= 0.0) return false;
    *ts_sec_out = ts_sec;
    *price_out = (float)dp;
    return true;
}

uint16_t bt_parse_coingecko_chart_raw(const char *json, bt_raw_candle_t *out, uint16_t max_out)
{
    if (!json || !out || max_out < 2) return 0;
    const char *arr = find_obj_key(json, "prices", 6);
    if (!arr || *arr != '[') return 0;

    const char *first = skip_ws(arr + 1);
    if (*first == ']' || !*first) return 0;

    /* Pass 1: count total items & validate array termination (stops before market_caps/volumes!) */
    int total = 0;
    const char *p = first;
    while (*p && *p != ']') {
        const char *next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
        if (!next) return 0;
        total++;
        p = skip_ws(next);
        if (*p == ',') p = skip_ws(p + 1);
        else if (*p != ']') return 0;
    }
    if (*p != ']' || total < 2) return 0;

    /* Pass 2: stream directly into out[] (uniformly resampled if total > max_out) */
    uint16_t target = (total > (int)max_out) ? max_out : (uint16_t)total;
    uint16_t cnt = 0;
    p = first;
    int cur_idx = 0;

    if (target == (uint16_t)total) {
        for (int i = 0; i < total; i++) {
            const char *next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
            if (!next) break;
            int64_t ts_sec = 0;
            float pr = 0.0f;
            if (*p == '[' && parse_cg_pair(p, &ts_sec, &pr) && ts_sec >= 0 && ts_sec <= 0xFFFFFFFFLL) {
                out[cnt].ts = (uint32_t)ts_sec;
                out[cnt].price = pr;
                cnt++;
            }
            p = skip_ws(next);
            if (*p == ',') p = skip_ws(p + 1);
        }
    } else {
        for (uint16_t i = 0; i < target; i++) {
            int want_idx = (int)(((int64_t)i * (total - 1)) / (target - 1));
            while (cur_idx < want_idx) {
                const char *next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
                if (!next) return (cnt >= 2) ? cnt : 0;
                p = skip_ws(next);
                if (*p == ',') p = skip_ws(p + 1);
                cur_idx++;
            }
            int64_t ts_sec = 0;
            float pr = 0.0f;
            if (*p == '[' && parse_cg_pair(p, &ts_sec, &pr) && ts_sec >= 0 && ts_sec <= 0xFFFFFFFFLL) {
                out[cnt].ts = (uint32_t)ts_sec;
                out[cnt].price = pr;
                cnt++;
            }
        }
    }
    return (cnt >= 2) ? cnt : 0;
}

bool bt_parse_coingecko_chart(const char *json, bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out)
{
    if (!json || !out) return false;
    const char *arr = find_obj_key(json, "prices", 6);
    if (!arr || *arr != '[') return false;

    const char *first = skip_ws(arr + 1);
    if (*first == ']' || !*first) return false;

    /* Pass 1: count items & stop immediately at end of "prices" (ignores market_caps/volumes) */
    int total = 0;
    const char *p = first;
    while (*p && *p != ']') {
        const char *next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
        if (!next) return false;
        total++;
        p = skip_ws(next);
        if (*p == ',') p = skip_ws(p + 1);
        else if (*p != ']') return false;
    }
    if (*p != ']' || total < 2) return false;

    /* Pass 2: jump directly to <= BT_CHART_MAX_POINTS resampled pairs */
    int target = (total > BT_CHART_MAX_POINTS) ? BT_CHART_MAX_POINTS : total;
    float mn = 1e30f, mx = -1e30f;
    out->timeframe = tf;
    out->currency = cur;
    out->count = 0;

    p = first;
    int cur_idx = 0;
    for (int i = 0; i < target; i++) {
        int want_idx = (target == 1) ? 0 : (int)(((int64_t)i * (total - 1)) / (target - 1));
        while (cur_idx < want_idx) {
            const char *next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
            if (!next) return false;
            p = skip_ws(next);
            if (*p == ',') p = skip_ws(p + 1);
            cur_idx++;
        }
        int64_t ts_sec = 0;
        float pr = 0.0f;
        if (*p == '[' && parse_cg_pair(p, &ts_sec, &pr)) {
            out->prices[out->count] = pr;
            out->timestamps[out->count] = ts_sec;
            if (pr < mn) mn = pr;
            if (pr > mx) mx = pr;
            out->count++;
        }
    }

    if (out->count < 2) return false;
    out->min_price = mn;
    out->max_price = mx;
    float f0 = out->prices[0];
    float fl = out->prices[out->count - 1];
    out->delta_pct = (f0 > 0.0f) ? ((fl - f0) / f0) * 100.0f : 0.0f;
    out->valid = true;
    return true;
}

static bool parse_kraken_ticker_pair_obj(const char *obj, double *price_out, double *chg24_out, const char **after_obj)
{
    const char *p = skip_ws(obj);
    if (*p != '{') return false;
    p = skip_ws(p + 1);

    double last = 0.0;
    double open = 0.0;
    bool has_last = false;
    bool has_open = false;

    while (*p && *p != '}') {
        /* Ultra-fast path for standard compact 1-char Kraken keys ("a":, "b":, "c":, ..., "o":) */
        if (p[0] == '"' && p[1] != '"' && p[1] != '\\' && p[1] != '\0' && p[2] == '"' && p[3] == ':') {
            char k = p[1];
            p += 4;
            if (k == 'c' && *p == '[') {
                double v = 0.0;
                if (parse_num_or_str(p + 1, NULL, &v) && v > 100.0) {
                    last = v;
                    has_last = true;
                }
                const char *rb = strchr(p + 1, ']');
                p = rb ? (rb + 1) : NULL;
            } else if (k == 'o') {
                const char *e = NULL;
                double v = 0.0;
                if (parse_num_or_str(p, &e, &v)) {
                    open = v;
                    has_open = true;
                    p = e;
                } else {
                    p = skip_json_val(p);
                }
            } else if (*p == '[') {
                const char *rb = strchr(p + 1, ']');
                p = rb ? (rb + 1) : NULL;
            } else {
                p = skip_json_val(p);
            }
            if (!p) return false;
            if (*p == ',') { p++; continue; }
            p = skip_ws(p);
            if (*p == ',') p = skip_ws(p + 1);
            else if (*p != '}') return false;
            continue;
        }

        if (*p != '"') return false;
        const char *ks = p + 1;
        const char *ke = skip_json_str(p);
        if (!ke) return false;
        size_t klen = (size_t)((ke - 1) - ks);
        p = skip_ws(ke);
        if (*p != ':') return false;
        p = skip_ws(p + 1);

        if (klen == 1 && ks[0] == 'c' && *p == '[') {
            const char *c0 = skip_ws(p + 1);
            double v = 0.0;
            if (parse_num_or_str(c0, NULL, &v) && v > 100.0) {
                last = v;
                has_last = true;
            }
            p = skip_flat_array(p);
        } else if (klen == 1 && ks[0] == 'o') {
            const char *e = NULL;
            double v = 0.0;
            if (parse_num_or_str(p, &e, &v)) {
                open = v;
                has_open = true;
                p = e;
            } else {
                p = skip_json_val(p);
            }
        } else {
            p = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
        }
        if (!p) return false;
        p = skip_ws(p);
        if (*p == ',') p = skip_ws(p + 1);
        else if (*p != '}') return false;
    }
    if (*p != '}') return false;
    if (after_obj) *after_obj = p + 1;

    if (!has_last || !isfinite(last) || last <= 100.0) return false;
    *price_out = last;
    if (has_open && isfinite(open) && open > 100.0) {
        *chg24_out = ((last - open) / open) * 100.0;
    }
    return true;
}

bool bt_parse_kraken_ticker(const char *json, bt_price_data_t *out)
{
    if (!json || !out) return false;
    const char *res = find_obj_key(json, "result", 6);
    if (!res || *res != '{') return false;

    const char *p = skip_ws(res + 1);
    bool ok = false;
    while (*p && *p != '}') {
        if (*p != '"') return false;
        const char *ks = p + 1;
        const char *ke = skip_json_str(p);
        if (!ke) return false;
        size_t klen = (size_t)((ke - 1) - ks);
        p = skip_ws(ke);
        if (*p != ':') return false;
        p = skip_ws(p + 1);

        int cur = -1;
        if (klen == 8) {
            if (memcmp(ks, "XXBTZEUR", 8) == 0) cur = BT_CUR_EUR;
            else if (memcmp(ks, "XXBTZUSD", 8) == 0) cur = BT_CUR_USD;
            else if (memcmp(ks, "XXBTZCHF", 8) == 0) cur = BT_CUR_CHF;
        } else if (klen == 6) {
            if (memcmp(ks, "XBTEUR", 6) == 0) cur = BT_CUR_EUR;
            else if (memcmp(ks, "XBTUSD", 6) == 0) cur = BT_CUR_USD;
            else if (memcmp(ks, "XBTCHF", 6) == 0) cur = BT_CUR_CHF;
        }

        if (cur >= 0 && *p == '{') {
            const char *after = NULL;
            if (parse_kraken_ticker_pair_obj(p, &out->price[cur], &out->change_24h_pct[cur], &after)) {
                ok = true;
            }
            if (!after) return false;
            p = after;
        } else {
            p = skip_json_val(p);
            if (!p) return false;
        }
        p = skip_ws(p);
        if (*p == ',') p = skip_ws(p + 1);
        else if (*p != '}') return false;
    }

    if (ok) out->valid = true;
    return ok;
}

static const char *find_kraken_ohlc_array(const char *json)
{
    const char *res = find_obj_key(json, "result", 6);
    if (!res || *res != '{') return NULL;
    const char *p = skip_ws(res + 1);
    while (*p && *p != '}') {
        if (*p != '"') return NULL;
        p = skip_json_str(p);
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p != ':') return NULL;
        p = skip_ws(p + 1);
        if (*p == '[') return p;
        p = skip_json_val(p);
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p == ',') p = skip_ws(p + 1);
        else if (*p != '}') return NULL;
    }
    return NULL;
}

static inline bool parse_kraken_candle_ts(const char *p, int64_t *ts_out)
{
    if (*p != '[') return false;
    p = skip_ws(p + 1);
    uint64_t u = 0;
    if (fast_parse_u64(p, NULL, &u)) {
        *ts_out = (int64_t)u;
        return true;
    }
    double d = 0.0;
    if (parse_num_strict(p, NULL, &d) && d >= 0.0) {
        *ts_out = (int64_t)d;
        return true;
    }
    return false;
}

static inline const char *skip_ohlc_field(const char *p)
{
    p = skip_ws(p);
    if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) p++;
            p++;
        }
        return (*p == '"') ? (p + 1) : NULL;
    }
    return skip_json_val(p);
}

static inline bool parse_kraken_candle_ts_close(const char *p, int64_t *ts_out, float *close_out, const char **after_out)
{
    if (*p != '[') return false;
    const char *q = skip_ws(p + 1);
    const char *e = NULL;

    /* Field 0: timestamp */
    uint64_t u = 0;
    int64_t ts = 0;
    if (fast_parse_u64(q, &e, &u)) {
        ts = (int64_t)u;
    } else {
        double dt = 0.0;
        if (!parse_num_strict(q, &e, &dt) || dt < 0.0) return false;
        ts = (int64_t)dt;
    }
    q = skip_ws(e);
    if (*q != ',') return false;

    /* Skip fields 1 (open), 2 (high), 3 (low) */
    for (int f = 0; f < 3; f++) {
        q = skip_ohlc_field(q + 1);
        if (!q) return false;
        q = skip_ws(q);
        if (*q != ',') return false;
    }

    /* Field 4: close price (quoted string or number) */
    double cl = 0.0;
    if (!parse_num_or_str(q + 1, &e, &cl) || cl <= 0.0) return false;

    /* Advance cleanly to closing `]` (fast SIMD path for numeric tail fields) */
    if (after_out) {
        const char *rb = strchr(e, ']');
        if (!rb) return false;
        size_t tail = (size_t)(rb - e);
        if (!memchr(e, '[', tail) && !memchr(e, '\\', tail) &&
            (rb[1] == ',' || rb[1] == ']')) {
            *after_out = rb + 1;
        } else {
            const char *r = e;
            int depth = 1;
            while (*r) {
                char c = *r++;
                if (c == ']') {
                    if (--depth == 0) { *after_out = r; break; }
                } else if (c == '"') {
                    while (*r) {
                        char sc = *r++;
                        if (sc == '"') break;
                        if (sc == '\\' && *r) r++;
                    }
                } else if (c == '[') {
                    if (++depth > 16) return false;
                }
            }
            if (depth != 0) return false;
        }
    }

    *ts_out = ts;
    *close_out = (float)cl;
    return true;
}

uint16_t bt_parse_kraken_ohlc_raw(const char *json, bt_raw_candle_t *out, uint16_t max_out)
{
    if (!json || !out || max_out < 2) return 0;
    const char *arr = find_kraken_ohlc_array(json);
    if (!arr || *arr != '[') return 0;

    const char *p = skip_ws(arr + 1);
    if (*p == ']' || !*p) return 0;

    uint16_t cnt = 0;
    while (*p && *p != ']') {
        const char *next = NULL;
        int64_t ts = 0;
        float cl = 0.0f;
        if (*p == '[' && parse_kraken_candle_ts_close(p, &ts, &cl, &next)) {
            if (cnt < max_out && ts > 0 && ts <= 0xFFFFFFFFLL) {
                out[cnt].ts = (uint32_t)ts;
                out[cnt].price = cl;
                cnt++;
            }
        } else {
            next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
        }
        if (!next) return 0;
        p = skip_ws(next);
        if (*p == ',') p = skip_ws(p + 1);
        else if (*p != ']') return 0;
    }
    if (*p != ']') return 0;
    return (cnt >= 2) ? cnt : 0;
}

bool bt_parse_kraken_ohlc(const char *json, bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out)
{
    if (!json || !out) return false;
    const char *arr = find_kraken_ohlc_array(json);
    if (!arr || *arr != '[') return false;

    const char *first = skip_ws(arr + 1);
    if (*first == ']' || !*first) return false;

    /* Pass 1: count candles, locate last candle, validate outer array termination */
    int total = 0;
    const char *last_elem = NULL;
    const char *p = first;
    while (*p && *p != ']') {
        last_elem = p;
        const char *next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
        if (!next) return false;
        total++;
        p = skip_ws(next);
        if (*p == ',') p = skip_ws(p + 1);
        else if (*p != ']') return false;
    }
    if (*p != ']' || total < 2 || !last_elem) return false;

    int64_t win_sec = bt_chart_window_sec(tf);
    int64_t last_ts = 0;
    (void)parse_kraken_candle_ts(last_elem, &last_ts);

    /* Pass 2: locate first candle with ts >= last_ts - win_sec */
    int start_idx = 0;
    const char *start_ptr = first;
    if (last_ts > win_sec) {
        int64_t cutoff = last_ts - win_sec;
        p = first;
        for (int i = 0; i < total - 2; i++) {
            int64_t ts = 0;
            if (*p == '[' && parse_kraken_candle_ts(p, &ts) && ts >= cutoff) {
                start_idx = i;
                start_ptr = p;
                break;
            }
            const char *next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
            if (!next) return false;
            p = skip_ws(next);
            if (*p == ',') p = skip_ws(p + 1);
        }
    }

    int span = total - start_idx;
    if (span < 2) {
        start_idx = 0;
        start_ptr = first;
        span = total;
    }

    int target = (span > BT_CHART_MAX_POINTS) ? BT_CHART_MAX_POINTS : span;
    float mn = 1e30f, mx = -1e30f;
    out->timeframe = tf;
    out->currency = cur;
    out->count = 0;

    /* Pass 3: advance from start_ptr and parse ONLY the <= 96 selected candles */
    p = start_ptr;
    int cur_idx = start_idx;
    for (int i = 0; i < target; i++) {
        int want_idx = start_idx + ((target == 1) ? 0 : (int)(((int64_t)i * (span - 1)) / (target - 1)));
        while (cur_idx < want_idx) {
            const char *next = (*p == '[') ? skip_flat_array(p) : skip_json_val(p);
            if (!next) return false;
            p = skip_ws(next);
            if (*p == ',') p = skip_ws(p + 1);
            cur_idx++;
        }
        int64_t ts = 0;
        float cl = 0.0f;
        if (*p == '[' && parse_kraken_candle_ts_close(p, &ts, &cl, NULL)) {
            out->prices[out->count] = cl;
            out->timestamps[out->count] = ts;
            if (cl < mn) mn = cl;
            if (cl > mx) mx = cl;
            out->count++;
        }
    }

    if (out->count < 2) return false;
    out->min_price = mn;
    out->max_price = mx;
    float f0 = out->prices[0];
    float fl = out->prices[out->count - 1];
    out->delta_pct = (f0 > 0.0f) ? ((fl - f0) / f0) * 100.0f : 0.0f;
    out->valid = true;
    return true;
}

bool bt_parse_mempool_hist_7d(const char *json, bt_price_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) { cJSON_Delete(root); return false; }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "prices");
    if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) < 1) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *p0 = cJSON_GetArrayItem(arr, 0);
    double h_eur = jnum(p0, "EUR", 0.0);
    double h_usd = jnum(p0, "USD", 0.0);
    double h_chf = jnum(p0, "CHF", 0.0);
    bool ok = false;
    if (h_eur > 100.0 && out->price[BT_CUR_EUR] > 100.0) {
        out->change_7d_pct[BT_CUR_EUR] = ((out->price[BT_CUR_EUR] - h_eur) / h_eur) * 100.0;
        ok = true;
    }
    if (h_usd > 100.0 && out->price[BT_CUR_USD] > 100.0) {
        out->change_7d_pct[BT_CUR_USD] = ((out->price[BT_CUR_USD] - h_usd) / h_usd) * 100.0;
        ok = true;
    }
    if (h_chf > 100.0 && out->price[BT_CUR_CHF] > 100.0) {
        out->change_7d_pct[BT_CUR_CHF] = ((out->price[BT_CUR_CHF] - h_chf) / h_chf) * 100.0;
        ok = true;
    }
    cJSON_Delete(root);
    return ok;
}

bool bt_parse_mempool_blocks(const char *json, bt_mempool_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return false;
    }
    int n = cJSON_GetArraySize(root);
    if (n <= 0) {
        cJSON_Delete(root);
        return false;
    }
    if (n > BT_MEMPOOL_MAX_MINED) n = BT_MEMPOOL_MAX_MINED;
    out->mined_count = 0;

    for (int i = 0; i < n; i++) {
        const cJSON *b = cJSON_GetArrayItem(root, i);
        if (!cJSON_IsObject(b)) continue;
        bt_block_info_t *dst = &out->mined[out->mined_count];
        memset(dst, 0, sizeof(*dst));
        dst->height = (uint32_t)jnum(b, "height", 0.0);
        dst->tx_count = (uint16_t)jnum(b, "tx_count", 0.0);
        dst->timestamp = (int64_t)jnum(b, "timestamp", 0.0);
        dst->size_mb = (float)(jnum(b, "size", 0.0) / 1e6);

        const cJSON *ext = cJSON_GetObjectItemCaseSensitive(b, "extras");
        if (cJSON_IsObject(ext)) {
            dst->median_fee_sat_vb = (float)jnum(ext, "medianFee", 0.0);
            dst->total_fee_btc = (float)(jnum(ext, "totalFees", 0.0) / 1e8);
            const cJSON *pool = cJSON_GetObjectItemCaseSensitive(ext, "pool");
            if (cJSON_IsObject(pool)) {
                snprintf(dst->pool, sizeof(dst->pool), "%s", jstr(pool, "name", "Unknown"));
            }
            const cJSON *fr = cJSON_GetObjectItemCaseSensitive(ext, "feeRange");
            if (cJSON_IsArray(fr) && cJSON_GetArraySize(fr) >= 2) {
                const cJSON *f0 = cJSON_GetArrayItem(fr, 0);
                const cJSON *fl = cJSON_GetArrayItem(fr, cJSON_GetArraySize(fr) - 1);
                if (cJSON_IsNumber(f0) && isfinite(f0->valuedouble)) dst->fee_min_sat_vb = (float)f0->valuedouble;
                if (cJSON_IsNumber(fl) && isfinite(fl->valuedouble)) dst->fee_max_sat_vb = (float)fl->valuedouble;
            }
        }
        if (dst->pool[0] == '\0') snprintf(dst->pool, sizeof(dst->pool), "Unknown");
        if (i == 0 && dst->height > 0) out->tip_height = dst->height;
        out->mined_count++;
    }
    cJSON_Delete(root);
    if (out->mined_count > 0) {
        out->valid = true;
        return true;
    }
    return false;
}

bool bt_parse_mempool_projected(const char *json, bt_mempool_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return false;
    }
    int n = cJSON_GetArraySize(root);
    if (n > BT_MEMPOOL_MAX_PROJ) n = BT_MEMPOOL_MAX_PROJ;
    out->proj_count = 0;

    for (int i = 0; i < n; i++) {
        const cJSON *b = cJSON_GetArrayItem(root, i);
        if (!cJSON_IsObject(b)) continue;
        bt_projected_block_t *dst = &out->projected[out->proj_count];
        memset(dst, 0, sizeof(*dst));
        dst->median_fee_sat_vb = (float)jnum(b, "medianFee", 0.0);
        dst->tx_count = (uint32_t)jnum(b, "nTx", 0.0);
        dst->vsize_mb = (float)(jnum(b, "blockVSize", 0.0) / 1e6);
        dst->total_fee_btc = (float)(jnum(b, "totalFees", 0.0) / 1e8);
        const cJSON *fr = cJSON_GetObjectItemCaseSensitive(b, "feeRange");
        if (cJSON_IsArray(fr) && cJSON_GetArraySize(fr) >= 2) {
            const cJSON *f0 = cJSON_GetArrayItem(fr, 0);
            const cJSON *fl = cJSON_GetArrayItem(fr, cJSON_GetArraySize(fr) - 1);
            if (cJSON_IsNumber(f0) && isfinite(f0->valuedouble)) dst->fee_min_sat_vb = (float)f0->valuedouble;
            if (cJSON_IsNumber(fl) && isfinite(fl->valuedouble)) dst->fee_max_sat_vb = (float)fl->valuedouble;
        }
        out->proj_count++;
    }
    cJSON_Delete(root);
    return out->proj_count > 0;
}

bool bt_parse_mempool_fees(const char *json, bt_fees_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    out->fastest_fee = (float)jnum(root, "fastestFee", 0.0);
    out->half_hour_fee = (float)jnum(root, "halfHourFee", 0.0);
    out->hour_fee = (float)jnum(root, "hourFee", 0.0);
    out->economy_fee = (float)jnum(root, "economyFee", 0.0);
    out->minimum_fee = (float)jnum(root, "minimumFee", 0.0);
    out->valid = (out->fastest_fee > 0.0f || out->minimum_fee > 0.0f);
    cJSON_Delete(root);
    return out->valid;
}

bool bt_parse_difficulty_adj(const char *json, bt_difficulty_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    out->progress_pct = (float)jnum(root, "progressPercent", 0.0);
    out->change_pct = (float)jnum(root, "difficultyChange", 0.0);
    double rem_ms = jnum(root, "remainingTime", 0.0);
    out->remaining_days = (float)(rem_ms / 86400000.0);
    out->remaining_blocks = (uint32_t)jnum(root, "remainingBlocks", 0.0);
    double tavg_ms = jnum(root, "timeAvg", 600000.0);
    out->avg_block_time_min = (float)(tavg_ms / 60000.0);
    out->valid = true;
    cJSON_Delete(root);
    return true;
}

bool bt_parse_hashrate_3m(const char *json, bt_mempool_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    double cur_hs = jnum(root, "currentHashrate", 0.0);
    if (cur_hs > 0.0) out->hashrate_ehs = (float)(cur_hs / 1e18);

    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "hashrates");
    if (cJSON_IsArray(arr)) {
        int total = cJSON_GetArraySize(arr);
        int target = (total > BT_HASHRATE_MAX_PTS) ? BT_HASHRATE_MAX_PTS : total;
        out->hashrate_hist_count = 0;
        for (int i = 0; i < target; i++) {
            int idx = (target == 1) ? 0 : (i * (total - 1)) / (target - 1);
            const cJSON *item = cJSON_GetArrayItem(arr, idx);
            if (!cJSON_IsObject(item)) continue;
            double avg = jnum(item, "avgHashrate", 0.0);
            if (avg > 0.0) {
                out->hashrate_hist[out->hashrate_hist_count++] = (float)(avg / 1e18);
            }
        }
    }
    cJSON_Delete(root);
    return (out->hashrate_ehs > 0.0f || out->hashrate_hist_count > 0);
}

bool bt_parse_mining_pools(const char *json, bt_mempool_data_t *out)
{
    static const uint32_t palette[BT_POOL_MAX_ITEMS] = {
        0xF7931A, 0x3B82F6, 0x22C55E, 0xA855F7, 0x06B6D4, 0x4B5563
    };
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "pools");
    if (!cJSON_IsArray(arr)) {
        cJSON_Delete(root);
        return false;
    }
    double total_blocks = jnum(root, "blockCount", 0.0);
    int n = cJSON_GetArraySize(arr);
    if (total_blocks <= 0.0) {
        for (int i = 0; i < n; i++) {
            total_blocks += jnum(cJSON_GetArrayItem(arr, i), "blockCount", 0.0);
        }
    }
    if (total_blocks <= 0.0) {
        cJSON_Delete(root);
        return false;
    }

    int top = (n > BT_POOL_MAX_ITEMS - 1) ? (BT_POOL_MAX_ITEMS - 1) : n;
    double accounted = 0.0;
    out->pool_count = 0;
    for (int i = 0; i < top; i++) {
        const cJSON *p = cJSON_GetArrayItem(arr, i);
        if (!cJSON_IsObject(p)) continue;
        uint32_t bc = (uint32_t)jnum(p, "blockCount", 0.0);
        accounted += (double)bc;
        bt_pool_share_t *dst = &out->pools[out->pool_count];
        snprintf(dst->name, sizeof(dst->name), "%s", jstr(p, "name", "Other"));
        dst->block_count = bc;
        dst->share_pct = (float)(((double)bc / total_blocks) * 100.0);
        dst->color_hex = palette[out->pool_count % BT_POOL_MAX_ITEMS];
        out->pool_count++;
    }
    if (total_blocks > accounted && out->pool_count < BT_POOL_MAX_ITEMS) {
        bt_pool_share_t *dst = &out->pools[out->pool_count];
        snprintf(dst->name, sizeof(dst->name), "Andere");
        dst->block_count = (uint32_t)(total_blocks - accounted);
        dst->share_pct = (float)(((total_blocks - accounted) / total_blocks) * 100.0);
        dst->color_hex = 0x4B5563;
        out->pool_count++;
    }
    cJSON_Delete(root);
    return out->pool_count > 0;
}

void bt_compute_halving_stats(uint32_t tip_height, int64_t now_epoch, bt_mempool_data_t *out)
{
    if (!out || tip_height == 0) return;
    const uint32_t interval = 210000;
    uint32_t epoch = tip_height / interval;
    uint32_t in_epoch = tip_height % interval;
    out->halving_blocks_left = interval - in_epoch;
    out->halving_progress_pct = ((float)in_epoch / (float)interval) * 100.0f;
    out->halving_days_left = ((float)out->halving_blocks_left * 10.0f) / 1440.0f;

    /* Exact Bitcoin issuance curve */
    double supply = 0.0;
    double reward = 50.0;
    for (uint32_t e = 0; e < epoch && e < 33; e++) {
        supply += (double)interval * reward;
        reward *= 0.5;
    }
    if (epoch < 33) {
        supply += (double)(in_epoch + 1) * reward;
    }
    out->circulating_btc = supply;

    if (now_epoch > 1600000000LL) {
        time_t est = (time_t)(now_epoch + (int64_t)out->halving_blocks_left * 600LL);
        struct tm tm_est;
        gmtime_r(&est, &tm_est);
        static const char *mon[12] = {
            "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"
        };
        snprintf(out->halving_est_date, sizeof(out->halving_est_date),
                 "%s %d", mon[tm_est.tm_mon % 12], 1900 + tm_est.tm_year);
    }
}

bool bt_parse_fear_greed(const char *json, bt_fng_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) < 1) {
        cJSON_Delete(root);
        return false;
    }
    int n = cJSON_GetArraySize(arr);
    const cJSON *d0 = cJSON_GetArrayItem(arr, 0);
    out->score = jint_clamp(d0, "value", 0, 0, 100);
    snprintf(out->label, sizeof(out->label), "%s", jstr(d0, "value_classification", "Neutral"));
    out->yesterday = (n > 1) ? jint_clamp(cJSON_GetArrayItem(arr, 1), "value", out->score, 0, 100) : out->score;
    out->last_week = (n > 7) ? jint_clamp(cJSON_GetArrayItem(arr, 7), "value", out->score, 0, 100) : out->score;
    out->last_month = (n > 30) ? jint_clamp(cJSON_GetArrayItem(arr, 30), "value", out->score, 0, 100) :
                      (n > 1 ? jint_clamp(cJSON_GetArrayItem(arr, n - 1), "value", out->score, 0, 100) : out->score);
    out->valid = true;
    cJSON_Delete(root);
    return true;
}

bool bt_parse_bitaxe_info(const char *json, const char *ip, bt_bitaxe_info_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    out->configured = true;
    out->online = true;
    if (ip) snprintf(out->ip, sizeof(out->ip), "%s", ip);
    snprintf(out->hostname, sizeof(out->hostname), "%s", jstr(root, "hostname", "Bitaxe"));
    out->hashrate_ghs = (float)jnum(root, "hashRate", 0.0);
    out->temp_c = (float)jnum(root, "temp", 0.0);
    out->vr_temp_c = (float)jnum(root, "vrTemp", 0.0);
    out->power_w = (float)jnum(root, "power", 0.0);
    out->fan_rpm = (uint16_t)jnum(root, "fanrpm", 0.0);
    out->fan_pct = (uint8_t)jnum(root, "fanspeed", 0.0);
    out->shares_accepted = (uint32_t)jnum(root, "sharesAccepted", 0.0);
    out->shares_rejected = (uint32_t)jnum(root, "sharesRejected", 0.0);

    const cJSON *bd = cJSON_GetObjectItemCaseSensitive(root, "bestDiff");
    if (cJSON_IsString(bd) && bd->valuestring) {
        snprintf(out->best_diff, sizeof(out->best_diff), "%s", bd->valuestring);
    } else if (cJSON_IsNumber(bd) && isfinite(bd->valuedouble)) {
        snprintf(out->best_diff, sizeof(out->best_diff), "%.1fM", bd->valuedouble / 1e6);
    } else {
        snprintf(out->best_diff, sizeof(out->best_diff), "--");
    }

    const cJSON *bsd = cJSON_GetObjectItemCaseSensitive(root, "bestSessionDiff");
    if (cJSON_IsString(bsd) && bsd->valuestring) {
        snprintf(out->best_session_diff, sizeof(out->best_session_diff), "%s", bsd->valuestring);
    } else if (cJSON_IsNumber(bsd) && isfinite(bsd->valuedouble)) {
        snprintf(out->best_session_diff, sizeof(out->best_session_diff), "%.1fM", bsd->valuedouble / 1e6);
    } else {
        snprintf(out->best_session_diff, sizeof(out->best_session_diff), "--");
    }

    out->overheat_warn = (out->temp_c >= 72.0f || out->vr_temp_c >= 85.0f);
    cJSON_Delete(root);
    return true;
}

int bt_semver_compare(const char *a, const char *b)
{
    if (!a) a = "0.0.0";
    if (!b) b = "0.0.0";
    if (*a == 'v' || *a == 'V') a++;
    if (*b == 'v' || *b == 'V') b++;

    int ma = 0, mna = 0, pa = 0;
    int mb = 0, mnb = 0, pb = 0;
    sscanf(a, "%d.%d.%d", &ma, &mna, &pa);
    sscanf(b, "%d.%d.%d", &mb, &mnb, &pb);

    if (ma != mb) return (ma > mb) ? 1 : -1;
    if (mna != mnb) return (mna > mnb) ? 1 : -1;
    if (pa != pb) return (pa > pb) ? 1 : -1;
    return 0;
}

bool bt_parse_github_release(const char *json, const char *current_version, bt_ota_status_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    const char *tag = jstr(root, "tag_name", NULL);
    if (!tag || tag[0] == '\0') {
        cJSON_Delete(root);
        return false;
    }
    snprintf(out->latest_version, sizeof(out->latest_version), "%s", tag);
    snprintf(out->download_url, sizeof(out->download_url), "%s", jstr(root, "html_url", ""));
    out->update_available = (bt_semver_compare(tag, current_version ? current_version : BT_FW_VERSION) > 0);
    cJSON_Delete(root);
    return true;
}

static const cJSON *rpc_result(const cJSON *root)
{
    if (!cJSON_IsObject(root)) return NULL;
    const cJSON *err = cJSON_GetObjectItemCaseSensitive(root, "error");
    if (err && !cJSON_IsNull(err)) return NULL;
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(root, "result");
    return cJSON_IsObject(res) ? res : NULL;
}

bool bt_parse_rpc_blockchain_info(const char *json, bt_own_node_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    const cJSON *res = rpc_result(root);
    if (!res) { cJSON_Delete(root); return false; }

    double blk = jnum(res, "blocks", -1.0);
    if (blk < 0.0) { cJSON_Delete(root); return false; }
    out->blocks = (uint32_t)blk;
    double hdr = jnum(res, "headers", blk);
    out->headers = (hdr >= 0.0) ? (uint32_t)hdr : out->blocks;
    double vp = jnum(res, "verificationprogress", 1.0);
    if (vp < 0.0) vp = 0.0;
    if (vp > 1.0) vp = 1.0;
    out->sync_pct = (float)(vp * 100.0);
    snprintf(out->chain, sizeof(out->chain), "%s", jstr(res, "chain", "main"));
    const cJSON *pr = cJSON_GetObjectItemCaseSensitive(res, "pruned");
    out->pruned = cJSON_IsBool(pr) && cJSON_IsTrue(pr);
    cJSON_Delete(root);
    return true;
}

bool bt_parse_rpc_network_info(const char *json, bt_own_node_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    const cJSON *res = rpc_result(root);
    if (!res) { cJSON_Delete(root); return false; }

    double conn = jnum(res, "connections", -1.0);
    if (conn < 0.0) { cJSON_Delete(root); return false; }
    out->peers = (conn > 10000.0) ? 10000 : (int32_t)conn;
    snprintf(out->subversion, sizeof(out->subversion), "%s", jstr(res, "subversion", ""));
    cJSON_Delete(root);
    return true;
}

bool bt_parse_rpc_mempool_info(const char *json, bt_own_node_data_t *out)
{
    if (!json || !out) return false;
    cJSON *root = cJSON_Parse(json);
    const cJSON *res = rpc_result(root);
    if (!res) { cJSON_Delete(root); return false; }

    double sz = jnum(res, "size", -1.0);
    if (sz < 0.0) { cJSON_Delete(root); return false; }
    out->mempool_tx = (uint32_t)sz;
    double bytes = jnum(res, "bytes", 0.0);
    if (bytes < 0.0) bytes = 0.0;
    out->mempool_mb = (float)(bytes / 1000000.0);
    cJSON_Delete(root);
    return true;
}
