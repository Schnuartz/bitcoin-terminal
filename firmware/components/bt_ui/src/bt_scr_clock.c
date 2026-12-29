#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_ui_world_data.h"
#include "bt_calendar.h"
#include "bt_format.h"
#include "bt_state.h"
#include "bt_audio.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_btn_single = NULL;
static lv_obj_t *s_btn_world = NULL;
static lv_obj_t *s_single_box = NULL;
static lv_obj_t *s_world_box = NULL;
static lv_obj_t *s_map_ov = NULL;

/* Single clock */
static lv_obj_t *s_big_time = NULL;
static lv_obj_t *s_big_date = NULL;
static lv_obj_t *s_big_cal = NULL;

/* 2x2 World clock */
static lv_obj_t *s_city_name[4] = { 0 };
static lv_obj_t *s_city_time[4] = { 0 };
static lv_obj_t *s_city_meta[4] = { 0 };
static lv_obj_t *s_city_ico[4] = { 0 };

/* Interactive Dot-Matrix World Map Picker (custom draw — zero hundreds of objects!) */
#define MAP_CW 752
#define MAP_CH 316

static lv_obj_t *s_map_canvas = NULL;
static lv_obj_t *s_map_title = NULL;
static lv_obj_t *s_map_sel_lbl = NULL;
static int s_edit_slot = 0;
static int s_sel_city_idx = 0;
static float s_map_zoom = 1.0f;
static float s_map_pan_x = 0.0f;
static float s_map_pan_y = 0.0f;
static lv_point_t s_drag_start = { 0, 0 };
static lv_point_t s_drag_last = { 0, 0 };
static bool s_dragging = false;

static void clamp_map_pan(void)
{
    if (s_map_zoom <= 1.001f) {
        s_map_pan_x = 0.0f;
        s_map_pan_y = 0.0f;
        return;
    }
    float max_x = ((float)MAP_CW * (s_map_zoom - 1.0f)) * 0.5f;
    float max_y = ((float)MAP_CH * (s_map_zoom - 1.0f)) * 0.5f;
    if (s_map_pan_x > max_x) s_map_pan_x = max_x;
    if (s_map_pan_x < -max_x) s_map_pan_x = -max_x;
    if (s_map_pan_y > max_y) s_map_pan_y = max_y;
    if (s_map_pan_y < -max_y) s_map_pan_y = -max_y;
}

static void update_map_sel_label(void)
{
    const bt_city_cfg_t *sc = bt_world_city_get((size_t)s_sel_city_idx);
    if (sc && s_map_sel_lbl) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Selected: %s (UTC%+d)", sc->name, sc->utc_offset_min / 60);
        lv_label_set_text(s_map_sel_lbl, buf);
    }
}

static void map_geometry(float *dot_sp_x, float *dot_sp_y, float *off_x, float *off_y, int *dot_sz)
{
    float spx = ((float)MAP_CW / (float)BT_MAP_COLS) * s_map_zoom;
    float spy = ((float)MAP_CH / (float)BT_MAP_ROWS) * s_map_zoom;
    int sz = (int)(4.0f * s_map_zoom);
    if (sz < 4) sz = 4;
    if (sz > 8) sz = 8;
    clamp_map_pan();
    *dot_sp_x = spx;
    *dot_sp_y = spy;
    *off_x = (MAP_CW - BT_MAP_COLS * spx) * 0.5f + s_map_pan_x;
    *off_y = (MAP_CH - BT_MAP_ROWS * spy) * 0.5f + s_map_pan_y;
    *dot_sz = sz;
}

