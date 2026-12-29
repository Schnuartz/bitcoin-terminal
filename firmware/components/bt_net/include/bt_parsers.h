#ifndef BT_PARSERS_H
#define BT_PARSERS_H

#include "bt_types.h"
#include "bt_chart_cache.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Parse mempool.space `/api/v1/prices` JSON -> updates EUR/USD/CHF prices. */
bool bt_parse_mempool_prices(const char *json, bt_price_data_t *out);

/** Parse CoinGecko `/api/v3/simple/price?ids=bitcoin&vs_currencies=eur,usd,chf&include_24hr_change=true&include_market_cap=true&include_24hr_vol=true`. */
bool bt_parse_coingecko_price(const char *json, bt_price_data_t *out);

/** Parse CoinGecko `/api/v3/coins/bitcoin/market_chart` JSON -> resamples into BT_CHART_MAX_POINTS. */
bool bt_parse_coingecko_chart(const char *json, bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out);

/** Zero-alloc single-pass CoinGecko market_chart raw candle parser -> fills up to max_out candles. */
uint16_t bt_parse_coingecko_chart_raw(const char *json, bt_raw_candle_t *out, uint16_t max_out);

/** Parse Kraken `/0/public/Ticker?pair=XBTEUR,XBTUSD,XBTCHF` JSON (zero-alloc single-pass). */
bool bt_parse_kraken_ticker(const char *json, bt_price_data_t *out);

/** Parse Kraken `/0/public/OHLC?pair=...` JSON -> resamples into BT_CHART_MAX_POINTS (zero-alloc). */
bool bt_parse_kraken_ohlc(const char *json, bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *out);

/** Zero-alloc single-pass Kraken OHLC raw candle parser -> fills up to max_out candles. */
uint16_t bt_parse_kraken_ohlc_raw(const char *json, bt_raw_candle_t *out, uint16_t max_out);

/** Parse mempool.space `/api/v1/historical-price?timestamp=...` JSON -> computes 7D % change for EUR/USD/CHF. */
bool bt_parse_mempool_hist_7d(const char *json, bt_price_data_t *out);

/** Parse mempool.space `/api/v1/blocks` JSON array (latest mined blocks). */
bool bt_parse_mempool_blocks(const char *json, bt_mempool_data_t *out);

/** Parse mempool.space `/api/v1/fees/mempool-blocks` JSON array (projected blocks). */
bool bt_parse_mempool_projected(const char *json, bt_mempool_data_t *out);

/** Parse mempool.space `/api/v1/fees/recommended` JSON object (supports decimal sat/vB). */
bool bt_parse_mempool_fees(const char *json, bt_fees_t *out);

/** Parse mempool.space `/api/v1/difficulty-adjustment` JSON object. */
bool bt_parse_difficulty_adj(const char *json, bt_difficulty_t *out);

/** Parse mempool.space `/api/v1/mining/hashrate/3m` JSON object. */
bool bt_parse_hashrate_3m(const char *json, bt_mempool_data_t *out);

/** Parse mempool.space `/api/v1/mining/pools/1w` JSON object. */
bool bt_parse_mining_pools(const char *json, bt_mempool_data_t *out);

/** Compute circulating supply & halving countdown from exact block height. */
void bt_compute_halving_stats(uint32_t tip_height, int64_t now_epoch, bt_mempool_data_t *out);

/** Parse `https://api.alternative.me/fng/?limit=31` JSON object. */
bool bt_parse_fear_greed(const char *json, bt_fng_data_t *out);

/** Parse Bitaxe AxeOS `/api/system/info` JSON object. */
bool bt_parse_bitaxe_info(const char *json, const char *ip, bt_bitaxe_info_t *out);

/** Parse GitHub `/releases/latest` JSON and compare semver against current_version. */
bool bt_parse_github_release(const char *json, const char *current_version, bt_ota_status_t *out);

/** Compare two semantic versions ("1.2.3" or "v1.2.3"). Returns >0 if a>b, 0 if equal, <0 if a<b. */
int bt_semver_compare(const char *a, const char *b);

/** Parse Bitcoin Core JSON-RPC `getblockchaininfo` result. */
bool bt_parse_rpc_blockchain_info(const char *json, bt_own_node_data_t *out);

/** Parse Bitcoin Core JSON-RPC `getnetworkinfo` result. */
bool bt_parse_rpc_network_info(const char *json, bt_own_node_data_t *out);

/** Parse Bitcoin Core JSON-RPC `getmempoolinfo` result. */
bool bt_parse_rpc_mempool_info(const char *json, bt_own_node_data_t *out);

#ifdef __cplusplus
}
#endif

#endif /* BT_PARSERS_H */
