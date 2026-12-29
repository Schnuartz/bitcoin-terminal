#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_format.h"
#include <stdio.h>

static lv_obj_t *s_scr = NULL;

/* Difficulty */
static lv_obj_t *s_diff_est = NULL;
static lv_obj_t *s_diff_bar = NULL;
static lv_obj_t *s_diff_meta = NULL;

/* Halving */
static lv_obj_t *s_hlv_days = NULL;
static lv_obj_t *s_hlv_bar = NULL;
static lv_obj_t *s_hlv_meta = NULL;

/* Hashrate sparkline */
static lv_obj_t *s_hr_val = NULL;
static lv_obj_t *s_hr_chart = NULL;
static lv_chart_series_t *s_hr_ser = NULL;

/* Pools donut + legend */
static lv_obj_t *s_pool_arcs[BT_POOL_MAX_ITEMS] = { 0 };
static lv_obj_t *s_pool_dots[BT_POOL_MAX_ITEMS] = { 0 };
static lv_obj_t *s_pool_lbls[BT_POOL_MAX_ITEMS] = { 0 };
static lv_obj_t *s_node_bar = NULL;

/* Smooth entry animation state (Mining Pools donut unfurl + Hashrate draw-in + bars sweep) */
static uint8_t s_pool_cnt = 0;
static float s_pool_pcts[BT_POOL_MAX_ITEMS] = { 0 };
static uint32_t s_pool_cols[BT_POOL_MAX_ITEMS] = { 0 };
static int32_t s_hr_pts[BT_HASHRATE_MAX_PTS] = { 0 };
static uint8_t s_hr_cnt = 0;
static int32_t s_diff_target = 0;
static int32_t s_hlv_target = 0;
static bool s_mining_anim_running = false;

