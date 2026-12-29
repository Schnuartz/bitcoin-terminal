#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_format.h"
#include "bt_settings.h"
#include "bt_state.h"
#include "bt_audio.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_classic_box = NULL;
static lv_obj_t *s_live_box = NULL;
static lv_obj_t *s_btn_classic = NULL;
static lv_obj_t *s_btn_live = NULL;

/* Classic view */
static lv_obj_t *s_cls_height = NULL;
static lv_obj_t *s_cls_pool = NULL;
static lv_obj_t *s_cls_meta = NULL;

/* Mempool live view */
static lv_obj_t *s_strip = NULL;
static lv_obj_t *s_fee_val[4] = { 0 };
static lv_obj_t *s_fee_fiat[4] = { 0 };
static lv_obj_t *s_moscow_lbl = NULL;
static lv_obj_t *s_node_pill = NULL;
static lv_obj_t *s_node_pill_lbl = NULL;

static float s_zoom = 1.0f;
static bt_state_t *s_last_st = NULL;
static bt_settings_t *s_last_cfg = NULL;
static bool s_has_data = false;

/* H6: Diff cache to preserve scroll position across periodic refreshes */
static uint32_t s_cache_tip = 0xFFFFFFFFu;
static uint8_t s_cache_proj = 255;
static uint8_t s_cache_mined = 255;
static float s_cache_zoom = -1.0f;
static float s_cache_proj_fee0 = -1.0f;
static bt_currency_t s_cache_cur = (bt_currency_t)255;
static bool s_initial_centered = false;

/* Per-cube bevel color descriptor (stored in static pool, zero heap churn) */
typedef struct {
    uint32_t front_top;
    uint32_t front_bot;
    uint32_t bevel_top;
    uint32_t bevel_left;
    uint32_t border_col;
    int bevel_px;
    bool highlight;
} cube_style_t;

#define MAX_CUBES (BT_MEMPOOL_MAX_PROJ + BT_MEMPOOL_MAX_MINED)
static cube_style_t s_cube_styles[MAX_CUBES];

static bool ensure_cache_alloc(void)
{
    if (!s_last_st) s_last_st = calloc(1, sizeof(*s_last_st));
    if (!s_last_cfg) s_last_cfg = calloc(1, sizeof(*s_last_cfg));
    return (s_last_st != NULL && s_last_cfg != NULL);
}

static void pick_projected_palette(float median_fee, cube_style_t *cs)
{
    if (median_fee < 5.0f) {
        /* Low fee: rich mempool.space emerald/teal */
        cs->front_top  = 0x16A37A;
        cs->front_bot  = 0x107A68;
        cs->bevel_top  = 0x26D09E;
        cs->bevel_left = 0x0A4D41;
        cs->border_col = 0x34D399;
    } else if (median_fee <= 15.0f) {
        /* Medium fee: vibrant olive-green */
        cs->front_top  = 0x84A92C;
        cs->front_bot  = 0x527B24;
        cs->bevel_top  = 0xA3C942;
        cs->bevel_left = 0x345017;
        cs->border_col = 0xA3E635;
    } else {
        /* High fee: warm gold-amber */
        cs->front_top  = 0xD9951A;
        cs->front_bot  = 0x9A6A12;
        cs->bevel_top  = 0xF5B53B;
        cs->bevel_left = 0x68460A;
        cs->border_col = 0xFBBF24;
    }
    cs->highlight = false;
}

static void pick_mined_palette(bool is_tip, cube_style_t *cs)
{
    /* Iconic mempool.space royal-indigo / purple gradient */
    cs->front_top  = 0x5D4BD6;
    cs->front_bot  = 0x2D3891;
    cs->bevel_top  = 0x7A69EB;
    cs->bevel_left = 0x1C2363;
    cs->border_col = is_tip ? 0xA5B4FC : 0x6366F1;
    cs->highlight  = is_tip;
}

