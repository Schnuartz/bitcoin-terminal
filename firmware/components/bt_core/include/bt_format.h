#ifndef BT_FORMAT_H
#define BT_FORMAT_H

#include "bt_types.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Format integer with thousands separator ('.' for DE/EUR/CHF, ',' for USD). */
void bt_fmt_int_sep(int64_t val, char sep, char *out, size_t out_len);

/** Format BTC price cleanly (e.g. "92.450" or "$96,420" or "CHF 84.190"). */
void bt_fmt_price(double price, bt_currency_t cur, bool with_symbol, char *out, size_t out_len);

/** Format signed percent delta (e.g. "+2.4%" or "-1.3%"). */
void bt_fmt_pct(double pct, char *out, size_t out_len);

/** Format fee rate with crisp decimals (e.g. "4.2" or "18.5" or "0.8"). */
void bt_fmt_fee(float sat_vb, char *out, size_t out_len);

/** Format block height with thousands separator ("981.992" or "981992"). */
void bt_fmt_height(uint32_t height, char *out, size_t out_len);

/** Format Moscow Time (sats per 1 unit of fiat). */
void bt_fmt_moscow_time(double price, bt_currency_t cur, char *out, size_t out_len);

/** Format large fiat amount (e.g. "1.91 T EUR" or "2.05 T USD"). */
void bt_fmt_market_cap(double mcap, bt_currency_t cur, char *out, size_t out_len);

/** Format Bitaxe hashrate from GH/s -> "1.24 TH/s" or "580 GH/s". */
void bt_fmt_hashrate_ghs(float ghs, char *out, size_t out_len);

/** Format relative age ("vor 4 Min" / "4m ago"). */
void bt_fmt_age(int64_t ts_epoch, int64_t now_epoch, bool english, char *out, size_t out_len);

/** Format relative UTC offset delta string ("+0h", "-6h", "+8h"). */
void bt_fmt_tz_delta(int local_offset_min, int target_offset_min, char *out, size_t out_len);

/** Check if a given UTC epoch/hour+offset corresponds to daytime (06:00..19:59). */
bool bt_tz_is_daytime(int hour_local);

/**
 * Transform GT911 native portrait touch coords (0..479, 0..799) to LVGL landscape (0..799, 0..479).
 * Matches exact inverse of esp_lv_adapter display_bridge_common.c ROTATE_90 / ROTATE_270.
 */
void bt_touch_map_coords(uint16_t raw_x, uint16_t raw_y, bool rot_180, uint16_t *out_x, uint16_t *out_y);

#ifdef __cplusplus
}
#endif

#endif /* BT_FORMAT_H */
