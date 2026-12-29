#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_calculator.h"
#include "bt_settings.h"
#include "bt_state.h"
#include "bt_audio.h"
#include <stdio.h>
#include <stdlib.h>

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_rows[4] = { 0 };
static lv_obj_t *s_row_vals[4] = { 0 };
static lv_obj_t *s_row_tags[4] = { 0 };
static lv_obj_t *s_saved_lbl = NULL;

static bt_calc_t s_calc;
static bool s_calc_init = false;
static bt_state_t *s_last_st = NULL;
static bt_settings_t *s_last_cfg = NULL;

static bool ensure_calc_cache(void)
{
    if (!s_last_st) s_last_st = calloc(1, sizeof(*s_last_st));
    if (!s_last_cfg) s_last_cfg = calloc(1, sizeof(*s_last_cfg));
    return (s_last_st != NULL && s_last_cfg != NULL);
}

static void update_rows(void)
{
    if (!s_rows[0] || !ensure_calc_cache()) return;
    bt_currency_t alt = (s_last_cfg->secondary_currency == BT_CUR_EUR) ? BT_CUR_USD : s_last_cfg->secondary_currency;
    const char *tags[4] = { "BTC", "SAT", "EUR", bt_currency_code(alt) };
    char buf[64];

    for (int i = 0; i < 4; i++) {
        bool act = ((int)s_calc.active_field == i);
        lv_obj_set_style_border_color(s_rows[i], bt_col(act ? BT_COL_AMBER : BT_COL_BORDER), 0);
        lv_obj_set_style_border_width(s_rows[i], act ? 2 : 1, 0);
        lv_obj_set_style_bg_color(s_rows[i], bt_col(act ? BT_COL_AMBER_DIM : BT_COL_CARD), 0);
        lv_label_set_text(s_row_tags[i], tags[i]);
        lv_obj_set_style_text_color(s_row_tags[i], bt_col(act ? BT_COL_AMBER : BT_COL_TEXT_DIM), 0);
        bt_calc_format_field(&s_calc, (bt_calc_field_t)i, &s_last_st->price, alt, buf, sizeof(buf));
        lv_label_set_text(s_row_vals[i], buf);
    }

    char sb[40];
    bt_calc_format_btc_stash(s_last_cfg->saved_sats, sb, sizeof(sb));
    snprintf(buf, sizeof(buf), "gespeichert: %s", sb);
    lv_label_set_text(s_saved_lbl, buf);
}

static void on_row_click(lv_event_t *e)
{
    if (!ensure_calc_cache()) return;
    bt_calc_field_t f = (bt_calc_field_t)(intptr_t)lv_event_get_user_data(e);
    bt_currency_t alt = (s_last_cfg->secondary_currency == BT_CUR_EUR) ? BT_CUR_USD : s_last_cfg->secondary_currency;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_calc_select_field(&s_calc, f, &s_last_st->price, alt);
    update_rows();
}

static void on_key_click(lv_event_t *e)
{
    if (!ensure_calc_cache()) return;
    char ch = (char)(intptr_t)lv_event_get_user_data(e);
    bt_currency_t alt = (s_last_cfg->secondary_currency == BT_CUR_EUR) ? BT_CUR_USD : s_last_cfg->secondary_currency;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    if (ch == '<') bt_calc_press_backspace(&s_calc, &s_last_st->price, alt);
    else if (ch == 'C') bt_calc_press_clear(&s_calc);
    else bt_calc_press_digit(&s_calc, ch, &s_last_st->price, alt);
    update_rows();
}

static void on_save_click(lv_event_t *e)
{
    (void)e;
    if (!ensure_calc_cache()) return;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_state_get_settings(s_last_cfg);
    s_last_cfg->saved_sats = s_calc.sats;
    bt_state_set_settings(s_last_cfg, true);
    update_rows();
}