/* Custom LVGL 9 3D isometric-beveled block cube renderer */
static void on_cube_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    const cube_style_t *cs = (const cube_style_t *)lv_event_get_user_data(e);
    if (!cs) return;

    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    int d = cs->bevel_px;
    int fx1 = coords.x1 + d;
    int fy1 = coords.y1 + d;
    int fx2 = coords.x2;
    int fy2 = coords.y2;
    if (fx2 <= fx1 + 4 || fy2 <= fy1 + 4) return;

    /* 1. Top 3D bevel face (parallelogram meeting left bevel on crisp 45-deg miter) */
    lv_draw_rect_dsc_t strip;
    lv_draw_rect_dsc_init(&strip);
    strip.bg_color = bt_col(cs->bevel_top);
    strip.bg_opa = LV_OPA_COVER;
    strip.border_width = 0;
    strip.radius = 0;
    for (int i = 0; i < d; i++) {
        int sx1 = coords.x1 + i;
        int sx2 = coords.x2 - (d - i);
        lv_area_t ta = { sx1, coords.y1 + i, sx2, coords.y1 + i };
        if (ta.x2 >= ta.x1) lv_draw_rect(layer, &strip, &ta);
    }

    /* 2. Left 3D side bevel face (crisp 45-deg miter at top-left, meets bottom-left) */
    strip.bg_color = bt_col(cs->bevel_left);
    for (int i = 0; i < d; i++) {
        int sy1 = coords.y1 + i;
        int sy2 = coords.y2 - (d - i);
        lv_area_t la = { coords.x1 + i, sy1, coords.x1 + i, sy2 };
        if (la.y2 >= la.y1) lv_draw_rect(layer, &strip, &la);
    }

    /* 3. Front face with smooth vertical gradient */
    lv_draw_rect_dsc_t fd;
    lv_draw_rect_dsc_init(&fd);
    fd.radius = 2;
    fd.bg_opa = LV_OPA_COVER;
    fd.bg_color = bt_col(cs->front_top);
    fd.bg_grad.dir = LV_GRAD_DIR_VER;
    fd.bg_grad.stops_count = 2;
    fd.bg_grad.stops[0].color = bt_col(cs->front_top);
    fd.bg_grad.stops[0].frac = 0;
    fd.bg_grad.stops[0].opa = LV_OPA_COVER;
    fd.bg_grad.stops[1].color = bt_col(cs->front_bot);
    fd.bg_grad.stops[1].frac = 255;
    fd.bg_grad.stops[1].opa = LV_OPA_COVER;
    fd.border_color = bt_col(cs->border_col);
    fd.border_width = cs->highlight ? 2 : 1;
    fd.border_opa = cs->highlight ? LV_OPA_COVER : LV_OPA_60;
    lv_area_t fa = { fx1, fy1, fx2, fy2 };
    lv_draw_rect(layer, &fd, &fa);

    /* Subtle top specular edge highlight line on front face */
    lv_draw_rect_dsc_t edge;
    lv_draw_rect_dsc_init(&edge);
    edge.bg_color = bt_col(0xFFFFFF);
    edge.bg_opa = LV_OPA_20;
    edge.border_width = 0;
    lv_area_t ea = { fx1 + 1, fy1 + 1, fx2 - 1, fy1 + 2 };
    lv_draw_rect(layer, &edge, &ea);
}

