#ifndef BT_CHART_CACHE_H
#define BT_CHART_CACHE_H

#include "bt_types.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Maximum raw candles stored per resolution span (Kraken OHLC returns up to 720). */
#define BT_CHART_RAW_MAX 768

typedef enum {
    BT_CHART_SPAN_LIVE   = 0, /* Optional ultra-fine (e.g. 5m x 720 = 2.5d -> sharp 6h Live) */
    BT_CHART_SPAN_SHORT  = 1, /* 15m x 720 (~7.5 days) -> slices Live, 24H, 3D, 5D, 1W */
    BT_CHART_SPAN_MEDIUM = 2, /* 240m x 720 (~120 days) -> slices 1M (fallback 3D/5D/1W) */
    BT_CHART_SPAN_LONG   = 3, /* 1440m x 720 (~2 years) -> slices 1Y (fallback 1M) */
    BT_CHART_SPAN_COUNT
} bt_chart_span_t;

/** Compact 8-byte candle (Unix epoch seconds valid until year 2106 + close price). */
typedef struct {
    uint32_t ts;
    float    price;
} bt_raw_candle_t;

/** Initialize thread-safe PSRAM-backed multi-resolution chart cache (idempotent). */
void bt_chart_cache_init(void);

/** Clear all cached raw candles and pre-sliced charts across all currencies. */
void bt_chart_cache_clear_all(void);

/** Invalidate all cached spans and pre-sliced charts for a single currency. */
void bt_chart_cache_invalidate_currency(bt_currency_t cur);

/** Return window duration in seconds for a chart timeframe. */
int64_t bt_chart_window_sec(bt_timeframe_t tf);

/** Return primary raw candle span that provides full resolution for a timeframe. */
bt_chart_span_t bt_chart_primary_span(bt_timeframe_t tf);

/** Return freshness TTL in seconds for a raw candle span. */
int64_t bt_chart_span_ttl_sec(bt_chart_span_t span);

/**
 * O(log N + K) slicer: binary-searches monotonic raw candles for the timeframe window
 * and uniformly resamples up to BT_CHART_MAX_POINTS points with exact min/max/delta_pct.
 */
bool bt_chart_slice_from_raw(const bt_raw_candle_t *raw, uint16_t raw_count,
                             bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out);

/**
 * Anchor the live spot price onto the chart tail and recompute exact min_price,
 * max_price, and delta_pct in < 0.01 ms so price, endpoint, and % delta never diverge.
 */
void bt_chart_anchor_live_price(bt_chart_data_t *chart, double live_price, int64_t live_epoch);

/** Store raw candles for (cur, span) into PSRAM cache and invalidate stale pre-slices. */
void bt_chart_cache_put_raw(bt_currency_t cur, bt_chart_span_t span,
                            const bt_raw_candle_t *candles, uint16_t count,
                            int64_t fetched_epoch);

/** Store a directly-fetched pre-sliced chart for (cur, tf) into PSRAM cache. */
void bt_chart_cache_put_sliced(bt_currency_t cur, bt_timeframe_t tf,
                               const bt_chart_data_t *chart, int64_t fetched_epoch);

/**
 * Instant chart retrieval (< 0.2 ms):
 * - Serves pre-sliced struct via memcpy (< 5 us) when hot, OR
 * - Slices from best available raw candle span (primary or allowed fallback) in O(log N + K),
 * - Anchors live_price onto the tail & recomputes exact min/max/delta_pct.
 * Returns false on cold cache miss.
 */
bool bt_chart_cache_get(bt_currency_t cur, bt_timeframe_t tf,
                        double live_price, int64_t now_epoch,
                        bt_chart_data_t *out);

/**
 * Return true if the primary span (or direct slice) for (cur, tf) is cached and
 * within its freshness TTL (scaled by ttl_mult >= 1).
 */
bool bt_chart_cache_is_fresh(bt_currency_t cur, bt_timeframe_t tf,
                             int64_t now_epoch, uint32_t ttl_mult);

/** Return true if (cur, span) is missing or older than its TTL * ttl_mult. */
bool bt_chart_cache_span_needs_refresh(bt_currency_t cur, bt_chart_span_t span,
                                       int64_t now_epoch, uint32_t ttl_mult);

/** Populate realistic multi-resolution demo candles for host tests / screenshots. */
void bt_chart_cache_populate_demo(bt_currency_t cur, double spot_price, int64_t now_epoch);

#ifdef __cplusplus
}
#endif

#endif /* BT_CHART_CACHE_H */
