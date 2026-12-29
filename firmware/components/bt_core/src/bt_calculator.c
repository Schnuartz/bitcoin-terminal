#include "bt_calculator.h"
#include "bt_format.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static double price_for_field(bt_calc_field_t field, const bt_price_data_t *price, bt_currency_t alt_cur)
{
    if (!price || !price->valid) return 0.0;
    if (field == BT_CALC_EUR) return price->price[BT_CUR_EUR];
    if (field == BT_CALC_ALT) {
        bt_currency_t c = (alt_cur == BT_CUR_EUR) ? BT_CUR_USD : alt_cur;
        return price->price[c];
    }
    return 0.0;
}

static void sync_sats_from_input(bt_calc_t *c, const bt_price_data_t *price, bt_currency_t alt_cur)
{
    if (c->input[0] == '\0') {
        c->sats = 0;
        return;
    }
    char normalized[24];
    size_t n = strlen(c->input);
    if (n >= sizeof(normalized)) n = sizeof(normalized) - 1;
    for (size_t i = 0; i < n; i++) {
        normalized[i] = (c->input[i] == ',') ? '.' : c->input[i];
    }
    normalized[n] = '\0';

    double v = strtod(normalized, NULL);
    if (v < 0.0 || !isfinite(v)) v = 0.0;

    const double max_sats_d = 2100000000000000.0;
    switch (c->active_field) {
        case BT_CALC_SAT:
            c->sats = (v >= max_sats_d) ? 2100000000000000LL : (int64_t)llround(v);
            break;
        case BT_CALC_BTC: {
            double sd = v * (double)BT_SATS_PER_BTC;
            c->sats = (sd >= max_sats_d) ? 2100000000000000LL : (int64_t)llround(sd);
            break;
        }
        case BT_CALC_EUR:
        case BT_CALC_ALT: {
            double p = price_for_field(c->active_field, price, alt_cur);
            if (p > 0.0) {
                double sd = (v / p) * (double)BT_SATS_PER_BTC;
                c->sats = (sd >= max_sats_d || !isfinite(sd)) ? 2100000000000000LL : (int64_t)llround(sd);
            } else {
                c->sats = 0;
            }
            break;
        }
    }
    if (c->sats < 0) c->sats = 0;
    if (c->sats > 2100000000000000LL) c->sats = 2100000000000000LL;
}

void bt_calc_init(bt_calc_t *c, int64_t initial_sats)
{
    if (!c) return;
    memset(c, 0, sizeof(*c));
    c->active_field = BT_CALC_SAT;
    c->sats = (initial_sats < 0) ? 0 : initial_sats;
    snprintf(c->input, sizeof(c->input), "%lld", (long long)c->sats);
    c->dirty = false;
}

void bt_calc_select_field(bt_calc_t *c, bt_calc_field_t field, const bt_price_data_t *price, bt_currency_t alt_cur)
{
    if (!c) return;
    c->active_field = field;
    double v = bt_calc_value_for(c, field, price, alt_cur);
    if (field == BT_CALC_SAT) {
        snprintf(c->input, sizeof(c->input), "%lld", (long long)c->sats);
    } else if (field == BT_CALC_BTC) {
        snprintf(c->input, sizeof(c->input), "%.8f", v);
        /* trim trailing zeros and normalize '.' -> ',' */
        size_t len = strlen(c->input);
        while (len > 1 && c->input[len - 1] == '0') c->input[--len] = '\0';
        if (len > 1 && c->input[len - 1] == '.') c->input[--len] = '\0';
        for (size_t i = 0; i < len; i++) if (c->input[i] == '.') c->input[i] = ',';
    } else {
        snprintf(c->input, sizeof(c->input), "%.2f", v);
        size_t len = strlen(c->input);
        while (len > 1 && c->input[len - 1] == '0') c->input[--len] = '\0';
        if (len > 1 && c->input[len - 1] == '.') c->input[--len] = '\0';
        for (size_t i = 0; i < len; i++) if (c->input[i] == '.') c->input[i] = ',';
    }
}

