#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_format.h"
#include <stdio.h>

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_content = NULL;

/* H6: Cached widget handles for in-place updates when miner count doesn't change */
static int s_cached_count = -1;

typedef struct {
    lv_obj_t *card;
    lv_obj_t *dot;
    lv_obj_t *title;
    lv_obj_t *ip_lbl;
    lv_obj_t *power;
    lv_obj_t *hr;
    lv_obj_t *bar;
    lv_obj_t *meta;
    lv_obj_t *temp_card[3];
    lv_obj_t *temp_val[3];
    lv_obj_t *temp_sub[3];
    lv_obj_t *fan_lbl;
} bt_miner_widgets_t;

static bt_miner_widgets_t s_mw[BT_MAX_MINERS];

static void build_single_widgets(lv_obj_t *parent)
{
    bt_miner_widgets_t *w = &s_mw[0];
    lv_obj_t *hero = bt_ui_make_card(parent, 24, 8, 752, 180);
    w->card = hero;
    bt_ui_add_brackets(hero, BT_COL_AMBER, 18, 3);

    w->dot = lv_obj_create(hero);
    lv_obj_set_pos(w->dot, 22, 20);
    lv_obj_set_size(w->dot, 12, 12);
    lv_obj_set_style_radius(w->dot, 6, 0);
    lv_obj_set_style_border_width(w->dot, 0, 0);
    lv_obj_clear_flag(w->dot, LV_OBJ_FLAG_CLICKABLE);

    w->title = bt_ui_make_label(hero, "Bitaxe", BT_FONT_LG, BT_COL_TEXT, 42, 14);

    w->power = bt_ui_make_label(hero, "-- W", BT_FONT_XL, BT_COL_AMBER, 590, 14);
    lv_obj_set_width(w->power, 138);
    lv_obj_set_style_text_align(w->power, LV_TEXT_ALIGN_RIGHT, 0);

    w->hr = lv_label_create(hero);
    lv_label_set_text(w->hr, "--");
    lv_obj_set_style_text_font(w->hr, BT_FONT_MEGA, 0);
    lv_obj_set_style_text_color(w->hr, bt_col(BT_COL_TEXT), 0);
    lv_obj_set_pos(w->hr, 24, 52);

    w->bar = bt_ui_make_bar(hero, 24, 118, 704, 12, BT_COL_AMBER);
    w->meta = bt_ui_make_label(hero, "", BT_FONT_SM, BT_COL_TEXT_DIM, 24, 144);

    const char *titles[3] = { "ASIC TEMP.", "VOLT REG. TEMP.", "FAN" };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *tc = bt_ui_make_card(parent, 24 + i * 256, 208, 240, 174);
        w->temp_card[i] = tc;
        bt_ui_add_brackets(tc, BT_COL_BRACKET, 16, 2);
        bt_ui_make_label(tc, titles[i], BT_FONT_XS, BT_COL_TEXT_MUT, 18, 18);
        w->temp_val[i] = bt_ui_make_label(tc, "--", BT_FONT_HERO, BT_COL_TEXT, 18, 62);
        w->temp_sub[i] = bt_ui_make_label(tc, "", BT_FONT_MD, BT_COL_TEXT_DIM, 18, 128);
    }
}

