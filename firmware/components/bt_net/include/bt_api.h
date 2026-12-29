#ifndef BT_API_H
#define BT_API_H

#include "bt_types.h"
#include "bt_chart_cache.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Configure SNTP with POSIX timezone string. */
void bt_sntp_init(const char *tz_posix);

/** Update local POSIX timezone string cleanly. */
void bt_sntp_set_tz(const char *tz_posix);

/** Fetch BTC prices + 24h change + market cap + 7D delta (CoinGecko/mempool metadata). */
bool bt_api_fetch_price(bt_price_data_t *out);

/** Fast live spot ticker (Kraken-first ~875B keep-alive, fallback mempool/CoinGecko). */
bool bt_api_fetch_price_fast(bt_price_data_t *out);

/** Fetch raw multi-timeframe OHLC candle bundle (Kraken-first keep-alive, CoinGecko fallback). */
bool bt_api_fetch_chart_bundle(bt_currency_t cur, bt_chart_span_t span,
                               bt_raw_candle_t *out, uint16_t max_out, uint16_t *out_count);

/** Fetch historical price chart for timeframe & currency (Kraken-first, CoinGecko fallback). */
bool bt_api_fetch_chart(bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out);

/** Reset persistent HTTP keep-alive handles (call on Wi-Fi reconnect/disconnect). */
void bt_api_reset_keepalive(void);

/** Fast mempool poll: latest blocks, projected blocks, recommended fees. */
bool bt_api_fetch_mempool_fast(const char *base_url, bt_mempool_data_t *out);

/** Slow mempool poll: difficulty adjustment, hashrate 3M, mining pools 1w. */
bool bt_api_fetch_mempool_slow(const char *base_url, bt_mempool_data_t *out);

/** Fetch Fear & Greed index (today, yesterday, week, month). */
bool bt_api_fetch_fng(bt_fng_data_t *out);

/** Fetch single Bitaxe AxeOS miner telemetry via local HTTP. */
bool bt_api_fetch_bitaxe(const char *host, bt_bitaxe_info_t *out);

/** Fetch own node telemetry (local Mempool API and/or Bitcoin Core JSON-RPC). */
bool bt_api_fetch_own_node(const bt_settings_t *cfg, bt_own_node_data_t *out);

/** Check GitHub latest release for OTA update availability. */
bool bt_api_check_ota(bt_ota_status_t *out);

#ifdef __cplusplus
}
#endif

#endif /* BT_API_H */
