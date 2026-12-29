#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_format.h"
#include "bt_settings.h"
#include "bt_state.h"
#include "bt_audio.h"
#include "bt_calendar.h"
#include <stdio.h>
#include <stdlib.h>

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_single_box = NULL;
static lv_obj_t *s_split_box = NULL;

/* Single mode */
static lv_obj_t *s_price_big = NULL;
static lv_obj_t *s_pair_lbl = NULL;
static lv_obj_t *s_d24_lbl = NULL;
static lv_obj_t *s_d7d_lbl = NULL;
static lv_obj_t *s_clock_lbl = NULL;
static lv_obj_t *s_date_lbl = NULL;
static lv_obj_t *s_anniv_pill = NULL;
static lv_obj_t *s_anniv_lbl = NULL;
static lv_obj_t *s_moscow_lbl = NULL;
static lv_obj_t *s_blk_lbl = NULL;

/* Split mode */
static lv_obj_t *s_sp_cur[2] = { 0 };
static lv_obj_t *s_sp_val[2] = { 0 };
static lv_obj_t *s_sp_d24[2] = { 0 };
static lv_obj_t *s_sp_msc[2] = { 0 };

static void on_toggle_split(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bool split = false;
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) {
        bt_state_get_settings(cfg);
        cfg->split_screen = !cfg->split_screen;
        split = cfg->split_screen;
        bt_state_set_settings(cfg, true);
        free(cfg);
    }
    bt_scr_price_set_split(split);
}