static void update_single_widgets(const bt_bitaxe_info_t *m)
{
    bt_miner_widgets_t *w = &s_mw[0];
    char buf[160], hb[24];
    lv_obj_set_style_bg_color(w->dot, bt_col(m->online ? BT_COL_GREEN : BT_COL_RED), 0);

    snprintf(buf, sizeof(buf), "%s  |  %s", m->hostname[0] ? m->hostname : "Bitaxe", m->ip);
    lv_label_set_text(w->title, buf);

    snprintf(buf, sizeof(buf), "%.1f W", m->power_w);
    lv_label_set_text(w->power, buf);

    bt_fmt_hashrate_ghs(m->hashrate_ghs, hb, sizeof(hb));
    lv_label_set_text(w->hr, hb);

    int pct = (int)((m->hashrate_ghs / 1500.0f) * 1000.0f);
    if (pct > 1000) pct = 1000;
    if (pct < 0) pct = 0;
    lv_bar_set_value(w->bar, pct, LV_ANIM_OFF);

    snprintf(buf, sizeof(buf), "Best: %s  |  Session: %s  |  Net: %.1f T  |  Shares: %lu/%lu",
             m->best_diff, m->best_session_diff, m->network_diff_t,
             (unsigned long)m->shares_accepted, (unsigned long)m->shares_rejected);
    lv_label_set_text(w->meta, buf);

    char vals[3][24], subs[3][32];
    snprintf(vals[0], sizeof(vals[0]), "%.1f °C", m->temp_c);
    snprintf(subs[0], sizeof(subs[0]), m->temp_c >= 72.0f ? "WARNING" : "Optimal");
    snprintf(vals[1], sizeof(vals[1]), "%.1f °C", m->vr_temp_c);
    snprintf(subs[1], sizeof(subs[1]), m->vr_temp_c >= 85.0f ? "WARNING" : "Normal");
    snprintf(vals[2], sizeof(vals[2]), "%u RPM", m->fan_rpm);
    snprintf(subs[2], sizeof(subs[2]), "Speed %u%%", m->fan_pct);

    uint32_t cols[3] = {
        m->temp_c >= 72.0f ? BT_COL_RED : BT_COL_GREEN,
        m->vr_temp_c >= 85.0f ? BT_COL_RED : BT_COL_TEXT,
        BT_COL_AMBER
    };
    for (int i = 0; i < 3; i++) {
        lv_label_set_text(w->temp_val[i], vals[i]);
        lv_obj_set_style_text_color(w->temp_val[i], bt_col(cols[i]), 0);
        lv_label_set_text(w->temp_sub[i], subs[i]);
    }
}

static void build_multi_widgets(lv_obj_t *parent, int count)
{
    int gap = 16;
    int cw = (752 - gap * (count - 1)) / count;
    for (int i = 0; i < count; i++) {
        bt_miner_widgets_t *w = &s_mw[i];
        int x = 24 + i * (cw + gap);
        lv_obj_t *card = bt_ui_make_card(parent, x, 10, cw, 370);
        w->card = card;
        bt_ui_add_brackets(card, i == 0 ? BT_COL_AMBER : BT_COL_BRACKET, 16, 2);

        w->dot = lv_obj_create(card);
        lv_obj_set_pos(w->dot, 18, 20);
        lv_obj_set_size(w->dot, 10, 10);
        lv_obj_set_style_radius(w->dot, 5, 0);
        lv_obj_set_style_border_width(w->dot, 0, 0);
        lv_obj_clear_flag(w->dot, LV_OBJ_FLAG_CLICKABLE);

        w->title = bt_ui_make_label(card, "Bitaxe", BT_FONT_LG, BT_COL_TEXT, 36, 14);
        w->ip_lbl = bt_ui_make_label(card, "", BT_FONT_XS, BT_COL_TEXT_MUT, 18, 40);
        w->hr = bt_ui_make_label(card, "--", count == 2 ? BT_FONT_HERO : BT_FONT_XXL, BT_COL_AMBER, 18, 72);
        w->bar = bt_ui_make_bar(card, 18, 126, cw - 36, 10, BT_COL_AMBER);
        w->meta = bt_ui_make_label(card, "", BT_FONT_SM, BT_COL_TEXT_DIM, 18, 152);

        int ty = 196;
        bt_ui_make_label(card, "ASIC TEMP.", BT_FONT_XS, BT_COL_TEXT_MUT, 18, ty);
        w->temp_val[0] = bt_ui_make_label(card, "--", BT_FONT_XL, BT_COL_GREEN, 18, ty + 16);

        bt_ui_make_label(card, "VR TEMP.", BT_FONT_XS, BT_COL_TEXT_MUT, cw / 2 + 4, ty);
        w->temp_val[1] = bt_ui_make_label(card, "--", BT_FONT_XL, BT_COL_TEXT, cw / 2 + 4, ty + 16);

        ty = 264;
        bt_ui_make_label(card, "FAN", BT_FONT_XS, BT_COL_TEXT_MUT, 18, ty);
        w->fan_lbl = bt_ui_make_label(card, "--", BT_FONT_LG, BT_COL_TEXT, 18, ty + 16);

        bt_ui_make_label(card, "POWER", BT_FONT_XS, BT_COL_TEXT_MUT, 18, 316);
        w->power = bt_ui_make_label(card, "--", BT_FONT_XL, BT_COL_AMBER, 18, 332);
    }
}