static void on_map_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(s_map_canvas, &coords);

    float spx, spy, off_x, off_y;
    int dot_sz;
    map_geometry(&spx, &spy, &off_x, &off_y, &dot_sz);

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = bt_col(0x2E3848);
    dsc.bg_opa = LV_OPA_COVER;
    dsc.radius = dot_sz / 2;
    dsc.border_width = 0;

    /* Dot-matrix continents */
    for (int r = 0; r < BT_MAP_ROWS; r++) {
        const char *row = BT_WORLD_MAP_ROWS[r];
        int py = (int)coords.y1 + (int)(off_y + r * spy);
        if (py + dot_sz < coords.y1 || py > coords.y2) continue;
        for (int c = 0; c < BT_MAP_COLS; c++) {
            if (row[c] != '#') continue;
            int px = (int)coords.x1 + (int)(off_x + c * spx);
            if (px + dot_sz < coords.x1 || px > coords.x2) continue;
            lv_area_t a = { px, py, px + dot_sz - 1, py + dot_sz - 1 };
            lv_draw_rect(layer, &dsc, &a);
        }
    }

    /* City pins */
    size_t n = bt_world_cities_count();
    int sel_px = -1, sel_py = -1;
    const char *sel_name = NULL;

    for (size_t i = 0; i < n; i++) {
        const bt_city_cfg_t *city = bt_world_city_get(i);
        float nx, ny;
        bt_world_latlon_to_xy(city->lat, city->lon, &nx, &ny);
        int px = (int)coords.x1 + (int)(off_x + nx * (float)BT_MAP_COLS * spx);
        int py = (int)coords.y1 + (int)(off_y + ny * (float)BT_MAP_ROWS * spy);
        if (px < coords.x1 - 8 || px > coords.x2 + 8 || py < coords.y1 - 8 || py > coords.y2 + 8) continue;
        bool sel = ((int)i == s_sel_city_idx);
        int sz = sel ? 14 : 8;
        lv_draw_rect_dsc_t pd;
        lv_draw_rect_dsc_init(&pd);
        pd.bg_color = bt_col(sel ? BT_COL_AMBER : BT_COL_GREEN);
        pd.bg_opa = LV_OPA_COVER;
        pd.radius = sz / 2;
        pd.border_color = bt_col(0xFFFFFF);
        pd.border_width = sel ? 2 : 0;
        lv_area_t pa = { px - sz / 2, py - sz / 2, px + sz / 2, py + sz / 2 };
        lv_draw_rect(layer, &pd, &pa);
        if (sel) {
            sel_px = px;
            sel_py = py;
            sel_name = city->name;
        }
    }

    /* Draw selected city name tag cleanly on top */
    if (sel_name) {
        lv_draw_label_dsc_t ld;
        lv_draw_label_dsc_init(&ld);
        ld.color = bt_col(BT_COL_AMBER);
        ld.font = BT_FONT_SM;
        ld.text = sel_name;
        int tx = sel_px + 11;
        if (tx + 120 > coords.x2) tx = sel_px - 110;
        int ty = sel_py - 8;
        if (ty < coords.y1 + 2) ty = coords.y1 + 2;
        if (ty + 18 > coords.y2) ty = coords.y2 - 18;
        lv_area_t ta = { tx, ty, tx + 160, ty + 20 };
        lv_draw_label(layer, &ld, &ta);
    }
}

static void on_map_pressed(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_indev_get_point(indev, &s_drag_start);
    s_drag_last = s_drag_start;
    s_dragging = true;
}

static void on_map_pressing(lv_event_t *e)
{
    (void)e;
    if (!s_dragging) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    int dx = pt.x - s_drag_last.x;
    int dy = pt.y - s_drag_last.y;
    s_drag_last = pt;
    if (s_map_zoom > 1.001f && (dx != 0 || dy != 0)) {
        s_map_pan_x += (float)dx;
        s_map_pan_y += (float)dy;
        clamp_map_pan();
        lv_obj_invalidate(s_map_canvas);
    }
}

static void on_map_released(lv_event_t *e)
{
    (void)e;
    if (!s_dragging) return;
    s_dragging = false;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);

    int tdx = pt.x - s_drag_start.x;
    int tdy = pt.y - s_drag_start.y;
    if (tdx * tdx + tdy * tdy >= 14 * 14) return; /* was a pan drag */

    /* Short tap: select nearest city pin within 36 px */
    lv_area_t coords;
    lv_obj_get_coords(s_map_canvas, &coords);
    float spx, spy, off_x, off_y;
    int dot_sz;
    map_geometry(&spx, &spy, &off_x, &off_y, &dot_sz);

    float local_x = (float)(pt.x - coords.x1);
    float local_y = (float)(pt.y - coords.y1);
    int best_idx = -1;
    float best_d2 = 36.0f * 36.0f;

    size_t n = bt_world_cities_count();
    for (size_t i = 0; i < n; i++) {
        const bt_city_cfg_t *city = bt_world_city_get(i);
        float nx, ny;
        bt_world_latlon_to_xy(city->lat, city->lon, &nx, &ny);
        float cx = off_x + nx * (float)BT_MAP_COLS * spx;
        float cy = off_y + ny * (float)BT_MAP_ROWS * spy;
        float dx = local_x - cx;
        float dy = local_y - cy;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_idx = (int)i;
        }
    }

    if (best_idx >= 0) {
        s_sel_city_idx = best_idx;
        update_map_sel_label();
        lv_obj_invalidate(s_map_canvas);
        bt_audio_play(BT_SOUND_TOUCH_CLICK);
    }
}

