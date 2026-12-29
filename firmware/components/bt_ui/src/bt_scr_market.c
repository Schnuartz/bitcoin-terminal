#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_format.h"
#include "bt_settings.h"
#include <stdio.h>

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_fg_arc = NULL;
static lv_obj_t *s_fg_score = NULL;
static lv_obj_t *s_fg_label = NULL;
static lv_obj_t *s_fg_hist[3] = { 0 };

static lv_obj_t *s_moscow_val = NULL;
static lv_obj_t *s_moscow_sub = NULL;
static lv_obj_t *s_mcap_val = NULL;
static lv_obj_t *s_supply_val = NULL;
static lv_obj_t *s_supply_bar = NULL;
static lv_obj_t *s_supply_sub = NULL;

static int32_t s_fg_target = 50;
static bool s_fg_valid = false;
static int32_t s_sup_target = 0;
static bool s_mkt_anim_running = false;

static void market_apply_progress(int32_t v)
{
    if (v < 0) v = 0;
    if (v > 1000) v = 1000;
    if (s_fg_arc) {
        int32_t cur = s_fg_valid ? ((s_fg_target * v) / 1000) : 50;
        lv_arc_set_value(s_fg_arc, cur);
    }
    if (s_supply_bar) {
        lv_bar_set_value(s_supply_bar, (s_sup_target * v) / 1000, LV_ANIM_OFF);
    }
}

static void market_anim_exec_cb(void *var, int32_t v)
{
    (void)var;
    market_apply_progress(v);
}

static void market_anim_done_cb(lv_anim_t *a)
{
    (void)a;
    s_mkt_anim_running = false;
    market_apply_progress(1000);
}

static void start_market_reveal(void)
{
    if (!s_scr) return;
    lv_anim_delete(s_scr, market_anim_exec_cb);
    s_mkt_anim_running = true;
    market_apply_progress(0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_scr);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 540);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, market_anim_exec_cb);
    lv_anim_set_completed_cb(&a, market_anim_done_cb);
    lv_anim_start(&a);
}

void bt_scr_market_on_enter(void)
{
    start_market_reveal();
}

static uint32_t fg_color(int score)
{
    if (score < 25) return BT_COL_RED;
    if (score < 45) return 0xF97316;
    if (score < 56) return BT_COL_YELLOW;
    if (score < 75) return 0x84CC16;
    return BT_COL_GREEN;
}