lv_obj_t *bt_scr_calc_create(void)
{
    s_scr = bt_ui_make_screen();
    bt_ui_make_label(s_scr, "SATS RECHNER", BT_FONT_XL, BT_COL_AMBER, 24, 34);

    /* Left column: 4 conversion rows + save button */
    const char *tags[4] = { "BTC", "SAT", "EUR", "USD" };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *r = bt_ui_make_card(s_scr, 24, 80 + i * 74, 376, 64);
        s_row_tags[i] = bt_ui_make_label(r, tags[i], BT_FONT_LG, BT_COL_TEXT_DIM, 18, 20);
        s_row_vals[i] = bt_ui_make_label(r, "0", BT_FONT_XXL, BT_COL_TEXT, 96, 16);
        lv_obj_set_width(s_row_vals[i], 262);
        lv_obj_set_style_text_align(s_row_vals[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_row_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_rows[i] = r;
    }

    bt_ui_make_pill_btn(s_scr, "SPEICHERN", 24, 382, 376, 46, true, on_save_click, NULL);
    s_saved_lbl = bt_ui_make_label(s_scr, "gespeichert: 0.02100000 BTC", BT_FONT_SM, BT_COL_TEXT_DIM, 24, 438);

    /* Right column: clickable keypad container so stray taps between keys don't flip pages (M6) */
    lv_obj_t *kp = lv_obj_create(s_scr);
    lv_obj_set_pos(kp, 416, 72);
    lv_obj_set_size(kp, 372, 390);
    lv_obj_set_style_bg_opa(kp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(kp, 0, 0);
    lv_obj_set_style_pad_all(kp, 0, 0);
    lv_obj_clear_flag(kp, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(kp, LV_OBJ_FLAG_CLICKABLE);

    const int kx0 = 8, ky0 = 8, kw = 80, kh = 84, kg = 12;
    const char keys[4][4] = {
        { '7', '8', '9', '<' },
        { '4', '5', '6', 'C' },
        { '1', '2', '3', 0   },
        { '0', 0,   ',', 0   }
    };
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            char ch = keys[row][col];
            if (ch == 0) continue;
            int w = kw, h = kh;
            int x = kx0 + col * (kw + kg);
            int y = ky0 + row * (kh + kg);
            if (ch == '0') w = kw * 2 + kg;          /* wide 0 */
            if (ch == 'C') h = kh * 3 + kg * 2;      /* tall C */

            const char *lbl = (ch == '<') ? LV_SYMBOL_BACKSPACE : NULL;
            char single[2] = { ch, '\0' };
            lv_obj_t *b = lv_button_create(kp);
            lv_obj_set_pos(b, x, y);
            lv_obj_set_size(b, w, h);
            lv_obj_set_style_bg_color(b, bt_col(ch == 'C' ? BT_COL_AMBER_DIM : BT_COL_CARD), 0);
            lv_obj_set_style_bg_color(b, bt_col(BT_COL_AMBER), LV_STATE_PRESSED);
            lv_obj_set_style_border_color(b, bt_col(ch == 'C' ? BT_COL_AMBER : BT_COL_BORDER), 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_shadow_width(b, 0, 0);
            lv_obj_set_ext_click_area(b, 6);

            lv_obj_t *tl = lv_label_create(b);
            lv_label_set_text(tl, lbl ? lbl : single);
            lv_obj_set_style_text_font(tl, BT_FONT_XXL, 0);
            lv_obj_set_style_text_color(tl, bt_col(ch == 'C' ? BT_COL_AMBER : BT_COL_TEXT), 0);
            lv_obj_center(tl);
            lv_obj_add_event_cb(b, on_key_click, LV_EVENT_CLICKED, (void *)(intptr_t)ch);
        }
    }

    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_calc_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg || !ensure_calc_cache()) return;
    *s_last_st = *st;
    *s_last_cfg = *cfg;
    if (!s_calc_init) {
        bt_calc_init(&s_calc, cfg->saved_sats);
        s_calc_init = true;
    }
    update_rows();
}