static void on_clock_mode(lv_event_t *e)
{
    bool w = ((intptr_t)lv_event_get_user_data(e) == 1);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) {
        bt_state_get_settings(cfg);
        cfg->clock_world_mode = w;
        bt_state_set_settings(cfg, true);
        free(cfg);
    }
    bt_scr_clock_set_world(w);
}

static void on_city_card_click(lv_event_t *e)
{
    int slot = (int)(intptr_t)lv_event_get_user_data(e);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_scr_clock_open_map(slot, true);
}

static void on_map_zoom(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    if (d == 0) {
        s_map_zoom = 1.0f;
        s_map_pan_x = 0.0f;
        s_map_pan_y = 0.0f;
    } else if (d > 0) {
        s_map_zoom *= 1.3f;
        if (s_map_zoom > 2.4f) s_map_zoom = 2.4f;
    } else {
        s_map_zoom *= 0.77f;
        if (s_map_zoom < 1.0f) s_map_zoom = 1.0f;
    }
    clamp_map_pan();
    if (s_map_canvas) lv_obj_invalidate(s_map_canvas);
}

static void on_map_cancel(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_scr_clock_open_map(s_edit_slot, false);
}

static void on_map_apply(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    const bt_city_cfg_t *c = bt_world_city_get((size_t)s_sel_city_idx);
    if (c && s_edit_slot >= 0 && s_edit_slot < BT_MAX_WORLD_CITIES) {
        bt_settings_t *cfg = calloc(1, sizeof(*cfg));
        if (cfg) {
            bt_state_get_settings(cfg);
            cfg->cities[s_edit_slot] = *c;
            bt_state_set_settings(cfg, true);
            free(cfg);
        }
    }
    bt_scr_clock_open_map(s_edit_slot, false);
}

