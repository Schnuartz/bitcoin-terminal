#ifndef BT_CALCULATOR_H
#define BT_CALCULATOR_H

#include "bt_types.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_SATS_PER_BTC 100000000LL

typedef enum {
    BT_CALC_BTC = 0,
    BT_CALC_SAT = 1,
    BT_CALC_EUR = 2,
    BT_CALC_ALT = 3   /* USD or CHF depending on user setting */
} bt_calc_field_t;

typedef struct {
    bt_calc_field_t active_field;
    char input[24];
    int64_t sats;     /* authoritative exact 64-bit integer satoshi amount */
    bool dirty;
} bt_calc_t;

void bt_calc_init(bt_calc_t *c, int64_t initial_sats);
void bt_calc_select_field(bt_calc_t *c, bt_calc_field_t field, const bt_price_data_t *price, bt_currency_t alt_cur);
void bt_calc_press_digit(bt_calc_t *c, char ch, const bt_price_data_t *price, bt_currency_t alt_cur);
void bt_calc_press_backspace(bt_calc_t *c, const bt_price_data_t *price, bt_currency_t alt_cur);
void bt_calc_press_clear(bt_calc_t *c);

/** Compute display value in a given field from exact integer sats. */
double bt_calc_value_for(const bt_calc_t *c, bt_calc_field_t field, const bt_price_data_t *price, bt_currency_t alt_cur);

/** Format a field row cleanly for display. */
void bt_calc_format_field(const bt_calc_t *c, bt_calc_field_t field, const bt_price_data_t *price,
                          bt_currency_t alt_cur, char *out, size_t out_len);

/** Format satoshis as BTC string with 8 decimal places (e.g. "0.02500000 BTC"). */
void bt_calc_format_btc_stash(int64_t sats, char *out, size_t out_len);

#ifdef __cplusplus
}
#endif

#endif /* BT_CALCULATOR_H */
