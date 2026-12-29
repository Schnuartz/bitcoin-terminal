#include "bt_chart_cache.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
static SemaphoreHandle_t s_cache_mtx = NULL;
static void cache_lock(void)   { if (s_cache_mtx) xSemaphoreTakeRecursive(s_cache_mtx, portMAX_DELAY); }
static void cache_unlock(void) { if (s_cache_mtx) xSemaphoreGiveRecursive(s_cache_mtx); }
static void *cache_alloc_zero(size_t sz)
{
    void *p = heap_caps_calloc(1, sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : calloc(1, sz);
}
#else
#include <pthread.h>
static pthread_mutex_t s_cache_mtx = PTHREAD_MUTEX_INITIALIZER;
static void cache_lock(void)   { pthread_mutex_lock(&s_cache_mtx); }
static void cache_unlock(void) { pthread_mutex_unlock(&s_cache_mtx); }
static void *cache_alloc_zero(size_t sz) { return calloc(1, sz); }
#endif

typedef struct {
    bt_raw_candle_t candles[BT_CHART_RAW_MAX];
    uint16_t        count;
    int64_t         fetched_epoch;
    bool            valid;
} bt_raw_span_buf_t;

typedef struct {
    bt_chart_data_t data;
    int64_t         fetched_epoch;
    int8_t          from_span;   /* bt_chart_span_t or -1 if direct */
    bool            is_fallback; /* true if derived from coarser fallback span */
    bool            valid;
} bt_sliced_entry_t;

typedef struct {
    bt_raw_span_buf_t raw[BT_CHART_SPAN_COUNT];
    bt_sliced_entry_t sliced[BT_TF_COUNT];
} bt_cur_cache_t;

static bt_cur_cache_t *s_cur_cache[BT_CUR_COUNT] = { 0 };
static bool s_inited = false;

static bt_cur_cache_t *get_or_alloc_cur(bt_currency_t cur)
{
    if ((unsigned)cur >= BT_CUR_COUNT) return NULL;
    if (!s_cur_cache[cur]) {
        s_cur_cache[cur] = (bt_cur_cache_t *)cache_alloc_zero(sizeof(bt_cur_cache_t));
    }
    return s_cur_cache[cur];
}

void bt_chart_cache_init(void)
{
#ifdef ESP_PLATFORM
    if (!s_cache_mtx) s_cache_mtx = xSemaphoreCreateRecursiveMutex();
#endif
    cache_lock();
    s_inited = true;
    cache_unlock();
}

void bt_chart_cache_clear_all(void)
{
    if (!s_inited) bt_chart_cache_init();
    cache_lock();
    for (int c = 0; c < BT_CUR_COUNT; c++) {
        if (s_cur_cache[c]) {
            memset(s_cur_cache[c], 0, sizeof(*s_cur_cache[c]));
        }
    }
    cache_unlock();
}

void bt_chart_cache_invalidate_currency(bt_currency_t cur)
{
    if ((unsigned)cur >= BT_CUR_COUNT) return;
    if (!s_inited) bt_chart_cache_init();
    cache_lock();
    if (s_cur_cache[cur]) {
        memset(s_cur_cache[cur], 0, sizeof(*s_cur_cache[cur]));
    }
    cache_unlock();
}

int64_t bt_chart_window_sec(bt_timeframe_t tf)
{
    switch (tf) {
        case BT_TF_LIVE: return 6LL * 3600LL;
        case BT_TF_24H:  return 86400LL;
        case BT_TF_3D:   return 3LL * 86400LL;
        case BT_TF_5D:   return 5LL * 86400LL;
        case BT_TF_1W:   return 7LL * 86400LL;
        case BT_TF_1M:   return 30LL * 86400LL;
        case BT_TF_1Y:   return 365LL * 86400LL;
        default:         return 86400LL;
    }
}

bt_chart_span_t bt_chart_primary_span(bt_timeframe_t tf)
{
    switch (tf) {
        case BT_TF_LIVE: return BT_CHART_SPAN_SHORT; /* Live uses LIVE if available, else SHORT */
        case BT_TF_24H:
        case BT_TF_3D:
        case BT_TF_5D:
        case BT_TF_1W:   return BT_CHART_SPAN_SHORT;
        case BT_TF_1M:   return BT_CHART_SPAN_MEDIUM;
        case BT_TF_1Y:   return BT_CHART_SPAN_LONG;
        default:         return BT_CHART_SPAN_SHORT;
    }
}

int64_t bt_chart_span_ttl_sec(bt_chart_span_t span)
{
    switch (span) {
        case BT_CHART_SPAN_LIVE:   return 90LL;
        case BT_CHART_SPAN_SHORT:  return 120LL;
        case BT_CHART_SPAN_MEDIUM: return 600LL;
        case BT_CHART_SPAN_LONG:   return 600LL;
        default:                   return 120LL;
    }
}

bool bt_chart_slice_from_raw(const bt_raw_candle_t *raw, uint16_t raw_count,
                             bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out)
{
    if (!raw || raw_count < 2 || !out) return false;

    int64_t win_sec = bt_chart_window_sec(tf);
    uint32_t last_ts = raw[raw_count - 1].ts;
    uint16_t start_idx = 0;

    if (last_ts > (uint32_t)win_sec) {
        uint32_t cutoff = last_ts - (uint32_t)win_sec;
        /* Binary search for first index in [0, raw_count - 2) with ts >= cutoff */
        uint16_t lo = 0;
        uint16_t hi = (uint16_t)(raw_count - 2);
        while (lo < hi) {
            uint16_t mid = (uint16_t)(lo + ((hi - lo) >> 1));
            if (raw[mid].ts < cutoff) {
                lo = (uint16_t)(mid + 1);
            } else {
                hi = mid;
            }
        }
        if (lo < raw_count - 2 && raw[lo].ts >= cutoff) {
            start_idx = lo;
        } else if (raw[raw_count - 2].ts >= cutoff) {
            start_idx = (uint16_t)(raw_count - 2);
        } else {
            start_idx = 0;
        }
    }

    uint16_t span = (uint16_t)(raw_count - start_idx);
    if (span < 2) {
        start_idx = 0;
        span = raw_count;
    }

    uint16_t target = (span > BT_CHART_MAX_POINTS) ? BT_CHART_MAX_POINTS : span;
    float mn = 1e30f;
    float mx = -1e30f;

    out->timeframe = tf;
    out->currency = cur;
    out->count = 0;

    if (target == span) {
        /* Fast linear copy path: zero division inside loop */
        const bt_raw_candle_t *src = &raw[start_idx];
        uint16_t cnt = 0;
        for (uint16_t i = 0; i < span; i++) {
            float p = src[i].price;
            if (p <= 0.0f || !isfinite(p)) continue;
            out->prices[cnt] = p;
            out->timestamps[cnt] = (int64_t)src[i].ts;
            if (p < mn) mn = p;
            if (p > mx) mx = p;
            cnt++;
        }
        out->count = cnt;
    } else {
        uint32_t num_step = (uint32_t)(span - 1);
        uint32_t denom = (uint32_t)(target - 1);
        uint16_t cnt = 0;
        for (uint16_t i = 0; i < target; i++) {
            uint16_t src_idx = (uint16_t)(start_idx + (((uint32_t)i * num_step) / denom));
            float p = raw[src_idx].price;
            if (p <= 0.0f || !isfinite(p)) continue;
            out->prices[cnt] = p;
            out->timestamps[cnt] = (int64_t)raw[src_idx].ts;
            if (p < mn) mn = p;
            if (p > mx) mx = p;
            cnt++;
        }
        out->count = cnt;
    }

    if (out->count < 2) {
        out->valid = false;
        return false;
    }
    out->min_price = mn;
    out->max_price = mx;
    float first = out->prices[0];
    float last = out->prices[out->count - 1];
    out->delta_pct = (first > 0.0f) ? ((last - first) / first) * 100.0f : 0.0f;
    out->valid = true;
    return true;
}

void bt_chart_anchor_live_price(bt_chart_data_t *chart, double live_price, int64_t live_epoch)
{
    if (!chart || !chart->valid || chart->count < 2) return;
    if (!isfinite(live_price) || live_price <= 100.0) return;

    float lp = (float)live_price;
    uint16_t last_i = (uint16_t)(chart->count - 1);

    if (live_epoch > chart->timestamps[last_i]) {
        if (chart->count < BT_CHART_MAX_POINTS && (live_epoch - chart->timestamps[last_i]) >= 60LL) {
            chart->prices[chart->count] = lp;
            chart->timestamps[chart->count] = live_epoch;
            chart->count++;
            last_i = (uint16_t)(chart->count - 1);
        } else {
            chart->prices[last_i] = lp;
            chart->timestamps[last_i] = live_epoch;
        }
    } else {
        chart->prices[last_i] = lp;
    }

    /* Recompute exact min/max across all points (<= 96 floats, < 0.1 us) */
    float mn = chart->prices[0];
    float mx = chart->prices[0];
    const uint16_t n = chart->count;
    for (uint16_t i = 1; i < n; i++) {
        float p = chart->prices[i];
        if (p < mn) mn = p;
        if (p > mx) mx = p;
    }
    chart->min_price = mn;
    chart->max_price = mx;
    float first = chart->prices[0];
    chart->delta_pct = (first > 0.0f) ? ((lp - first) / first) * 100.0f : 0.0f;
}

static bool span_affects_tf(bt_chart_span_t span, bt_timeframe_t tf)
{
    switch (span) {
        case BT_CHART_SPAN_LIVE:
            return (tf == BT_TF_LIVE || tf == BT_TF_24H);
        case BT_CHART_SPAN_SHORT:
            return (tf == BT_TF_LIVE || tf == BT_TF_24H || tf == BT_TF_3D ||
                    tf == BT_TF_5D || tf == BT_TF_1W);
        case BT_CHART_SPAN_MEDIUM:
            return (tf == BT_TF_1M || tf == BT_TF_1W || tf == BT_TF_5D || tf == BT_TF_3D);
        case BT_CHART_SPAN_LONG:
            return (tf == BT_TF_1Y || tf == BT_TF_1M);
        default:
            return true;
    }
}

void bt_chart_cache_put_raw(bt_currency_t cur, bt_chart_span_t span,
                            const bt_raw_candle_t *candles, uint16_t count,
                            int64_t fetched_epoch)
{
    if ((unsigned)cur >= BT_CUR_COUNT || (unsigned)span >= BT_CHART_SPAN_COUNT) return;
    if (!candles || count < 2) return;
    if (!s_inited) bt_chart_cache_init();

    if (count > BT_CHART_RAW_MAX) count = BT_CHART_RAW_MAX;

    cache_lock();
    bt_cur_cache_t *cc = get_or_alloc_cur(cur);
    if (cc) {
        bt_raw_span_buf_t *rb = &cc->raw[span];
        memcpy(rb->candles, candles, (size_t)count * sizeof(bt_raw_candle_t));
        rb->count = count;
        rb->fetched_epoch = fetched_epoch;
        rb->valid = true;

        /* Invalidate affected pre-sliced entries so next get() slices fresh data */
        for (int tf = 0; tf < BT_TF_COUNT; tf++) {
            bt_sliced_entry_t *se = &cc->sliced[tf];
            if (!se->valid) continue;
            if (se->from_span == (int8_t)span || se->is_fallback ||
                span_affects_tf(span, (bt_timeframe_t)tf)) {
                se->valid = false;
            }
        }
    }
    cache_unlock();
}

void bt_chart_cache_put_sliced(bt_currency_t cur, bt_timeframe_t tf,
                               const bt_chart_data_t *chart, int64_t fetched_epoch)
{
    if ((unsigned)cur >= BT_CUR_COUNT || (unsigned)tf >= BT_TF_COUNT) return;
    if (!chart || !chart->valid || chart->count < 2) return;
    if (!s_inited) bt_chart_cache_init();

    cache_lock();
    bt_cur_cache_t *cc = get_or_alloc_cur(cur);
    if (cc) {
        bt_sliced_entry_t *se = &cc->sliced[tf];
        se->data = *chart;
        se->data.timeframe = tf;
        se->data.currency = cur;
        se->fetched_epoch = fetched_epoch;
        se->from_span = -1;
        se->is_fallback = false;
        se->valid = true;
    }
    cache_unlock();
}

static bool pick_best_span(const bt_cur_cache_t *cc, bt_timeframe_t tf,
                           bt_chart_span_t *out_span, bool *out_fallback)
{
    bt_chart_span_t order[2];
    int n = 0;

    switch (tf) {
        case BT_TF_LIVE:
            order[n++] = BT_CHART_SPAN_LIVE;
            order[n++] = BT_CHART_SPAN_SHORT;
            break;
        case BT_TF_24H:
            order[n++] = BT_CHART_SPAN_SHORT;
            order[n++] = BT_CHART_SPAN_LIVE;
            break;
        case BT_TF_3D:
        case BT_TF_5D:
        case BT_TF_1W:
            order[n++] = BT_CHART_SPAN_SHORT;
            order[n++] = BT_CHART_SPAN_MEDIUM;
            break;
        case BT_TF_1M:
            order[n++] = BT_CHART_SPAN_MEDIUM;
            order[n++] = BT_CHART_SPAN_LONG;
            break;
        case BT_TF_1Y:
            order[n++] = BT_CHART_SPAN_LONG;
            break;
        default:
            order[n++] = BT_CHART_SPAN_SHORT;
            break;
    }

    for (int i = 0; i < n; i++) {
        bt_chart_span_t sp = order[i];
        const bt_raw_span_buf_t *rb = &cc->raw[sp];
        if (!rb->valid || rb->count < 2) continue;

        /* Guard: LIVE fallback for 24H requires >= 20h coverage */
        if (tf == BT_TF_24H && sp == BT_CHART_SPAN_LIVE) {
            uint32_t cov = (rb->candles[rb->count - 1].ts > rb->candles[0].ts)
                           ? (rb->candles[rb->count - 1].ts - rb->candles[0].ts) : 0;
            if (cov < 72000u) continue;
        }

        *out_span = sp;
        /* For LIVE, both SPAN_LIVE and SPAN_SHORT are considered non-fallback primary */
        *out_fallback = (tf != BT_TF_LIVE) && (i > 0);
        return true;
    }
    return false;
}

bool bt_chart_cache_get(bt_currency_t cur, bt_timeframe_t tf,
                        double live_price, int64_t now_epoch,
                        bt_chart_data_t *out)
{
    if ((unsigned)cur >= BT_CUR_COUNT || (unsigned)tf >= BT_TF_COUNT || !out) return false;
    if (!s_inited) bt_chart_cache_init();

    bool ok = false;
    cache_lock();
    bt_cur_cache_t *cc = s_cur_cache[cur];
    if (cc) {
        bt_sliced_entry_t *se = &cc->sliced[tf];
        if (se->valid && se->data.valid && se->data.count >= 2) {
            /* Ultra-fast pre-sliced hot hit: single struct memcpy (< 5 us) */
            *out = se->data;
            ok = true;
        } else {
            bt_chart_span_t best_sp = BT_CHART_SPAN_SHORT;
            bool is_fb = false;
            if (pick_best_span(cc, tf, &best_sp, &is_fb)) {
                const bt_raw_span_buf_t *rb = &cc->raw[best_sp];
                if (bt_chart_slice_from_raw(rb->candles, rb->count, tf, cur, &se->data)) {
                    se->fetched_epoch = rb->fetched_epoch;
                    se->from_span = (int8_t)best_sp;
                    se->is_fallback = is_fb;
                    se->valid = true;
                    *out = se->data;
                    ok = true;
                }
            }
        }
    }
    cache_unlock();

    if (ok) {
        bt_chart_anchor_live_price(out, live_price, now_epoch);
    }
    return ok;
}

bool bt_chart_cache_is_fresh(bt_currency_t cur, bt_timeframe_t tf,
                             int64_t now_epoch, uint32_t ttl_mult)
{
    if ((unsigned)cur >= BT_CUR_COUNT || (unsigned)tf >= BT_TF_COUNT) return false;
    if (!s_inited) bt_chart_cache_init();
    if (ttl_mult < 1) ttl_mult = 1;

    bool fresh = false;
    cache_lock();
    const bt_cur_cache_t *cc = s_cur_cache[cur];
    if (cc) {
        bt_chart_span_t prim = bt_chart_primary_span(tf);
        int64_t ttl = bt_chart_span_ttl_sec(prim) * (int64_t)ttl_mult;

        /* Check primary raw span (or SPAN_LIVE for BT_TF_LIVE) */
        const bt_raw_span_buf_t *rb = &cc->raw[prim];
        if (tf == BT_TF_LIVE && cc->raw[BT_CHART_SPAN_LIVE].valid) {
            rb = &cc->raw[BT_CHART_SPAN_LIVE];
            ttl = bt_chart_span_ttl_sec(BT_CHART_SPAN_LIVE) * (int64_t)ttl_mult;
        }
        if (rb->valid && rb->count >= 2 &&
            rb->fetched_epoch > 0 && now_epoch >= rb->fetched_epoch &&
            (now_epoch - rb->fetched_epoch) < ttl) {
            fresh = true;
        } else {
            const bt_sliced_entry_t *se = &cc->sliced[tf];
            if (se->valid && !se->is_fallback &&
                se->fetched_epoch > 0 && now_epoch >= se->fetched_epoch &&
                (now_epoch - se->fetched_epoch) < ttl) {
                fresh = true;
            }
        }
    }
    cache_unlock();
    return fresh;
}

bool bt_chart_cache_span_needs_refresh(bt_currency_t cur, bt_chart_span_t span,
                                       int64_t now_epoch, uint32_t ttl_mult)
{
    if ((unsigned)cur >= BT_CUR_COUNT || (unsigned)span >= BT_CHART_SPAN_COUNT) return false;
    if (!s_inited) bt_chart_cache_init();
    if (ttl_mult < 1) ttl_mult = 1;

    bool need = true;
    cache_lock();
    const bt_cur_cache_t *cc = s_cur_cache[cur];
    if (cc) {
        const bt_raw_span_buf_t *rb = &cc->raw[span];
        int64_t ttl = bt_chart_span_ttl_sec(span) * (int64_t)ttl_mult;
        if (rb->valid && rb->count >= 2 &&
            rb->fetched_epoch > 0 && now_epoch >= rb->fetched_epoch &&
            (now_epoch - rb->fetched_epoch) < ttl) {
            need = false;
        }
    }
    cache_unlock();
    return need;
}

void bt_chart_cache_populate_demo(bt_currency_t cur, double spot_price, int64_t now_epoch)
{
    if ((unsigned)cur >= BT_CUR_COUNT || spot_price <= 100.0) return;
    if (!s_inited) bt_chart_cache_init();
    if (now_epoch <= 1000000LL) now_epoch = 1798459200LL;

    bt_raw_candle_t *buf = (bt_raw_candle_t *)cache_alloc_zero(sizeof(bt_raw_candle_t) * 720u);
    if (!buf) return;

    const float sp = (float)spot_price;

    /* 1. SHORT span: 720 candles @ 15m (7.5 days)
     *    Shaped so 24H has a clean ~+2.8% rally, 3D has a vivid pullback-and-rebound (~+5.4%),
     *    and the curve flows smoothly into exact spot_price at age_h = 0 (zero endpoint jump). */
    {
        const uint16_t n = 720;
        const uint32_t step = 900u;
        const uint32_t start = (uint32_t)(now_epoch - (int64_t)(n - 1) * (int64_t)step);
        const float cyc0 = 0.0065f * sinf(0.8f) + 0.0028f;
        for (uint16_t i = 0; i < n; i++) {
            float age_h = (float)(n - 1 - i) * 0.25f; /* hours before now (0..180h) */
            float trend = 1.0f - 0.00042f * age_h;
            float cyc = (0.011f * sinf(age_h * 0.14f) +
                         0.0065f * sinf(age_h * 0.37f + 0.8f) +
                         0.0028f * cosf(age_h * 0.92f)) - cyc0;
            float v = sp * (trend - 0.018f * (1.0f - expf(-age_h / 26.0f)) + cyc);
            if (i == n - 1) v = sp;
            buf[i].ts = start + (uint32_t)i * step;
            buf[i].price = v;
        }
        bt_chart_cache_put_raw(cur, BT_CHART_SPAN_SHORT, buf, n, now_epoch);
    }

    /* 2. MEDIUM span: 720 candles @ 4h (120 days -> crisp 1M) */
    {
        const uint16_t n = 720;
        const uint32_t step = 14400u;
        const uint32_t start = (uint32_t)(now_epoch - (int64_t)(n - 1) * (int64_t)step);
        for (uint16_t i = 0; i < n; i++) {
            float age_d = (float)(n - 1 - i) / 6.0f;
            float v = sp * (1.0f - 0.0024f * age_d +
                            0.045f * sinf(age_d * 0.19f) +
                            0.018f * (cosf(age_d * 0.52f) - 1.0f));
            if (i == n - 1) v = sp;
            buf[i].ts = start + (uint32_t)i * step;
            buf[i].price = v;
        }
        bt_chart_cache_put_raw(cur, BT_CHART_SPAN_MEDIUM, buf, n, now_epoch);
    }

    /* 3. LONG span: 720 candles @ 1d (2 years -> crisp 1Y) */
    {
        const uint16_t n = 720;
        const uint32_t step = 86400u;
        const uint32_t start = (uint32_t)(now_epoch - (int64_t)(n - 1) * (int64_t)step);
        for (uint16_t i = 0; i < n; i++) {
            float age_d = (float)(n - 1 - i);
            float v = sp * (0.58f + 0.42f * expf(-age_d / 320.0f) +
                            0.06f * sinf(age_d * 0.045f) +
                            0.025f * (cosf(age_d * 0.13f) - 1.0f));
            if (i == n - 1) v = sp;
            buf[i].ts = start + (uint32_t)i * step;
            buf[i].price = v;
        }
        bt_chart_cache_put_raw(cur, BT_CHART_SPAN_LONG, buf, n, now_epoch);
    }

    free(buf);
}