static void mining_apply_progress(int32_t v)
{
    if (v < 0) v = 0;
    if (v > 1000) v = 1000;
    float prog = (float)v / 1000.0f;

    /* 1. Difficulty & Halving progress bars */
    if (s_diff_bar) lv_bar_set_value(s_diff_bar, (s_diff_target * v) / 1000, LV_ANIM_OFF);
    if (s_hlv_bar)  lv_bar_set_value(s_hlv_bar,  (s_hlv_target * v) / 1000,  LV_ANIM_OFF);

    /* 2. Hashrate 3M sparkline progressive left-to-right reveal */
    if (s_hr_chart && s_hr_ser && s_hr_cnt >= 2) {
        if (v >= 1000) {
            for (uint8_t i = 0; i < s_hr_cnt; i++) {
                lv_chart_set_value_by_id(s_hr_chart, s_hr_ser, i, s_hr_pts[i]);
            }
        } else {
            int32_t max_i = (int32_t)s_hr_cnt - 1;
            int32_t scaled = v * max_i;
            int32_t whole = scaled / 1000;
            int32_t frac = scaled % 1000;
            if (whole < 1) whole = 1;
            for (int32_t i = 0; i < s_hr_cnt; i++) {
                if (i <= whole) {
                    lv_chart_set_value_by_id(s_hr_chart, s_hr_ser, (uint32_t)i, s_hr_pts[i]);
                } else if (i == whole + 1 && frac > 0) {
                    int32_t iv = s_hr_pts[whole] + ((s_hr_pts[i] - s_hr_pts[whole]) * frac) / 1000;
                    lv_chart_set_value_by_id(s_hr_chart, s_hr_ser, (uint32_t)i, iv);
                } else {
                    lv_chart_set_value_by_id(s_hr_chart, s_hr_ser, (uint32_t)i, LV_CHART_POINT_NONE);
                }
            }
        }
        lv_chart_refresh(s_hr_chart);
    }

    /* 3. Mining Pools Donut clockwise unfurl from 12 o'clock (270 deg) */
    float cum = 0.0f;
    float max_deg = 360.0f * prog;
    for (int i = 0; i < BT_POOL_MAX_ITEMS; i++) {
        if (!s_pool_arcs[i]) continue;
        if (i < s_pool_cnt) {
            float slice = (s_pool_pcts[i] / 100.0f) * 360.0f;
            if (slice < 2.0f) slice = 2.0f;
            if (slice > 358.0f) slice = 358.0f;
            float s0 = cum;
            float s1 = cum + slice;
            cum = s1;
            if (s0 >= max_deg) {
                lv_obj_add_flag(s_pool_arcs[i], LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            if (s1 > max_deg) s1 = max_deg;
            float span = s1 - s0;
            if (span < 1.0f) {
                lv_obj_add_flag(s_pool_arcs[i], LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            uint16_t a0 = (uint16_t)((int)(270.0f + s0) % 360);
            uint16_t a1 = (uint16_t)((int)(270.0f + s1) % 360);
            if (a1 == a0) a1 = (uint16_t)((a0 + 1) % 360);
            lv_arc_set_angles(s_pool_arcs[i], a0, a1);
            lv_obj_set_style_arc_color(s_pool_arcs[i], bt_col(s_pool_cols[i]), LV_PART_INDICATOR);
            lv_obj_clear_flag(s_pool_arcs[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_pool_arcs[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void mining_anim_exec_cb(void *var, int32_t v)
{
    (void)var;
    mining_apply_progress(v);
}

static void mining_anim_done_cb(lv_anim_t *a)
{
    (void)a;
    s_mining_anim_running = false;
    mining_apply_progress(1000);
}

static void start_mining_reveal(void)
{
    if (!s_scr) return;
    lv_anim_delete(s_scr, mining_anim_exec_cb);
    s_mining_anim_running = true;
    mining_apply_progress(20);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_scr);
    lv_anim_set_values(&a, 20, 1000);
    lv_anim_set_duration(&a, 620);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, mining_anim_exec_cb);
    lv_anim_set_completed_cb(&a, mining_anim_done_cb);
    lv_anim_start(&a);
}

void bt_scr_mining_on_enter(void)
{
    start_mining_reveal();
}

lv_obj_t *bt_scr_mining_create(void)
{
    s_scr = bt_ui_make_screen();
    bt_ui_make_label(s_scr, "MINING & NETZWERK", BT_FONT_XL, BT_COL_AMBER, 24, 34);
    s_node_bar = bt_ui_make_label(s_scr, "", BT_FONT_XS, BT_COL_GREEN, 290, 42);
    lv_obj_set_width(s_node_bar, 486);
    lv_obj_set_style_text_align(s_node_bar, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(s_node_bar, LV_LABEL_LONG_DOT);

    /* Top-Left: Difficulty Adjustment */
    lv_obj_t *c1 = bt_ui_make_card(s_scr, 24, 76, 368, 184);
    bt_ui_add_brackets(c1, BT_COL_BRACKET, 14, 2);
    bt_ui_make_label(c1, "DIFFICULTY ADJUSTMENT", BT_FONT_XS, BT_COL_TEXT_MUT, 18, 14);
    s_diff_est = bt_ui_make_label(c1, "+3.45%", BT_FONT_HERO, BT_COL_GREEN, 18, 42);
    s_diff_bar = bt_ui_make_bar(c1, 18, 102, 332, 16, BT_COL_AMBER);
    s_diff_meta = bt_ui_make_label(c1, "--%  |  Avg -- Min  |  -- Days", BT_FONT_MD, BT_COL_TEXT_DIM, 18, 134);

    /* Top-Right: Next Halving */
    lv_obj_t *c2 = bt_ui_make_card(s_scr, 408, 76, 368, 184);
    bt_ui_add_brackets(c2, BT_COL_AMBER, 14, 2);
    bt_ui_make_label(c2, "NEXT HALVING (BLOCK 1.050.000)", BT_FONT_XS, BT_COL_TEXT_MUT, 18, 14);
    s_hlv_days = bt_ui_make_label(c2, "472 Tage", BT_FONT_HERO, BT_COL_AMBER, 18, 42);
    s_hlv_bar = bt_ui_make_bar(c2, 18, 102, 332, 16, BT_COL_AMBER);
    s_hlv_meta = bt_ui_make_label(c2, "-- Blocks  |  est. --", BT_FONT_MD, BT_COL_TEXT_DIM, 18, 134);

    /* Bottom-Left: Hashrate 3M sparkline */
    lv_obj_t *c3 = bt_ui_make_card(s_scr, 24, 274, 368, 184);
    bt_ui_add_brackets(c3, BT_COL_BRACKET, 14, 2);
    bt_ui_make_label(c3, "HASHRATE (3 MONATE)", BT_FONT_XS, BT_COL_TEXT_MUT, 18, 14);
    s_hr_val = bt_ui_make_label(c3, "842.6 EH/s", BT_FONT_XL, BT_COL_TEXT, 18, 36);

    s_hr_chart = lv_chart_create(c3);
    lv_obj_set_pos(s_hr_chart, 16, 72);
    lv_obj_set_size(s_hr_chart, 336, 98);
    lv_chart_set_type(s_hr_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_div_line_count(s_hr_chart, 3, 0);
    lv_obj_set_style_bg_opa(s_hr_chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_hr_chart, 0, 0);
    lv_obj_set_style_line_color(s_hr_chart, bt_col(0x202733), LV_PART_MAIN);
    lv_obj_set_style_size(s_hr_chart, 0, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(s_hr_chart, 3, LV_PART_ITEMS);
    s_hr_ser = lv_chart_add_series(s_hr_chart, bt_col(BT_COL_AMBER), LV_CHART_AXIS_PRIMARY_Y);

    /* Bottom-Right: Mining Pools Donut */
    lv_obj_t *c4 = bt_ui_make_card(s_scr, 408, 274, 368, 184);
    bt_ui_add_brackets(c4, BT_COL_BRACKET, 14, 2);
    bt_ui_make_label(c4, "MINING POOLS (1 WOCHE)", BT_FONT_XS, BT_COL_TEXT_MUT, 18, 14);

    for (int i = 0; i < BT_POOL_MAX_ITEMS; i++) {
        lv_obj_t *arc = lv_arc_create(c4);
        lv_obj_set_pos(arc, 18, 42);
        lv_obj_set_size(arc, 124, 124);
        lv_arc_set_bg_angles(arc, 0, 360);
        lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, 20, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
        lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
        lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
        s_pool_arcs[i] = arc;

        int ly = 44 + i * 24;
        lv_obj_t *dot = lv_obj_create(c4);
        lv_obj_set_pos(dot, 162, ly + 4);
        lv_obj_set_size(dot, 10, 10);
        lv_obj_set_style_radius(dot, 5, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
        s_pool_dots[i] = dot;

        s_pool_lbls[i] = bt_ui_make_label(c4, "", BT_FONT_SM, BT_COL_TEXT, 178, ly);
    }

    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_mining_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg) return;
    char buf[120];

    if (s_node_bar) {
        if (st->node.active && st->node.reachable) {
            if (st->node.peers > 0 || st->node.mempool_tx > 0) {
                snprintf(buf, sizeof(buf), "NODE: Sync %.1f%% | %ld Peers | %lu TX (%.1f MB) %s",
                         st->node.sync_pct, (long)st->node.peers,
                         (unsigned long)st->node.mempool_tx, st->node.mempool_mb,
                         st->node.subversion);
            } else {
                snprintf(buf, sizeof(buf), "NODE: %s | Block #%lu | Sync %.1f%%",
                         st->node.source_label[0] ? st->node.source_label : "Local",
                         (unsigned long)st->node.blocks, st->node.sync_pct);
            }
            lv_obj_set_style_text_color(s_node_bar, bt_col(BT_COL_GREEN), 0);
            lv_label_set_text(s_node_bar, buf);
        } else if (st->node.active) {
            lv_obj_set_style_text_color(s_node_bar, bt_col(BT_COL_RED), 0);
            lv_label_set_text(s_node_bar, "OWN NODE UNREACHABLE");
        } else {
            lv_label_set_text(s_node_bar, "");
        }
    }

    bool had_pools = (s_pool_cnt > 0);
    bool had_hr = (s_hr_cnt >= 2);

    /* Difficulty */
    if (st->mempool.difficulty.valid) {
        bt_fmt_pct(st->mempool.difficulty.change_pct, buf, sizeof(buf));
        lv_label_set_text(s_diff_est, buf);
        lv_obj_set_style_text_color(s_diff_est,
            bt_col(st->mempool.difficulty.change_pct >= 0 ? BT_COL_GREEN : BT_COL_RED), 0);
        int32_t dbar = (int32_t)(st->mempool.difficulty.progress_pct * 10.0f);
        if (dbar < 0) dbar = 0;
        if (dbar > 1000) dbar = 1000;
        s_diff_target = dbar;
        snprintf(buf, sizeof(buf), "%.1f%%  |  Avg %.2f Min  |  %.1f Days",
                 st->mempool.difficulty.progress_pct,
                 st->mempool.difficulty.avg_block_time_min,
                 st->mempool.difficulty.remaining_days);
        lv_label_set_text(s_diff_meta, buf);
    } else {
        s_diff_target = 0;
        lv_label_set_text(s_diff_est, "--");
        lv_obj_set_style_text_color(s_diff_est, bt_col(BT_COL_TEXT_DIM), 0);
        lv_label_set_text(s_diff_meta, "Loading difficulty...");
    }

    /* Halving */
    if (st->mempool.tip_height > 0) {
        snprintf(buf, sizeof(buf), "%.0f Days", st->mempool.halving_days_left);
        lv_label_set_text(s_hlv_days, buf);
        int32_t hbar = (int32_t)(st->mempool.halving_progress_pct * 10.0f);
        if (hbar < 0) hbar = 0;
        if (hbar > 1000) hbar = 1000;
        s_hlv_target = hbar;
        char bb[24];
        bt_fmt_height(st->mempool.halving_blocks_left, bb, sizeof(bb));
        snprintf(buf, sizeof(buf), "%s Blocks  |  est. %s", bb,
                 st->mempool.halving_est_date[0] ? st->mempool.halving_est_date : "--");
        lv_label_set_text(s_hlv_meta, buf);
    } else {
        s_hlv_target = 0;
        lv_label_set_text(s_hlv_days, "--");
        lv_label_set_text(s_hlv_meta, "Loading halving...");
    }

    /* Hashrate */
    if (st->mempool.hashrate_ehs > 0.0f) {
        snprintf(buf, sizeof(buf), "%.1f EH/s", st->mempool.hashrate_ehs);
        lv_label_set_text(s_hr_val, buf);
    } else {
        lv_label_set_text(s_hr_val, "-- EH/s");
    }
    if (st->mempool.hashrate_hist_count >= 2) {
        uint8_t hc = (st->mempool.hashrate_hist_count > BT_HASHRATE_MAX_PTS)
                     ? BT_HASHRATE_MAX_PTS : st->mempool.hashrate_hist_count;
        float mn = 1e9f, mx = 0.0f;
        lv_chart_set_point_count(s_hr_chart, hc);
        for (uint8_t i = 0; i < hc; i++) {
            float v = st->mempool.hashrate_hist[i];
            if (v < mn) mn = v;
            if (v > mx) mx = v;
            s_hr_pts[i] = (int32_t)v;
        }
        s_hr_cnt = hc;
        lv_chart_set_axis_range(s_hr_chart, LV_CHART_AXIS_PRIMARY_Y, (int32_t)(mn - 15), (int32_t)(mx + 15));
    } else {
        s_hr_cnt = 0;
    }

    /* Pools Donut data & legend */
    s_pool_cnt = (st->mempool.pool_count > BT_POOL_MAX_ITEMS) ? BT_POOL_MAX_ITEMS : st->mempool.pool_count;
    for (int i = 0; i < BT_POOL_MAX_ITEMS; i++) {
        if (i < s_pool_cnt) {
            const bt_pool_share_t *p = &st->mempool.pools[i];
            s_pool_pcts[i] = p->share_pct;
            s_pool_cols[i] = p->color_hex;
            lv_obj_set_style_bg_color(s_pool_dots[i], bt_col(p->color_hex), 0);
            lv_obj_clear_flag(s_pool_dots[i], LV_OBJ_FLAG_HIDDEN);
            snprintf(buf, sizeof(buf), "%s  %.1f%%", p->name, p->share_pct);
            lv_label_set_text(s_pool_lbls[i], buf);
            lv_obj_clear_flag(s_pool_lbls[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_pool_dots[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_pool_lbls[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    if ((!had_pools && s_pool_cnt > 0) || (!had_hr && s_hr_cnt >= 2)) {
        start_mining_reveal();
    } else if (!s_mining_anim_running) {
        mining_apply_progress(1000);
    }
}