static void update_multi_widgets(const bt_bitaxe_info_t *miners[], int count)
{
    char buf[64], hb[24];
    for (int i = 0; i < count; i++) {
        const bt_bitaxe_info_t *m = miners[i];
        bt_miner_widgets_t *w = &s_mw[i];
        lv_obj_set_style_bg_color(w->dot, bt_col(m->online ? BT_COL_GREEN : BT_COL_RED), 0);
        lv_label_set_text(w->title, m->hostname[0] ? m->hostname : "Bitaxe");
        lv_label_set_text(w->ip_lbl, m->ip);

        bt_fmt_hashrate_ghs(m->hashrate_ghs, hb, sizeof(hb));
        lv_label_set_text(w->hr, hb);

        int pct = (int)((m->hashrate_ghs / 1500.0f) * 1000.0f);
        if (pct > 1000) pct = 1000;
        if (pct < 0) pct = 0;
        lv_bar_set_value(w->bar, pct, LV_ANIM_OFF);

        snprintf(buf, sizeof(buf), "Best: %s   Sess: %s", m->best_diff, m->best_session_diff);
        lv_label_set_text(w->meta, buf);

        snprintf(buf, sizeof(buf), "%.1f °C", m->temp_c);
        lv_label_set_text(w->temp_val[0], buf);
        lv_obj_set_style_text_color(w->temp_val[0],
            bt_col(m->temp_c >= 72.0f ? BT_COL_RED : BT_COL_GREEN), 0);

        snprintf(buf, sizeof(buf), "%.1f °C", m->vr_temp_c);
        lv_label_set_text(w->temp_val[1], buf);

        snprintf(buf, sizeof(buf), "%u RPM (%u%%)", m->fan_rpm, m->fan_pct);
        lv_label_set_text(w->fan_lbl, buf);

        snprintf(buf, sizeof(buf), "%.1f W", m->power_w);
        lv_label_set_text(w->power, buf);
    }
}

lv_obj_t *bt_scr_bitaxe_create(void)
{
    s_scr = bt_ui_make_screen();
    bt_ui_make_label(s_scr, "BITAXE SOLO MINING", BT_FONT_XL, BT_COL_AMBER, 24, 34);

    s_content = lv_obj_create(s_scr);
    lv_obj_set_pos(s_content, 0, 74);
    lv_obj_set_size(s_content, BT_SCR_W, BT_SCR_H - 74);
    lv_obj_set_style_bg_opa(s_content, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_content, 0, 0);
    lv_obj_set_style_pad_all(s_content, 0, 0);
    lv_obj_clear_flag(s_content, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_cached_count = -1;

    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_bitaxe_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_content || !st || !cfg) return;

    const bt_bitaxe_info_t *active[BT_MAX_MINERS];
    int count = 0;
    for (int i = 0; i < BT_MAX_MINERS; i++) {
        if (st->miners[i].configured) active[count++] = &st->miners[i];
    }

    if (count != s_cached_count) {
        lv_obj_clean(s_content);
        s_cached_count = count;
        if (count == 0) {
            lv_obj_t *card = bt_ui_make_card(s_content, 120, 76, 560, 200);
            bt_ui_add_brackets(card, BT_COL_AMBER, 18, 2);
            lv_obj_t *t = bt_ui_make_label(card, "NO BITAXE CONFIGURED", BT_FONT_XL, BT_COL_AMBER, 0, 52);
            lv_obj_set_width(t, 558);
            lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_t *s = bt_ui_make_label(card, "Add up to 3 miner IPs in the Web UI (Config screen).",
                                           BT_FONT_MD, BT_COL_TEXT_DIM, 0, 108);
            lv_obj_set_width(s, 558);
            lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
            return;
        } else if (count == 1) {
            build_single_widgets(s_content);
        } else {
            build_multi_widgets(s_content, count);
        }
    }

    if (count == 1) {
        update_single_widgets(active[0]);
    } else if (count > 1) {
        update_multi_widgets(active, count);
    }
}
