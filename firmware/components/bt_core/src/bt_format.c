#include "bt_format.h"
#include "bt_settings.h"
#include <stdio.h>
#include <math.h>
#include <string.h>

void bt_fmt_int_sep(int64_t val, char sep, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    bool neg = val < 0;
    uint64_t u = neg ? (uint64_t)(-(val + 1)) + 1ULL : (uint64_t)val;
    char raw[32];
    int n = snprintf(raw, sizeof(raw), "%llu", (unsigned long long)u);
    if (n <= 0) {
        snprintf(out, out_len, "0");
        return;
    }
    char tmp[48];
    int pos = 0;
    if (neg && pos < (int)sizeof(tmp) - 1) tmp[pos++] = '-';
    for (int i = 0; i < n && pos < (int)sizeof(tmp) - 1; i++) {
        if (i > 0 && ((n - i) % 3) == 0) {
            tmp[pos++] = sep;
        }
        tmp[pos++] = raw[i];
    }
    tmp[pos] = '\0';
    snprintf(out, out_len, "%s", tmp);
}

void bt_fmt_price(double price, bt_currency_t cur, bool with_symbol, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!isfinite(price) || price <= 0.0) {
        snprintf(out, out_len, "--");
        return;
    }
    char sep = (cur == BT_CUR_USD) ? ',' : '.';
    char num[32];
    bt_fmt_int_sep((int64_t)llround(price), sep, num, sizeof(num));
    if (!with_symbol) {
        snprintf(out, out_len, "%s", num);
    } else if (cur == BT_CUR_USD) {
        snprintf(out, out_len, "$%s", num);
    } else if (cur == BT_CUR_CHF) {
        snprintf(out, out_len, "CHF %s", num);
    } else {
        snprintf(out, out_len, "%s EUR", num);
    }
}

void bt_fmt_pct(double pct, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!isfinite(pct)) {
        snprintf(out, out_len, "--");
        return;
    }
    snprintf(out, out_len, "%+.1f%%", pct);
}

void bt_fmt_fee(float sat_vb, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!isfinite(sat_vb) || sat_vb < 0.0f) {
        snprintf(out, out_len, "--");
        return;
    }
    if (sat_vb < 10.0f) {
        snprintf(out, out_len, "%.1f", sat_vb);
    } else if (sat_vb < 100.0f) {
        snprintf(out, out_len, "%.1f", sat_vb);
    } else {
        snprintf(out, out_len, "%.0f", sat_vb);
    }
}

void bt_fmt_height(uint32_t height, char *out, size_t out_len)
{
    bt_fmt_int_sep((int64_t)height, '.', out, out_len);
}

void bt_fmt_moscow_time(double price, bt_currency_t cur, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!isfinite(price) || price <= 0.0) {
        snprintf(out, out_len, "--");
        return;
    }
    int64_t sats_per_fiat = (int64_t)llround(100000000.0 / price);
    char sep = (cur == BT_CUR_USD) ? ',' : '.';
    bt_fmt_int_sep(sats_per_fiat, sep, out, out_len);
}

void bt_fmt_market_cap(double mcap, bt_currency_t cur, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!isfinite(mcap) || mcap <= 0.0) {
        snprintf(out, out_len, "--");
        return;
    }
    const char *code = bt_currency_code(cur);
    if (mcap >= 1e12) {
        snprintf(out, out_len, "%.2f T %s", mcap / 1e12, code);
    } else if (mcap >= 1e9) {
        snprintf(out, out_len, "%.0f B %s", mcap / 1e9, code);
    } else {
        snprintf(out, out_len, "%.0f M %s", mcap / 1e6, code);
    }
}

void bt_fmt_hashrate_ghs(float ghs, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (!isfinite(ghs) || ghs <= 0.0f) {
        snprintf(out, out_len, "0 GH/s");
        return;
    }
    if (ghs >= 1000.0f) {
        snprintf(out, out_len, "%.2f TH/s", ghs / 1000.0f);
    } else {
        snprintf(out, out_len, "%.0f GH/s", ghs);
    }
}

void bt_fmt_age(int64_t ts_epoch, int64_t now_epoch, bool english, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (ts_epoch <= 0 || now_epoch <= ts_epoch) {
        snprintf(out, out_len, english ? "just now" : "gerade eben");
        return;
    }
    int64_t diff = now_epoch - ts_epoch;
    if (diff < 60) {
        snprintf(out, out_len, english ? "%llds ago" : "vor %lld Sek", (long long)diff);
    } else if (diff < 3600) {
        snprintf(out, out_len, english ? "%lldm ago" : "vor %lld Min", (long long)(diff / 60));
    } else {
        snprintf(out, out_len, english ? "%lldh ago" : "vor %lld Std", (long long)(diff / 3600));
    }
}

void bt_fmt_tz_delta(int local_offset_min, int target_offset_min, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    int delta_min = target_offset_min - local_offset_min;
    int hours = delta_min / 60;
    int mins = (delta_min < 0 ? -delta_min : delta_min) % 60;
    if (mins == 0) {
        snprintf(out, out_len, "%+dh", hours);
    } else {
        snprintf(out, out_len, "%+d:%02dh", hours, mins);
    }
}

bool bt_tz_is_daytime(int hour_local)
{
    return (hour_local >= 6 && hour_local < 20);
}

void bt_touch_map_coords(uint16_t raw_x, uint16_t raw_y, bool rot_180, uint16_t *out_x, uint16_t *out_y)
{
    uint16_t px = (raw_x > 479) ? 479 : raw_x;
    uint16_t py = (raw_y > 799) ? 799 : raw_y;
    uint16_t lx, ly;
    if (!rot_180) {
        /* Inverse of ESP_LV_ADAPTER_ROTATE_90 (dx = 479 - gy, dy = gx) */
        lx = py;
        ly = (uint16_t)(479u - px);
    } else {
        /* Inverse of ESP_LV_ADAPTER_ROTATE_270 (dx = gy, dy = 799 - gx) */
        lx = (uint16_t)(799u - py);
        ly = px;
    }
    if (out_x) *out_x = lx;
    if (out_y) *out_y = ly;
}