void bt_calc_press_digit(bt_calc_t *c, char ch, const bt_price_data_t *price, bt_currency_t alt_cur)
{
    if (!c) return;
    if (ch == '.') ch = ',';
    bool is_digit = (ch >= '0' && ch <= '9');
    bool is_sep = (ch == ',');
    if (!is_digit && !is_sep) return;
    if (is_sep && c->active_field == BT_CALC_SAT) return; /* integer sats only */
    if (is_sep && strchr(c->input, ',') != NULL) return;

    size_t len = strlen(c->input);
    if (len >= 16) return;

    if (!c->dirty && is_digit) {
        c->input[0] = ch;
        c->input[1] = '\0';
    } else if (len == 1 && c->input[0] == '0' && is_digit) {
        c->input[0] = ch;
    } else if (len == 0 && is_sep) {
        c->input[0] = '0';
        c->input[1] = ',';
        c->input[2] = '\0';
    } else {
        c->input[len] = ch;
        c->input[len + 1] = '\0';
    }
    c->dirty = true;
    sync_sats_from_input(c, price, alt_cur);
}

void bt_calc_press_backspace(bt_calc_t *c, const bt_price_data_t *price, bt_currency_t alt_cur)
{
    if (!c) return;
    size_t len = strlen(c->input);
    if (len > 1) {
        c->input[len - 1] = '\0';
    } else {
        c->input[0] = '0';
        c->input[1] = '\0';
    }
    c->dirty = true;
    sync_sats_from_input(c, price, alt_cur);
}

void bt_calc_press_clear(bt_calc_t *c)
{
    if (!c) return;
    c->sats = 0;
    c->input[0] = '0';
    c->input[1] = '\0';
    c->dirty = true;
}

double bt_calc_value_for(const bt_calc_t *c, bt_calc_field_t field, const bt_price_data_t *price, bt_currency_t alt_cur)
{
    if (!c) return 0.0;
    double btc = (double)c->sats / (double)BT_SATS_PER_BTC;
    switch (field) {
        case BT_CALC_BTC: return btc;
        case BT_CALC_SAT: return (double)c->sats;
        case BT_CALC_EUR:
        case BT_CALC_ALT: {
            double p = price_for_field(field, price, alt_cur);
            return btc * p;
        }
        default: return 0.0;
    }
}

void bt_calc_format_field(const bt_calc_t *c, bt_calc_field_t field, const bt_price_data_t *price,
                          bt_currency_t alt_cur, char *out, size_t out_len)
{
    if (!c || !out || out_len == 0) return;
    if (c->active_field == field && c->dirty) {
        snprintf(out, out_len, "%s", c->input[0] ? c->input : "0");
        return;
    }
    double v = bt_calc_value_for(c, field, price, alt_cur);
    switch (field) {
        case BT_CALC_BTC: {
            int64_t whole = c->sats / BT_SATS_PER_BTC;
            int64_t frac = c->sats % BT_SATS_PER_BTC;
            snprintf(out, out_len, "%lld,%08lld", (long long)whole, (long long)frac);
            break;
        }
        case BT_CALC_SAT:
            bt_fmt_int_sep(c->sats, '.', out, out_len);
            break;
        case BT_CALC_EUR:
        case BT_CALC_ALT: {
            int64_t cents = (int64_t)llround(v * 100.0);
            int64_t whole = cents / 100;
            int64_t dec = cents % 100;
            if (dec < 0) dec = -dec;
            char wb[24];
            bt_fmt_int_sep(whole, '.', wb, sizeof(wb));
            snprintf(out, out_len, "%s,%02lld", wb, (long long)dec);
            break;
        }
    }
}

void bt_calc_format_btc_stash(int64_t sats, char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    if (sats < 0) sats = 0;
    int64_t whole = sats / BT_SATS_PER_BTC;
    int64_t frac = sats % BT_SATS_PER_BTC;
    snprintf(out, out_len, "%lld.%08lld BTC", (long long)whole, (long long)frac);
}