lv_obj_t *bt_scr_market_create(void)
{
    s_scr = bt_ui_make_screen();
    bt_ui_make_label(s_scr, "MARKET SENTIMENT & FUNDAMENTALS", BT_FONT_XL, BT_COL_AMBER, 24, 34);

    /* Left half: Fear & Greed Semicircle Gauge */
    lv_obj_t *gcard = bt_ui_make_card(s_scr, 24, 78, 368, 378);
    bt_ui_add_brackets(gcard, BT_COL_BRACKET, 16, 2);
    bt_ui_make_label(gcard, "FEAR & GREED INDEX", BT_FONT_XS, BT_COL_TEXT_MUT, 20, 16);

    /* Color segment background arcs (full vibrant rainbow gauge) */
    const uint32_t segs[5] = { BT_COL_RED, 0xF97316, BT_COL_YELLOW, 0x84CC16, BT_COL_GREEN };
    for (int i = 0; i < 5; i++) {
        lv_obj_t *sa = lv_arc_create(gcard);
        lv_obj_set_pos(sa, 44, 62);
        lv_obj_set_size(sa, 280, 280);
        lv_arc_set_bg_angles(sa, 180 + i * 36 + 1, 180 + (i + 1) * 36 - 3);
        lv_arc_set_value(sa, 0);
        lv_obj_set_style_arc_color(sa, bt_col(segs[i]), LV_PART_MAIN);
        lv_obj_set_style_arc_width(sa, 22, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(sa, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(sa, false, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(sa, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_remove_style(sa, NULL, LV_PART_KNOB);
        lv_obj_clear_flag(sa, LV_OBJ_FLAG_CLICKABLE);
    }

    s_fg_arc = lv_arc_create(gcard);
    lv_obj_set_pos(s_fg_arc, 44, 62);
    lv_obj_set_size(s_fg_arc, 280, 280);
    lv_arc_set_rotation(s_fg_arc, 180);
    lv_arc_set_bg_angles(s_fg_arc, 0, 180);
    lv_arc_set_range(s_fg_arc, 0, 100);
    lv_obj_set_style_arc_opa(s_fg_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_fg_arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_fg_arc, 22, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_fg_arc, bt_col(0xFFFFFF), LV_PART_KNOB);
    lv_obj_set_style_border_color(s_fg_arc, bt_col(BT_COL_CARD), LV_PART_KNOB);
    lv_obj_set_style_border_width(s_fg_arc, 3, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_fg_arc, 6, LV_PART_KNOB);
    lv_obj_clear_flag(s_fg_arc, LV_OBJ_FLAG_CLICKABLE);

    s_fg_score = lv_label_create(gcard);
    lv_label_set_text(s_fg_score, "68");
    lv_obj_set_style_text_font(s_fg_score, BT_FONT_MEGA, 0);
    lv_obj_set_style_text_color(s_fg_score, bt_col(BT_COL_TEXT), 0);
    lv_obj_set_style_transform_scale(s_fg_score, 400, 0);
    lv_obj_set_style_transform_pivot_x(s_fg_score, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(s_fg_score, LV_PCT(50), 0);
    lv_obj_align(s_fg_score, LV_ALIGN_CENTER, 0, 0);

    s_fg_label = bt_ui_make_label(gcard, "GREED", BT_FONT_XL, BT_COL_GREEN, 0, 232);
    lv_obj_set_width(s_fg_label, 366);
    lv_obj_set_style_text_align(s_fg_label, LV_TEXT_ALIGN_CENTER, 0);

    const char *hl[3] = { "GESTERN", "WOCHE", "MONAT" };
    for (int i = 0; i < 3; i++) {
        int hx = 28 + i * 112;
        bt_ui_make_label(gcard, hl[i], BT_FONT_XS, BT_COL_TEXT_MUT, hx, 304);
        s_fg_hist[i] = bt_ui_make_label(gcard, "--", BT_FONT_XXL, BT_COL_TEXT, hx, 322);
    }

    /* Right half: 3 stacked cards */
    lv_obj_t *c1 = bt_ui_make_card(s_scr, 408, 78, 368, 114);
    bt_ui_add_brackets(c1, BT_COL_AMBER, 14, 2);
    bt_ui_make_label(c1, "MOSCOW TIME", BT_FONT_XS, BT_COL_TEXT_MUT, 20, 14);
    s_moscow_val = bt_ui_make_label(c1, "1.118", BT_FONT_HERO, BT_COL_AMBER, 20, 38);
    s_moscow_sub = bt_ui_make_label(c1, "Satoshis pro 1 EUR", BT_FONT_SM, BT_COL_TEXT_DIM, 20, 82);

    lv_obj_t *c2 = bt_ui_make_card(s_scr, 408, 208, 368, 114);
    bt_ui_add_brackets(c2, BT_COL_BRACKET, 14, 2);
    bt_ui_make_label(c2, "MARKTKAPITALISIERUNG", BT_FONT_XS, BT_COL_TEXT_MUT, 20, 14);
    s_mcap_val = bt_ui_make_label(c2, "1.79 T EUR", BT_FONT_HERO, BT_COL_TEXT, 20, 42);

    lv_obj_t *c3 = bt_ui_make_card(s_scr, 408, 338, 368, 118);
    bt_ui_add_brackets(c3, BT_COL_BRACKET, 14, 2);
    bt_ui_make_label(c3, "SUPPLY MINED (MAX 21M BTC)", BT_FONT_XS, BT_COL_TEXT_MUT, 20, 14);
    s_supply_val = bt_ui_make_label(c3, "95.31%", BT_FONT_XXL, BT_COL_TEXT, 20, 36);
    s_supply_bar = bt_ui_make_bar(c3, 20, 74, 328, 12, BT_COL_AMBER);
    s_supply_sub = bt_ui_make_label(c3, "20.015.600 BTC im Umlauf", BT_FONT_SM, BT_COL_TEXT_DIM, 20, 92);

    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_market_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg) return;
    char buf[64];

    bool was_valid = s_fg_valid;
    s_fg_valid = st->fng.valid;
    if (st->fng.valid) {
        int sc = st->fng.score;
        s_fg_target = sc;
        uint32_t col = fg_color(sc);
        lv_obj_set_style_arc_color(s_fg_arc, bt_col(col), LV_PART_INDICATOR);
        snprintf(buf, sizeof(buf), "%d", sc);
        lv_label_set_text(s_fg_score, buf);
        lv_label_set_text(s_fg_label, st->fng.label[0] ? st->fng.label : "NEUTRAL");
        lv_obj_set_style_text_color(s_fg_label, bt_col(col), 0);

        int h[3] = { st->fng.yesterday, st->fng.last_week, st->fng.last_month };
        for (int i = 0; i < 3; i++) {
            snprintf(buf, sizeof(buf), "%d", h[i]);
            lv_label_set_text(s_fg_hist[i], buf);
            lv_obj_set_style_text_color(s_fg_hist[i], bt_col(fg_color(h[i])), 0);
        }
    } else {
        s_fg_target = 50;
        lv_label_set_text(s_fg_score, "--");
        lv_label_set_text(s_fg_label, "LOADING...");
        lv_obj_set_style_text_color(s_fg_label, bt_col(BT_COL_TEXT_DIM), 0);
        for (int i = 0; i < 3; i++) {
            lv_label_set_text(s_fg_hist[i], "--");
            lv_obj_set_style_text_color(s_fg_hist[i], bt_col(BT_COL_TEXT_DIM), 0);
        }
    }

    char ms[24];
    bt_fmt_moscow_time(st->price.price[cfg->currency], cfg->currency, ms, sizeof(ms));
    lv_label_set_text(s_moscow_val, ms);
    snprintf(buf, sizeof(buf), "Satoshis pro 1 %s", bt_currency_code(cfg->currency));
    lv_label_set_text(s_moscow_sub, buf);

    bt_fmt_market_cap(st->price.market_cap[cfg->currency], cfg->currency, buf, sizeof(buf));
    lv_label_set_text(s_mcap_val, buf);

    double sup = st->mempool.circulating_btc;
    float pct = (float)((sup / 21000000.0) * 100.0);
    s_sup_target = (int32_t)(pct * 10.0f);
    snprintf(buf, sizeof(buf), "%.2f%%", pct);
    lv_label_set_text(s_supply_val, buf);
    char sb[32];
    bt_fmt_int_sep((int64_t)sup, '.', sb, sizeof(sb));
    snprintf(buf, sizeof(buf), "%s BTC im Umlauf", sb);
    lv_label_set_text(s_supply_sub, buf);

    if (!was_valid && s_fg_valid) {
        start_market_reveal();
    } else if (!s_mkt_anim_running) {
        market_apply_progress(1000);
    }
}