lv_obj_t *bt_scr_clock_create(void)
{
    s_scr = bt_ui_make_screen();
    s_btn_single = bt_ui_make_pill_btn(s_scr, "Uhr", 24, 34, 90, 34, true, on_clock_mode, (void *)(intptr_t)0);
    s_btn_world = bt_ui_make_pill_btn(s_scr, "Weltuhr", 122, 34, 108, 34, false, on_clock_mode, (void *)(intptr_t)1);

    /* SINGLE BIG CLOCK */
    s_single_box = lv_obj_create(s_scr);
    lv_obj_set_pos(s_single_box, 24, 82);
    lv_obj_set_size(s_single_box, 752, 372);
    lv_obj_set_style_bg_color(s_single_box, bt_col(BT_COL_CARD), 0);
    lv_obj_set_style_border_color(s_single_box, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_width(s_single_box, 1, 0);
    lv_obj_set_style_radius(s_single_box, 10, 0);
    lv_obj_set_style_pad_all(s_single_box, 0, 0);
    lv_obj_clear_flag(s_single_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    bt_ui_add_brackets(s_single_box, BT_COL_AMBER, 22, 3);

    s_big_time = lv_label_create(s_single_box);
    lv_label_set_text(s_big_time, "12:00");
    lv_obj_set_style_text_font(s_big_time, BT_FONT_MEGA, 0);
    lv_obj_set_style_text_color(s_big_time, bt_col(BT_COL_TEXT), 0);
    lv_obj_set_style_transform_scale(s_big_time, 660, 0);
    lv_obj_set_style_transform_pivot_x(s_big_time, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(s_big_time, LV_PCT(50), 0);
    lv_obj_align(s_big_time, LV_ALIGN_CENTER, 0, -28);

    s_big_date = bt_ui_make_label(s_single_box, "Mo, 28. Dez 2026", BT_FONT_XXL, BT_COL_TEXT_DIM, 0, 260);
    lv_obj_set_width(s_big_date, 750);
    lv_obj_set_style_text_align(s_big_date, LV_TEXT_ALIGN_CENTER, 0);

    s_big_cal = bt_ui_make_label(s_single_box, "Bitcoin Kalender", BT_FONT_MD, BT_COL_AMBER, 0, 314);
    lv_obj_set_width(s_big_cal, 750);
    lv_obj_set_style_text_align(s_big_cal, LV_TEXT_ALIGN_CENTER, 0);

    /* 2x2 WORLD CLOCK */
    s_world_box = lv_obj_create(s_scr);
    lv_obj_set_pos(s_world_box, 0, 78);
    lv_obj_set_size(s_world_box, BT_SCR_W, 384);
    lv_obj_set_style_bg_opa(s_world_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_world_box, 0, 0);
    lv_obj_set_style_pad_all(s_world_box, 0, 0);
    lv_obj_clear_flag(s_world_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < 4; i++) {
        int col = i % 2, row = i / 2;
        lv_obj_t *c = bt_ui_make_card(s_world_box, 24 + col * 384, 6 + row * 190, 368, 174);
        bt_ui_add_brackets(c, i == 0 ? BT_COL_AMBER : BT_COL_BRACKET, 14, 2);
        s_city_name[i] = bt_ui_make_label(c, "Berlin", BT_FONT_XL, BT_COL_AMBER, 22, 18);
        s_city_ico[i] = bt_ui_make_label(c, "DAY", BT_FONT_XS, BT_COL_YELLOW, 270, 22);
        lv_obj_set_width(s_city_ico[i], 76);
        lv_obj_set_style_text_align(s_city_ico[i], LV_TEXT_ALIGN_RIGHT, 0);

        s_city_time[i] = lv_label_create(c);
        lv_label_set_text(s_city_time[i], "12:00");
        lv_obj_set_style_text_font(s_city_time[i], BT_FONT_MEGA, 0);
        lv_obj_set_style_text_color(s_city_time[i], bt_col(BT_COL_TEXT), 0);
        lv_obj_set_pos(s_city_time[i], 22, 58);

        s_city_meta[i] = bt_ui_make_label(c, "+0h | Tap to change", BT_FONT_SM, BT_COL_TEXT_DIM, 22, 130);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, on_city_card_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_add_flag(s_world_box, LV_OBJ_FLAG_HIDDEN);

    /* DOT-MATRIX WORLD MAP PICKER OVERLAY */
    s_map_ov = lv_obj_create(s_scr);
    lv_obj_set_pos(s_map_ov, 0, 28);
    lv_obj_set_size(s_map_ov, BT_SCR_W, BT_SCR_H - 28);
    lv_obj_set_style_bg_color(s_map_ov, bt_col(BT_COL_BG), 0);
    lv_obj_set_style_border_width(s_map_ov, 0, 0);
    lv_obj_set_style_pad_all(s_map_ov, 0, 0);
    lv_obj_clear_flag(s_map_ov, LV_OBJ_FLAG_SCROLLABLE);

    s_map_title = bt_ui_make_label(s_map_ov, "SELECT CITY | SLOT 1", BT_FONT_LG, BT_COL_AMBER, 24, 12);
    bt_ui_make_pill_btn(s_map_ov, "-", 540, 6, 44, 34, false, on_map_zoom, (void *)(intptr_t)-1);
    bt_ui_make_pill_btn(s_map_ov, "+", 590, 6, 44, 34, false, on_map_zoom, (void *)(intptr_t)1);
    bt_ui_make_pill_btn(s_map_ov, "Whole world", 640, 6, 136, 34, false, on_map_zoom, (void *)(intptr_t)0);

    s_map_canvas = lv_obj_create(s_map_ov);
    lv_obj_set_pos(s_map_canvas, 24, 52);
    lv_obj_set_size(s_map_canvas, MAP_CW, MAP_CH);
    lv_obj_set_style_bg_color(s_map_canvas, bt_col(0x0B0E14), 0);
    lv_obj_set_style_border_color(s_map_canvas, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_width(s_map_canvas, 1, 0);
    lv_obj_set_style_radius(s_map_canvas, 8, 0);
    lv_obj_set_style_pad_all(s_map_canvas, 0, 0);
    lv_obj_set_style_clip_corner(s_map_canvas, true, 0);
    lv_obj_clear_flag(s_map_canvas, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_map_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_map_canvas, on_map_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_map_canvas, on_map_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_map_canvas, on_map_pressing, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_map_canvas, on_map_released, LV_EVENT_RELEASED, NULL);

    s_map_sel_lbl = bt_ui_make_label(s_map_ov, "Selected: Berlin (UTC+1)", BT_FONT_MD, BT_COL_TEXT, 24, 392);
    bt_ui_make_pill_btn(s_map_ov, "Cancel", 522, 384, 120, 40, false, on_map_cancel, NULL);
    bt_ui_make_pill_btn(s_map_ov, "Apply", 652, 384, 124, 40, true, on_map_apply, NULL);

    lv_obj_add_flag(s_map_ov, LV_OBJ_FLAG_HIDDEN);
    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_clock_set_world(bool world)
{
    if (!s_single_box || !s_world_box) return;
    bt_ui_set_pill_active(s_btn_single, !world);
    bt_ui_set_pill_active(s_btn_world, world);
    if (world) {
        lv_obj_add_flag(s_single_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_world_box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(s_single_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_world_box, LV_OBJ_FLAG_HIDDEN);
    }
}

void bt_scr_clock_open_map(int city_slot, bool open)
{
    s_edit_slot = (city_slot >= 0 && city_slot < 4) ? city_slot : 0;
    if (!s_map_ov) return;
    if (open) {
        char tb[40];
        snprintf(tb, sizeof(tb), "SELECT CITY  |  SLOT %d", s_edit_slot + 1);
        lv_label_set_text(s_map_title, tb);

        /* C3: Initialize selection to currently assigned city in this slot */
        s_sel_city_idx = 0;
        bt_settings_t *cfg = calloc(1, sizeof(*cfg));
        if (cfg) {
            bt_state_get_settings(cfg);
            size_t n = bt_world_cities_count();
            for (size_t i = 0; i < n; i++) {
                const bt_city_cfg_t *c = bt_world_city_get(i);
                if (c && strcmp(c->name, cfg->cities[s_edit_slot].name) == 0) {
                    s_sel_city_idx = (int)i;
                    break;
                }
            }
            free(cfg);
        }
        s_map_zoom = 1.0f;
        s_map_pan_x = 0.0f;
        s_map_pan_y = 0.0f;
        update_map_sel_label();
        lv_obj_clear_flag(s_map_ov, LV_OBJ_FLAG_HIDDEN);
        if (s_map_canvas) lv_obj_invalidate(s_map_canvas);
    } else {
        lv_obj_add_flag(s_map_ov, LV_OBJ_FLAG_HIDDEN);
    }
}

void bt_scr_clock_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg) return;
    bt_scr_clock_set_world(cfg->clock_world_mode);

    char hhmm[12], ds[32], buf[80];
    int hh, mm, mo, da, yr;
    bt_ui_format_clock_now(st->sys.now_epoch, cfg->cities[0].utc_offset_min,
                           (cfg->language[0] == 'e'), hhmm, sizeof(hhmm), ds, sizeof(ds),
                           &hh, &mm, &mo, &da, &yr);
    lv_label_set_text(s_big_time, hhmm);
    lv_label_set_text(s_big_date, ds);

    int days_until = 0;
    const bt_calendar_event_t *ev = bt_calendar_find_date(mo, da);
    if (!ev) ev = bt_calendar_next_event(mo, da, &days_until);
    bt_calendar_format(ev, yr, (cfg->language[0] == 'e'), buf, sizeof(buf));
    if (days_until > 0) {
        char nb[140];
        snprintf(nb, sizeof(nb), "Next event in %d days  |  %s", days_until, buf);
        lv_label_set_text(s_big_cal, nb);
    } else {
        lv_label_set_text(s_big_cal, buf);
    }

    int local_off = cfg->cities[0].utc_offset_min;
    for (int i = 0; i < 4; i++) {
        const bt_city_cfg_t *c = &cfg->cities[i];
        bt_ui_format_clock_now(st->sys.now_epoch, c->utc_offset_min,
                               (cfg->language[0] == 'e'), hhmm, sizeof(hhmm), ds, sizeof(ds),
                               &hh, &mm, &mo, &da, &yr);
        lv_label_set_text(s_city_name[i], c->name);
        lv_label_set_text(s_city_time[i], hhmm);
        bool day = bt_tz_is_daytime(hh);
        lv_label_set_text(s_city_ico[i], day ? "SONNE" : "MOND");
        lv_obj_set_style_text_color(s_city_ico[i], bt_col(day ? BT_COL_YELLOW : BT_COL_BLUE), 0);
        char dl[16];
        bt_fmt_tz_delta(local_off, c->utc_offset_min, dl, sizeof(dl));
        snprintf(buf, sizeof(buf), "%s  |  %s", dl, ds);
        lv_label_set_text(s_city_meta[i], buf);
    }
}