lv_obj_t *bt_scr_price_create(void)
{
    s_scr = bt_ui_make_screen();

    /* SINGLE MODE */
    s_single_box = lv_obj_create(s_scr);
    lv_obj_set_pos(s_single_box, 0, 28);
    lv_obj_set_size(s_single_box, BT_SCR_W, BT_SCR_H - 28);
    lv_obj_set_style_bg_opa(s_single_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_single_box, 0, 0);
    lv_obj_set_style_pad_all(s_single_box, 0, 0);
    lv_obj_clear_flag(s_single_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    /* Accent top line & corner frame around main stage */
    lv_obj_t *hero_card = bt_ui_make_card(s_single_box, 30, 28, 740, 276);
    bt_ui_add_brackets(hero_card, BT_COL_AMBER, 20, 3);

    s_pair_lbl = bt_ui_make_label(hero_card, "BTC / EUR", BT_FONT_XL, BT_COL_AMBER, 30, 24);

    s_d24_lbl = bt_ui_make_label(hero_card, "24H +2.8%", BT_FONT_LG, BT_COL_GREEN, 390, 26);
    s_d7d_lbl = bt_ui_make_label(hero_card, "7D +6.2%", BT_FONT_LG, BT_COL_GREEN, 570, 26);

    /* Giant BTC Price — Montserrat 48 cleanly scaled 2.2x centered */
    s_price_big = lv_label_create(hero_card);
    lv_label_set_text(s_price_big, "89.420");
    lv_obj_set_style_text_font(s_price_big, BT_FONT_MEGA, 0);
    lv_obj_set_style_text_color(s_price_big, bt_col(BT_COL_TEXT), 0);
    lv_obj_set_style_transform_scale(s_price_big, 580, 0); /* ~2.26x -> ~108px tall numerals! */
    lv_obj_set_style_transform_pivot_x(s_price_big, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(s_price_big, LV_PCT(50), 0);
    lv_obj_align(s_price_big, LV_ALIGN_CENTER, 0, 12);

    /* Subtle split toggle chip in corner (clean 14px bottom margin above y=480) */
    bt_ui_make_pill_btn(s_single_box, "SPLIT", 698, 406, 72, 32, false, on_toggle_split, NULL);

    /* Anniversary badge (Bitcoin Calendar) */
    s_anniv_pill = lv_obj_create(s_single_box);
    lv_obj_set_pos(s_anniv_pill, 30, 326);
    lv_obj_set_size(s_anniv_pill, 410, 42);
    lv_obj_set_style_bg_color(s_anniv_pill, bt_col(BT_COL_AMBER_DIM), 0);
    lv_obj_set_style_border_color(s_anniv_pill, bt_col(BT_COL_AMBER), 0);
    lv_obj_set_style_border_width(s_anniv_pill, 1, 0);
    lv_obj_set_style_radius(s_anniv_pill, 8, 0);
    lv_obj_set_style_pad_all(s_anniv_pill, 0, 0);
    lv_obj_clear_flag(s_anniv_pill, LV_OBJ_FLAG_SCROLLABLE);
    s_anniv_lbl = bt_ui_make_label(s_anniv_pill, "17 J. | Genesis Block", BT_FONT_MD, BT_COL_AMBER, 16, 11);
    lv_obj_set_width(s_anniv_lbl, 380);
    lv_label_set_long_mode(s_anniv_lbl, LV_LABEL_LONG_DOT);

    /* Bottom meta cards: Moscow Time + Block Height */
    lv_obj_t *mcard = bt_ui_make_card(s_single_box, 30, 384, 200, 62);
    bt_ui_make_label(mcard, "MOSCOW TIME", BT_FONT_XS, BT_COL_TEXT_MUT, 14, 9);
    s_moscow_lbl = bt_ui_make_label(mcard, "1.118 sats/EUR", BT_FONT_LG, BT_COL_TEXT, 14, 28);

    lv_obj_t *bcard = bt_ui_make_card(s_single_box, 244, 384, 196, 62);
    bt_ui_make_label(bcard, "BLOCK HEIGHT", BT_FONT_XS, BT_COL_TEXT_MUT, 14, 9);
    s_blk_lbl = bt_ui_make_label(bcard, "#981.992", BT_FONT_LG, BT_COL_TEXT, 14, 28);

    /* Clock + date bottom-right */
    s_clock_lbl = bt_ui_make_label(s_single_box, "12:00", BT_FONT_MEGA, BT_COL_TEXT, 480, 322);
    lv_obj_set_width(s_clock_lbl, 290);
    lv_obj_set_style_text_align(s_clock_lbl, LV_TEXT_ALIGN_RIGHT, 0);

    s_date_lbl = bt_ui_make_label(s_single_box, "Mo, 28. Dez 2026", BT_FONT_MD, BT_COL_TEXT_DIM, 480, 378);
    lv_obj_set_width(s_date_lbl, 290);
    lv_obj_set_style_text_align(s_date_lbl, LV_TEXT_ALIGN_RIGHT, 0);

    /* SPLIT-SCREEN MODE */
    s_split_box = lv_obj_create(s_scr);
    lv_obj_set_pos(s_split_box, 0, 28);
    lv_obj_set_size(s_split_box, BT_SCR_W, BT_SCR_H - 28);
    lv_obj_set_style_bg_opa(s_split_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_split_box, 0, 0);
    lv_obj_set_style_pad_all(s_split_box, 0, 0);
    lv_obj_clear_flag(s_split_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < 2; i++) {
        int x = 28 + i * 380;
        lv_obj_t *card = bt_ui_make_card(s_split_box, x, 36, 364, 340);
        bt_ui_add_brackets(card, i == 0 ? BT_COL_AMBER : BT_COL_BLUE, 18, 3);
        s_sp_cur[i] = bt_ui_make_label(card, i == 0 ? "BTC / EUR" : "BTC / USD",
                                       BT_FONT_XL, i == 0 ? BT_COL_AMBER : BT_COL_BLUE, 24, 24);
        s_sp_val[i] = lv_label_create(card);
        lv_label_set_text(s_sp_val[i], i == 0 ? "89.420" : "$96,850");
        lv_obj_set_style_text_font(s_sp_val[i], BT_FONT_MEGA, 0);
        lv_obj_set_style_text_color(s_sp_val[i], bt_col(BT_COL_TEXT), 0);
        lv_obj_set_style_transform_scale(s_sp_val[i], 360, 0);
        lv_obj_set_style_transform_pivot_x(s_sp_val[i], LV_PCT(50), 0);
        lv_obj_set_style_transform_pivot_y(s_sp_val[i], LV_PCT(50), 0);
        lv_obj_align(s_sp_val[i], LV_ALIGN_CENTER, 0, -6);

        s_sp_d24[i] = bt_ui_make_label(card, "24H +2.8%", BT_FONT_XL, BT_COL_GREEN, 24, 244);
        s_sp_msc[i] = bt_ui_make_label(card, "1.118 sats / EUR", BT_FONT_MD, BT_COL_TEXT_DIM, 24, 286);
    }
    bt_ui_make_pill_btn(s_split_box, "SINGLE", 686, 404, 84, 36, true, on_toggle_split, NULL);
    lv_obj_add_flag(s_split_box, LV_OBJ_FLAG_HIDDEN);

    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_price_set_split(bool split)
{
    if (!s_single_box || !s_split_box) return;
    if (split) {
        lv_obj_add_flag(s_single_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_split_box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(s_single_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_split_box, LV_OBJ_FLAG_HIDDEN);
    }
}

void bt_scr_price_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg) return;
    bt_scr_price_set_split(cfg->split_screen);

    char buf[64], pbuf[32], d1[16], d2[16];
    bt_currency_t c1 = cfg->currency;
    bt_currency_t c2 = cfg->secondary_currency;
    if (c2 == c1) c2 = (c1 == BT_CUR_EUR) ? BT_CUR_USD : BT_CUR_EUR;

    bt_fmt_price(st->price.price[c1], c1, (c1 == BT_CUR_USD), pbuf, sizeof(pbuf));
    lv_label_set_text(s_price_big, pbuf);
    snprintf(buf, sizeof(buf), "BTC / %s", bt_currency_code(c1));
    lv_label_set_text(s_pair_lbl, buf);

    double ch24 = st->price.change_24h_pct[c1];
    double ch7d = st->price.change_7d_pct[c1];
    bt_fmt_pct(ch24, d1, sizeof(d1));
    bt_fmt_pct(ch7d, d2, sizeof(d2));
    snprintf(buf, sizeof(buf), "24H %s", d1);
    lv_label_set_text(s_d24_lbl, buf);
    lv_obj_set_style_text_color(s_d24_lbl, bt_col(ch24 >= 0 ? BT_COL_GREEN : BT_COL_RED), 0);
    snprintf(buf, sizeof(buf), "7D %s", d2);
    lv_label_set_text(s_d7d_lbl, buf);
    lv_obj_set_style_text_color(s_d7d_lbl, bt_col(ch7d >= 0 ? BT_COL_GREEN : BT_COL_RED), 0);

    char ms[24];
    bt_fmt_moscow_time(st->price.price[c1], c1, ms, sizeof(ms));
    snprintf(buf, sizeof(buf), "%s sats/%s", ms, bt_currency_code(c1));
    lv_label_set_text(s_moscow_lbl, buf);

    char hb[24];
    bt_fmt_height(st->mempool.tip_height, hb, sizeof(hb));
    snprintf(buf, sizeof(buf), "#%s", hb);
    lv_label_set_text(s_blk_lbl, buf);

    char hhmm[12], ds[32];
    int hh, mm, mo, da, yr;
    bt_ui_format_clock_now(st->sys.now_epoch, cfg->cities[0].utc_offset_min,
                           (cfg->language[0] == 'e'), hhmm, sizeof(hhmm), ds, sizeof(ds),
                           &hh, &mm, &mo, &da, &yr);
    lv_label_set_text(s_clock_lbl, hhmm);
    lv_label_set_text(s_date_lbl, ds);

    const bt_calendar_event_t *ev = bt_calendar_find_date(mo, da);
    int days_until = 0;
    if (!ev) ev = bt_calendar_next_event(mo, da, &days_until);
    bt_calendar_format(ev, yr, (cfg->language[0] == 'e'), buf, sizeof(buf));
    if (days_until > 0) {
        char nb[128];
        snprintf(nb, sizeof(nb), "In %dT | %s", days_until, buf);
        lv_label_set_text(s_anniv_lbl, nb);
    } else {
        lv_label_set_text(s_anniv_lbl, buf);
    }

    /* Split screen values */
    bt_currency_t sc[2] = { c1, c2 };
    for (int i = 0; i < 2; i++) {
        snprintf(buf, sizeof(buf), "BTC / %s", bt_currency_code(sc[i]));
        lv_label_set_text(s_sp_cur[i], buf);
        bt_fmt_price(st->price.price[sc[i]], sc[i], (sc[i] == BT_CUR_USD), pbuf, sizeof(pbuf));
        lv_label_set_text(s_sp_val[i], pbuf);
        bt_fmt_pct(st->price.change_24h_pct[sc[i]], d1, sizeof(d1));
        snprintf(buf, sizeof(buf), "24H %s", d1);
        lv_label_set_text(s_sp_d24[i], buf);
        lv_obj_set_style_text_color(s_sp_d24[i],
            bt_col(st->price.change_24h_pct[sc[i]] >= 0 ? BT_COL_GREEN : BT_COL_RED), 0);
        bt_fmt_moscow_time(st->price.price[sc[i]], sc[i], ms, sizeof(ms));
        snprintf(buf, sizeof(buf), "%s sats / %s", ms, bt_currency_code(sc[i]));
        lv_label_set_text(s_sp_msc[i], buf);
    }
}