static void create_cube_labels(lv_obj_t *cube, int d, int bw, int bh,
                               const char *l_fee, const char *l_range,
                               const char *l_btc, const char *l_tx,
                               const char *l_age, uint32_t btc_col, uint32_t sub_col)
{
    int fw = bw - d;
    int fh = bh - d;
    int fx = d;
    int fy = d;

    lv_obj_t *lf = bt_ui_make_label(cube, l_fee, BT_FONT_MD, BT_COL_TEXT, fx, fy + 10);
    lv_obj_set_width(lf, fw);
    lv_obj_set_style_text_align(lf, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *lr = bt_ui_make_label(cube, l_range, BT_FONT_XS, sub_col, fx, fy + 33);
    lv_obj_set_width(lr, fw);
    lv_obj_set_style_text_align(lr, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *lb = bt_ui_make_label(cube, l_btc, BT_FONT_MD, btc_col, fx, fy + (fh / 2) - 4);
    lv_obj_set_width(lb, fw);
    lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *lt = bt_ui_make_label(cube, l_tx, BT_FONT_XS, sub_col, fx, fy + fh - (l_age ? 40 : 26));
    lv_obj_set_width(lt, fw);
    lv_obj_set_style_text_align(lt, LV_TEXT_ALIGN_CENTER, 0);

    if (l_age && l_age[0]) {
        lv_obj_t *la = bt_ui_make_label(cube, l_age, BT_FONT_XS, sub_col, fx, fy + fh - 22);
        lv_obj_set_width(la, fw);
        lv_obj_set_style_text_align(la, LV_TEXT_ALIGN_CENTER, 0);
    }
}

static void make_pool_badge(lv_obj_t *parent, int x, int y, int w, const char *text,
                            uint32_t bg, uint32_t border, uint32_t fg)
{
    lv_obj_t *pill = lv_obj_create(parent);
    lv_obj_set_pos(pill, x, y);
    lv_obj_set_size(pill, w, 24);
    lv_obj_set_style_bg_color(pill, bt_col(bg), 0);
    lv_obj_set_style_border_color(pill, bt_col(border), 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_radius(pill, 6, 0);
    lv_obj_set_style_pad_all(pill, 0, 0);
    lv_obj_clear_flag(pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *lbl = lv_label_create(pill);
    lv_label_set_text(lbl, text);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(lbl, w - 8);
    lv_obj_set_style_text_font(lbl, BT_FONT_XS, 0);
    lv_obj_set_style_text_color(lbl, bt_col(fg), 0);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(lbl);
}

static void rebuild_strip(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_strip || !st) return;
    int32_t saved_scroll_x = lv_obj_get_scroll_x(s_strip);
    lv_obj_clean(s_strip);

    int d = (int)(10.0f * s_zoom);
    if (d < 8) d = 8;
    if (d > 14) d = 14;

    int fw = (int)(130.0f * s_zoom);
    int fh = (int)(152.0f * s_zoom);
    if (fw < 104) fw = 104;
    if (fw > 192) fw = 192;
    if (fh < 126) fh = 126;
    if (fh > 168) fh = 168;

    int bw = fw + d;
    int bh = fh + d;
    int cube_y = (256 - bh) / 2;
    int top_lbl_y = cube_y - 24;
    if (top_lbl_y < 6) top_lbl_y = 6;
    int bot_pill_y = cube_y + bh + 9;
    if (bot_pill_y > 224) bot_pill_y = 224;

    int x = 14;
    int style_idx = 0;

    /* Projected unconfirmed blocks (left of divider, ordered farthest -> next) */
    for (int i = st->mempool.proj_count - 1; i >= 0 && style_idx < MAX_CUBES; i--) {
        const bt_projected_block_t *pb = &st->mempool.projected[i];
        cube_style_t *cs = &s_cube_styles[style_idx++];
        pick_projected_palette(pb->median_fee_sat_vb, cs);
        cs->bevel_px = d;

        char top_t[32];
        snprintf(top_t, sizeof(top_t), "In ~%d Min", (i + 1) * 10);
        lv_obj_t *tl = bt_ui_make_label(s_strip, top_t, BT_FONT_XS, 0x9CA3AF, x + d, top_lbl_y + 4);
        lv_obj_set_width(tl, fw);
        lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_t *cube = lv_obj_create(s_strip);
        lv_obj_set_pos(cube, x, cube_y);
        lv_obj_set_size(cube, bw, bh);
        lv_obj_set_style_bg_opa(cube, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(cube, 0, 0);
        lv_obj_set_style_pad_all(cube, 0, 0);
        lv_obj_clear_flag(cube, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(cube, on_cube_draw, LV_EVENT_DRAW_MAIN, cs);

        char fb[16], l_fee[32], l_rng[32], l_btc[24], l_tx[48], txb[24];
        bt_fmt_fee(pb->median_fee_sat_vb, fb, sizeof(fb));
        snprintf(l_fee, sizeof(l_fee), "~%s sat/vB", fb);
        snprintf(l_rng, sizeof(l_rng), "%.0f - %.0f sat/vB", pb->fee_min_sat_vb, pb->fee_max_sat_vb);
        snprintf(l_btc, sizeof(l_btc), "%.2f BTC", pb->total_fee_btc);
        bt_fmt_int_sep((int64_t)pb->tx_count, ',', txb, sizeof(txb));
        snprintf(l_tx, sizeof(l_tx), "%s TX | %.2f MB", txb, pb->vsize_mb > 0.0f ? pb->vsize_mb : 1.50f);

        create_cube_labels(cube, d, bw, bh, l_fee, l_rng, l_btc, l_tx, NULL, BT_COL_TEXT, 0xE2F8F0);
        make_pool_badge(s_strip, x + d + 10, bot_pill_y, fw - 20,
                        (i == 0) ? "Next Block" : "Mempool", 0x0C1714, cs->border_col, 0xA7F3D0);
        x += bw + 12;
    }

    int divider_x = x;
    /* Crisp glowing/dashed vertical divider between unconfirmed & mined */
    for (int dy = 12; dy < 244; dy += 14) {
        lv_obj_t *dash = lv_obj_create(s_strip);
        lv_obj_set_pos(dash, x + 2, dy);
        lv_obj_set_size(dash, 2, 9);
        lv_obj_set_style_bg_color(dash, bt_col(BT_COL_AMBER), 0);
        lv_obj_set_style_bg_opa(dash, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dash, 0, 0);
        lv_obj_set_style_radius(dash, 1, 0);
        lv_obj_clear_flag(dash, LV_OBJ_FLAG_CLICKABLE);
    }
    x += 20;

    /* Confirmed mined blocks (right of divider, tip first) */
    for (int i = 0; i < st->mempool.mined_count && style_idx < MAX_CUBES; i++) {
        const bt_block_info_t *mb = &st->mempool.mined[i];
        cube_style_t *cs = &s_cube_styles[style_idx++];
        pick_mined_palette(i == 0, cs);
        cs->bevel_px = d;

        char hbuf[24];
        snprintf(hbuf, sizeof(hbuf), "%lu", (unsigned long)mb->height);
        lv_obj_t *hl = bt_ui_make_label(s_strip, hbuf, BT_FONT_MD, i == 0 ? 0x38BDF8 : 0x93C5FD,
                                        x + d, top_lbl_y);
        lv_obj_set_width(hl, fw);
        lv_obj_set_style_text_align(hl, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_t *cube = lv_obj_create(s_strip);
        lv_obj_set_pos(cube, x, cube_y);
        lv_obj_set_size(cube, bw, bh);
        lv_obj_set_style_bg_opa(cube, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(cube, 0, 0);
        lv_obj_set_style_pad_all(cube, 0, 0);
        lv_obj_clear_flag(cube, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(cube, on_cube_draw, LV_EVENT_DRAW_MAIN, cs);

        char fb[16], l_fee[32], l_rng[32], l_btc[24], l_tx[48], txb[24], age[24];
        bt_fmt_fee(mb->median_fee_sat_vb, fb, sizeof(fb));
        snprintf(l_fee, sizeof(l_fee), "~%s sat/vB", fb);
        if (mb->fee_max_sat_vb > 0.0f) {
            snprintf(l_rng, sizeof(l_rng), "%.0f - %.0f sat/vB", mb->fee_min_sat_vb, mb->fee_max_sat_vb);
        } else {
            snprintf(l_rng, sizeof(l_rng), "confirmed");
        }
        snprintf(l_btc, sizeof(l_btc), "%.2f BTC", mb->total_fee_btc);
        bt_fmt_int_sep((int64_t)mb->tx_count, ',', txb, sizeof(txb));
        snprintf(l_tx, sizeof(l_tx), "%s TX | %.2f MB", txb, mb->size_mb);
        bt_fmt_age(mb->timestamp, st->sys.now_epoch, (cfg && cfg->language[0] == 'e'), age, sizeof(age));

        create_cube_labels(cube, d, bw, bh, l_fee, l_rng, l_btc, l_tx, age, 0xFDE68A, 0xE0E7FF);
        make_pool_badge(s_strip, x + d + 6, bot_pill_y, fw - 12,
                        mb->pool[0] ? mb->pool : "Unknown", 0x131A2E, 0x4F46E5, 0xE0E7FF);
        x += bw + 12;
    }

    s_cache_tip = st->mempool.tip_height;
    s_cache_proj = st->mempool.proj_count;
    s_cache_mined = st->mempool.mined_count;
    s_cache_zoom = s_zoom;
    s_cache_proj_fee0 = (st->mempool.proj_count > 0) ? st->mempool.projected[0].median_fee_sat_vb : -1.0f;
    s_cache_cur = cfg ? cfg->currency : BT_CUR_EUR;

    if (!s_initial_centered && divider_x > 0) {
        s_initial_centered = true;
        int32_t target_x = (int32_t)divider_x - ((BT_SCR_W - 28) / 2) + 8;
        if (target_x < 0) target_x = 0;
        lv_obj_scroll_to_x(s_strip, target_x, LV_ANIM_OFF);
    } else if (saved_scroll_x > 0) {
        lv_obj_scroll_to_x(s_strip, saved_scroll_x, LV_ANIM_OFF);
    }
}

static void on_mode_btn(lv_event_t *e)
{
    bool cls = ((intptr_t)lv_event_get_user_data(e) == 0);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) {
        bt_state_get_settings(cfg);
        cfg->block_classic_mode = cls;
        bt_state_set_settings(cfg, true);
        free(cfg);
    }
    bt_scr_mempool_set_classic(cls);
}

static void on_zoom_btn(lv_event_t *e)
{
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    if (dir == 0) {
        s_zoom = 1.0f;
        if (s_has_data && s_last_st && s_last_cfg) rebuild_strip(s_last_st, s_last_cfg);
    } else {
        bt_scr_mempool_zoom(dir > 0 ? 1.18f : 0.85f);
    }
}

lv_obj_t *bt_scr_mempool_create(void)
{
    s_scr = bt_ui_make_screen();

    s_btn_classic = bt_ui_make_pill_btn(s_scr, "Klassisch", 24, 34, 110, 34,
                                        false, on_mode_btn, (void *)(intptr_t)0);
    s_btn_live = bt_ui_make_pill_btn(s_scr, "Mempool Live", 142, 34, 130, 34,
                                     true, on_mode_btn, (void *)(intptr_t)1);

    /* Zoom controls */
    bt_ui_make_pill_btn(s_scr, "-", 626, 34, 44, 34, false, on_zoom_btn, (void *)(intptr_t)-1);
    bt_ui_make_pill_btn(s_scr, "+", 676, 34, 44, 34, false, on_zoom_btn, (void *)(intptr_t)1);
    bt_ui_make_pill_btn(s_scr, "1:1", 726, 34, 50, 34, false, on_zoom_btn, (void *)(intptr_t)0);

    /* CLASSIC VIEW */
    s_classic_box = lv_obj_create(s_scr);
    lv_obj_set_pos(s_classic_box, 24, 82);
    lv_obj_set_size(s_classic_box, 752, 372);
    lv_obj_set_style_bg_color(s_classic_box, bt_col(BT_COL_CARD), 0);
    lv_obj_set_style_border_color(s_classic_box, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_width(s_classic_box, 1, 0);
    lv_obj_set_style_radius(s_classic_box, 10, 0);
    lv_obj_set_style_pad_all(s_classic_box, 0, 0);
    lv_obj_clear_flag(s_classic_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    bt_ui_add_brackets(s_classic_box, BT_COL_AMBER, 22, 3);

    lv_obj_t *cube = lv_obj_create(s_classic_box);
    lv_obj_set_pos(cube, 340, 36);
    lv_obj_set_size(cube, 72, 72);
    lv_obj_set_style_bg_color(cube, bt_col(BT_COL_AMBER), 0);
    lv_obj_set_style_radius(cube, 12, 0);
    lv_obj_set_style_border_color(cube, bt_col(0xFBBF24), 0);
    lv_obj_set_style_border_width(cube, 3, 0);
    lv_obj_set_style_pad_all(cube, 0, 0);
    lv_obj_clear_flag(cube, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *cubel = bt_ui_make_label(cube, LV_SYMBOL_CHARGE, BT_FONT_HERO, 0x000000, 0, 0);
    lv_obj_center(cubel);

    lv_obj_t *sub = bt_ui_make_label(s_classic_box, "CURRENT BLOCK HEIGHT", BT_FONT_MD, BT_COL_TEXT_DIM, 0, 128);
    lv_obj_set_width(sub, 750);
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);

    s_cls_height = lv_label_create(s_classic_box);
    lv_label_set_text(s_cls_height, "------");
    lv_obj_set_style_text_font(s_cls_height, BT_FONT_MEGA, 0);
    lv_obj_set_style_text_color(s_cls_height, bt_col(BT_COL_TEXT), 0);
    lv_obj_set_style_transform_scale(s_cls_height, 560, 0);
    lv_obj_set_style_transform_pivot_x(s_cls_height, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(s_cls_height, LV_PCT(50), 0);
    lv_obj_align(s_cls_height, LV_ALIGN_CENTER, 0, 26);

    s_cls_pool = bt_ui_make_label(s_classic_box, "--", BT_FONT_XL, BT_COL_AMBER, 0, 286);
    lv_obj_set_width(s_cls_pool, 750);
    lv_obj_set_style_text_align(s_cls_pool, LV_TEXT_ALIGN_CENTER, 0);

    s_cls_meta = bt_ui_make_label(s_classic_box, "-- TX  |  -- sat/vB",
                                  BT_FONT_LG, BT_COL_TEXT_DIM, 0, 324);
    lv_obj_set_width(s_cls_meta, 750);
    lv_obj_set_style_text_align(s_cls_meta, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(s_classic_box, LV_OBJ_FLAG_HIDDEN);

    /* MEMPOOL LIVE VIEW */
    s_live_box = lv_obj_create(s_scr);
    lv_obj_set_pos(s_live_box, 0, 78);
    lv_obj_set_size(s_live_box, BT_SCR_W, 392);
    lv_obj_set_style_bg_opa(s_live_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_live_box, 0, 0);
    lv_obj_set_style_pad_all(s_live_box, 0, 0);
    lv_obj_clear_flag(s_live_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    bt_ui_make_label(s_live_box, "MEMPOOL (PROJECTED)", BT_FONT_XS, 0x34D399, 24, 0);
    bt_ui_make_label(s_live_box, "CONFIRMED BLOCKS", BT_FONT_XS, 0x818CF8, 598, 0);

    s_strip = lv_obj_create(s_live_box);
    lv_obj_set_pos(s_strip, 14, 18);
    lv_obj_set_size(s_strip, BT_SCR_W - 28, 256);
    lv_obj_set_style_bg_color(s_strip, bt_col(0x0B0E17), 0);
    lv_obj_set_style_border_color(s_strip, bt_col(0x1E2536), 0);
    lv_obj_set_style_border_width(s_strip, 1, 0);
    lv_obj_set_style_radius(s_strip, 10, 0);
    lv_obj_set_style_pad_all(s_strip, 0, 0);
    lv_obj_set_scroll_dir(s_strip, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(s_strip, LV_SCROLLBAR_MODE_AUTO);

    /* Bottom mempool.space-style TRANSACTION FEES bar */
    lv_obj_t *fee_card = bt_ui_make_card(s_live_box, 24, 286, 752, 92);
    bt_ui_add_brackets(fee_card, BT_COL_BRACKET, 12, 2);
    bt_ui_make_label(fee_card, "TRANSACTION FEES", BT_FONT_XS, BT_COL_TEXT_MUT, 16, 8);

    /* Own Node status pill (hidden unless active & reachable) */
    s_node_pill = lv_obj_create(fee_card);
    lv_obj_set_pos(s_node_pill, 168, 5);
    lv_obj_set_size(s_node_pill, 128, 20);
    lv_obj_set_style_bg_color(s_node_pill, bt_col(0x0E2A1E), 0);
    lv_obj_set_style_border_color(s_node_pill, bt_col(BT_COL_GREEN), 0);
    lv_obj_set_style_border_width(s_node_pill, 1, 0);
    lv_obj_set_style_radius(s_node_pill, 10, 0);
    lv_obj_set_style_pad_all(s_node_pill, 0, 0);
    lv_obj_clear_flag(s_node_pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_node_pill_lbl = lv_label_create(s_node_pill);
    lv_label_set_text(s_node_pill_lbl, "OWN NODE");
    lv_obj_set_style_text_font(s_node_pill_lbl, BT_FONT_XS, 0);
    lv_obj_set_style_text_color(s_node_pill_lbl, bt_col(BT_COL_GREEN), 0);
    lv_obj_center(s_node_pill_lbl);
    lv_obj_add_flag(s_node_pill, LV_OBJ_FLAG_HIDDEN);

    s_moscow_lbl = bt_ui_make_label(fee_card, "MOSCOW TIME: -- SATS/1 EUR", BT_FONT_XS, BT_COL_AMBER, 420, 8);
    lv_obj_set_width(s_moscow_lbl, 314);
    lv_obj_set_style_text_align(s_moscow_lbl, LV_TEXT_ALIGN_RIGHT, 0);

    const char *ft[4] = { "NO PRIORITY", "LOW PRIORITY", "MEDIUM PRIORITY", "HIGH PRIORITY" };
    const uint32_t fc[4] = { BT_COL_TEXT_DIM, BT_COL_GREEN, BT_COL_AMBER, BT_COL_RED };
    for (int i = 0; i < 4; i++) {
        int fx = 16 + i * 184;
        bt_ui_make_label(fee_card, ft[i], BT_FONT_XS, fc[i], fx, 29);
        s_fee_val[i] = bt_ui_make_label(fee_card, "-- sat/vB", BT_FONT_LG, BT_COL_TEXT, fx, 46);
        s_fee_fiat[i] = bt_ui_make_label(fee_card, "-- EUR", BT_FONT_XS, BT_COL_TEXT_DIM, fx, 69);
    }

    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_mempool_set_classic(bool classic)
{
    if (!s_classic_box || !s_live_box) return;
    bt_ui_set_pill_active(s_btn_classic, classic);
    bt_ui_set_pill_active(s_btn_live, !classic);
    if (classic) {
        lv_obj_clear_flag(s_classic_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_live_box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_classic_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_live_box, LV_OBJ_FLAG_HIDDEN);
    }
}

void bt_scr_mempool_zoom(float ratio)
{
    float prev = s_zoom;
    s_zoom *= ratio;
    if (s_zoom < 0.72f) s_zoom = 0.72f;
    if (s_zoom > 1.45f) s_zoom = 1.45f;
    if (fabsf(s_zoom - prev) > 0.01f && s_has_data && s_last_st && s_last_cfg) {
        rebuild_strip(s_last_st, s_last_cfg);
    }
}

void bt_scr_mempool_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg) return;
    if (ensure_cache_alloc()) {
        *s_last_st = *st;
        *s_last_cfg = *cfg;
        s_has_data = true;
    }

    bt_scr_mempool_set_classic(cfg->block_classic_mode);

    char buf[80];
    if (st->mempool.tip_height > 0) {
        snprintf(buf, sizeof(buf), "%lu", (unsigned long)st->mempool.tip_height);
    } else {
        snprintf(buf, sizeof(buf), "------");
    }
    lv_label_set_text(s_cls_height, buf);
    if (st->mempool.mined_count > 0) {
        const bt_block_info_t *b0 = &st->mempool.mined[0];
        lv_label_set_text(s_cls_pool, b0->pool);
        char age[24], fb[16];
        bt_fmt_age(b0->timestamp, st->sys.now_epoch, (cfg->language[0] == 'e'), age, sizeof(age));
        bt_fmt_fee(b0->median_fee_sat_vb, fb, sizeof(fb));
        snprintf(buf, sizeof(buf), "%u TX  |  ~%s sat/vB  |  %s", b0->tx_count, fb, age);
        lv_label_set_text(s_cls_meta, buf);
    }

    if (s_node_pill) {
        if (st->node.active && st->node.reachable) {
            lv_label_set_text(s_node_pill_lbl, st->node.source_label[0] ? st->node.source_label : "OWN NODE");
            lv_obj_clear_flag(s_node_pill, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_node_pill, LV_OBJ_FLAG_HIDDEN);
        }
    }

    float proj_fee0 = (st->mempool.proj_count > 0) ? st->mempool.projected[0].median_fee_sat_vb : -1.0f;
    bool strip_dirty = (st->mempool.tip_height != s_cache_tip) ||
                       (st->mempool.proj_count != s_cache_proj) ||
                       (st->mempool.mined_count != s_cache_mined) ||
                       (fabsf(s_zoom - s_cache_zoom) > 0.01f) ||
                       (fabsf(proj_fee0 - s_cache_proj_fee0) > 0.05f) ||
                       (cfg->currency != s_cache_cur);
    if (strip_dirty) {
        rebuild_strip(st, cfg);
    }

    /* Ordered left->right: No Priority, Low, Medium, High (mempool.space convention) */
    float fees[4] = {
        st->mempool.fees.minimum_fee,
        st->mempool.fees.hour_fee,
        st->mempool.fees.half_hour_fee,
        st->mempool.fees.fastest_fee
    };
    double btc_price = st->price.price[cfg->currency];
    for (int i = 0; i < 4; i++) {
        char fb[16];
        bt_fmt_fee(fees[i], fb, sizeof(fb));
        snprintf(buf, sizeof(buf), "%s sat/vB", fb);
        lv_label_set_text(s_fee_val[i], buf);
        double fiat = (fees[i] * 140.0 / 1e8) * btc_price;
        snprintf(buf, sizeof(buf), "%.2f %s / TX", fiat, bt_currency_code(cfg->currency));
        lv_label_set_text(s_fee_fiat[i], buf);
    }
    char ms[24];
    bt_fmt_moscow_time(btc_price, cfg->currency, ms, sizeof(ms));
    snprintf(buf, sizeof(buf), "MOSCOW TIME: %s SATS / 1 %s", ms, bt_currency_code(cfg->currency));
    lv_label_set_text(s_moscow_lbl, buf);
}
