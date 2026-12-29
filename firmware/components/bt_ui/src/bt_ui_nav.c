#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_ui.h"
#include "bt_state.h"
#include "bt_settings.h"
#include "bt_audio.h"
#include <stdio.h>
#include <stdlib.h>

static lv_obj_t *s_status_dot = NULL;
static lv_obj_t *s_status_txt = NULL;
static lv_obj_t *s_status_right = NULL;
static lv_obj_t *s_menu_btn = NULL;
static lv_obj_t *s_menu_ov = NULL;
static lv_obj_t *s_tiles[BT_PAGE_COUNT] = { 0 };
static lv_obj_t *s_tile_badges[BT_PAGE_COUNT] = { 0 };
static lv_obj_t *s_bright_slider = NULL;
static lv_obj_t *s_bright_lbl = NULL;
static bt_ui_brightness_cb_t s_bright_cb = NULL;

/* Whole-screen swipe/tap tracker */
static lv_point_t s_press_pt = { 0, 0 };
static bool s_press_valid = false;

static const char *s_tile_names[BT_PAGE_COUNT] = {
    "PREIS", "CHART", "MEMPOOL", "MINING", "MARKET",
    "BITAXE", "RECHNER", "UHR", "KONFIG", "DIASHOW"
};

static const char *s_tile_icons[BT_PAGE_COUNT] = {
    LV_SYMBOL_CHARGE, LV_SYMBOL_IMAGE, LV_SYMBOL_LIST, LV_SYMBOL_SHUFFLE, LV_SYMBOL_EYE_OPEN,
    LV_SYMBOL_SETTINGS, LV_SYMBOL_EDIT, LV_SYMBOL_REFRESH, LV_SYMBOL_WIFI, LV_SYMBOL_SD_CARD
};

static const bt_page_id_t s_grid_order[BT_PAGE_COUNT] = {
    BT_PAGE_PRICE, BT_PAGE_CHART, BT_PAGE_MEMPOOL, BT_PAGE_MINING, BT_PAGE_MARKET,
    BT_PAGE_BITAXE, BT_PAGE_CALC, BT_PAGE_CLOCK, BT_PAGE_SLIDESHOW, BT_PAGE_CONFIG
};

void bt_ui_set_brightness_cb(bt_ui_brightness_cb_t cb) { s_bright_cb = cb; }

static void step_page(int dir)
{
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (!cfg) return;
    bt_state_get_settings(cfg);
    bt_page_id_t next = bt_settings_next_page(cfg, bt_ui_current_page(), dir);
    free(cfg);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_ui_show_page(next);
}

static void on_menu_pill_click(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_ui_nav_show_menu(true);
}

static void on_scr_pressed(lv_event_t *e)
{
    if (lv_event_get_target(e) != lv_event_get_current_target(e)) {
        s_press_valid = false;
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_indev_get_point(indev, &s_press_pt);
    s_press_valid = true;
}

static void on_scr_released(lv_event_t *e)
{
    if (!s_press_valid || lv_event_get_target(e) != lv_event_get_current_target(e)) {
        s_press_valid = false;
        return;
    }
    s_press_valid = false;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t rel = { 0, 0 };
    lv_indev_get_point(indev, &rel);

    int dx = (int)rel.x - (int)s_press_pt.x;
    int dy = (int)rel.y - (int)s_press_pt.y;
    int adx = (dx < 0) ? -dx : dx;
    int ady = (dy < 0) ? -dy : dy;

    /* Swipe left/right anywhere on screen background */
    if (adx > 55 && adx > (ady * 13) / 10) {
        step_page(dx < 0 ? 1 : -1);
        return;
    }

    /* Clean short tap on non-interactive background */
    if (adx < 28 && ady < 28) {
        if (rel.x < 180) {
            step_page(-1);
        } else if (rel.x > 620) {
            step_page(1);
        } else {
            bt_audio_play(BT_SOUND_TOUCH_CLICK);
            bt_ui_nav_show_menu(true);
        }
    }
}

static void on_tile_click(lv_event_t *e)
{
    bt_page_id_t p = (bt_page_id_t)(intptr_t)lv_event_get_user_data(e);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_ui_nav_show_menu(false);
    bt_ui_show_page(p);
}

static void on_tile_long(lv_event_t *e)
{
    bt_page_id_t p = (bt_page_id_t)(intptr_t)lv_event_get_user_data(e);
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    bt_state_t *st = calloc(1, sizeof(*st));
    if (!cfg || !st) { free(cfg); free(st); return; }
    bt_state_get_settings(cfg);
    if (bt_settings_toggle_page_visible(cfg, p)) {
        bt_state_set_settings(cfg, true);
        bt_state_get(st);
        bt_ui_nav_refresh(st, cfg);
    }
    free(cfg);
    free(st);
}

static void on_menu_close(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_ui_nav_show_menu(false);
}

static void on_menu_gear(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_ui_nav_show_menu(false);
    bt_ui_show_page(BT_PAGE_CONFIG);
}

static void on_bright_changed(lv_event_t *e)
{
    int v = lv_slider_get_value(lv_event_get_target(e));
    if (v < 5) v = 5;
    if (v > 100) v = 100;
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) {
        bt_state_get_settings(cfg);
        cfg->brightness = (uint8_t)v;
        bt_state_set_settings(cfg, true);
        free(cfg);
    }
    if (s_bright_cb) s_bright_cb((uint8_t)v);
    if (s_bright_lbl) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", v);
        lv_label_set_text(s_bright_lbl, buf);
    }
}

void bt_ui_nav_attach_zones(lv_obj_t *scr)
{
    /* Whole-screen background tap & swipe navigation (replaces tiny overlapping slivers) */
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, on_scr_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, on_scr_released, LV_EVENT_RELEASED, NULL);
}

void bt_ui_nav_init(lv_obj_t *top_layer)
{
    /* Persistent top status bar (28px tall) */
    lv_obj_t *bar = lv_obj_create(top_layer);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_size(bar, BT_SCR_W, 28);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_status_dot = lv_obj_create(bar);
    lv_obj_set_pos(s_status_dot, 16, 10);
    lv_obj_set_size(s_status_dot, 8, 8);
    lv_obj_set_style_radius(s_status_dot, 4, 0);
    lv_obj_set_style_bg_color(s_status_dot, bt_col(BT_COL_GREEN), 0);
    lv_obj_set_style_border_width(s_status_dot, 0, 0);
    lv_obj_clear_flag(s_status_dot, LV_OBJ_FLAG_CLICKABLE);

    s_status_txt = bt_ui_make_label(bar, "ONLINE | BITCOIN TERMINAL", BT_FONT_XS, BT_COL_TEXT_MUT, 30, 7);

    /* Always-accessible crisp MENU pill centered in top bar */
    s_menu_btn = lv_button_create(bar);
    lv_obj_set_pos(s_menu_btn, 356, 3);
    lv_obj_set_size(s_menu_btn, 88, 22);
    lv_obj_set_style_bg_color(s_menu_btn, bt_col(BT_COL_CARD), 0);
    lv_obj_set_style_border_color(s_menu_btn, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_width(s_menu_btn, 1, 0);
    lv_obj_set_style_radius(s_menu_btn, 11, 0);
    lv_obj_set_style_shadow_width(s_menu_btn, 0, 0);
    lv_obj_set_style_pad_all(s_menu_btn, 0, 0);
    lv_obj_set_style_bg_color(s_menu_btn, bt_col(BT_COL_AMBER), LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(s_menu_btn, 12);
    lv_obj_t *ml = lv_label_create(s_menu_btn);
    lv_label_set_text(ml, LV_SYMBOL_LIST " MENU");
    lv_obj_set_style_text_font(ml, BT_FONT_XS, 0);
    lv_obj_set_style_text_color(ml, bt_col(BT_COL_AMBER), 0);
    lv_obj_center(ml);
    lv_obj_add_event_cb(s_menu_btn, on_menu_pill_click, LV_EVENT_CLICKED, NULL);

    s_status_right = bt_ui_make_label(bar, "USB | AUDIO", BT_FONT_XS, BT_COL_TEXT_MUT, BT_SCR_W - 190, 7);
    lv_obj_set_width(s_status_right, 174);
    lv_obj_set_style_text_align(s_status_right, LV_TEXT_ALIGN_RIGHT, 0);

    /* 3x3 Tile Menu Overlay */
    s_menu_ov = lv_obj_create(top_layer);
    lv_obj_set_pos(s_menu_ov, 0, 0);
    lv_obj_set_size(s_menu_ov, BT_SCR_W, BT_SCR_H);
    lv_obj_set_style_bg_color(s_menu_ov, bt_col(0x050608), 0);
    lv_obj_set_style_bg_opa(s_menu_ov, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_menu_ov, 0, 0);
    lv_obj_set_style_pad_all(s_menu_ov, 0, 0);
    lv_obj_clear_flag(s_menu_ov, LV_OBJ_FLAG_SCROLLABLE);

    bt_ui_make_label(s_menu_ov, "BITCOIN TERMINAL", BT_FONT_LG, BT_COL_AMBER, 28, 16);
    bt_ui_make_label(s_menu_ov, "Tap: Open  |  Hold: Toggle in Auto-Rotation",
                     BT_FONT_XS, BT_COL_TEXT_MUT, 28, 42);

    /* Symmetric 5x2 Tile Menu (10 tiles: 142x146 px each) */
    const int gap = 12;
    const int tw = 142, th = 146;
    const int sx = 21, sy = 76;
    for (int slot = 0; slot < BT_PAGE_COUNT; slot++) {
        bt_page_id_t pid = s_grid_order[slot];
        int col = slot % 5;
        int row = slot / 5;
        int tx = sx + col * (tw + gap);
        int ty = sy + row * (th + gap);

        lv_obj_t *t = lv_obj_create(s_menu_ov);
        lv_obj_set_pos(t, tx, ty);
        lv_obj_set_size(t, tw, th);
        lv_obj_set_style_bg_color(t, bt_col(BT_COL_CARD), 0);
        lv_obj_set_style_bg_color(t, bt_col(BT_COL_AMBER_DIM), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(t, bt_col(BT_COL_BORDER), 0);
        lv_obj_set_style_border_width(t, 1, 0);
        lv_obj_set_style_radius(t, 10, 0);
        lv_obj_set_style_pad_all(t, 0, 0);
        lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        bt_ui_add_brackets(t, BT_COL_BRACKET, 10, 2);

        lv_obj_t *ico = bt_ui_make_label(t, s_tile_icons[pid], BT_FONT_XXL, BT_COL_AMBER, 0, 32);
        lv_obj_set_width(ico, tw - 2);
        lv_obj_set_style_text_align(ico, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_t *nm = bt_ui_make_label(t, s_tile_names[pid], BT_FONT_MD, BT_COL_TEXT, 0, 82);
        lv_obj_set_width(nm, tw - 2);
        lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);

        /* Slideshow / Auto-Rotation status badge (Hold tile to toggle) */
        lv_obj_t *bd = bt_ui_make_label(t, "AN", BT_FONT_XS, BT_COL_GREEN, 0, 114);
        lv_obj_set_width(bd, tw - 2);
        lv_obj_set_style_text_align(bd, LV_TEXT_ALIGN_CENTER, 0);
        s_tile_badges[pid] = bd;

        lv_obj_add_event_cb(t, on_tile_click, LV_EVENT_CLICKED, (void *)(intptr_t)pid);
        lv_obj_add_event_cb(t, on_tile_long, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)pid);
        s_tiles[pid] = t;
    }

    /* Bottom bar: Gear + full-width amber brightness slider + Close X */
    bt_ui_make_pill_btn(s_menu_ov, LV_SYMBOL_SETTINGS, 28, 422, 52, 42, false, on_menu_gear, NULL);

    s_bright_slider = lv_slider_create(s_menu_ov);
    lv_obj_set_pos(s_bright_slider, 98, 434);
    lv_obj_set_size(s_bright_slider, 558, 18);
    lv_slider_set_range(s_bright_slider, 5, 100);
    lv_slider_set_value(s_bright_slider, 85, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_bright_slider, bt_col(0x1E242D), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_bright_slider, bt_col(BT_COL_AMBER), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_bright_slider, bt_col(BT_COL_TEXT), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_bright_slider, 6, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s_bright_slider, 14);
    lv_obj_add_event_cb(s_bright_slider, on_bright_changed, LV_EVENT_VALUE_CHANGED, NULL);

    s_bright_lbl = bt_ui_make_label(s_menu_ov, "85%", BT_FONT_MD, BT_COL_TEXT_DIM, 668, 433);
    bt_ui_make_pill_btn(s_menu_ov, LV_SYMBOL_CLOSE, 720, 422, 52, 42, false, on_menu_close, NULL);

    lv_obj_add_flag(s_menu_ov, LV_OBJ_FLAG_HIDDEN);
}

void bt_ui_nav_show_menu(bool show)
{
    if (!s_menu_ov) return;
    if (show) lv_obj_clear_flag(s_menu_ov, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_menu_ov, LV_OBJ_FLAG_HIDDEN);
}

void bt_ui_nav_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!st || !cfg) return;
    if (s_status_dot && s_status_txt) {
        if (st->sys.wifi_connected && st->node.active && st->node.reachable) {
            lv_obj_set_style_bg_color(s_status_dot, bt_col(BT_COL_GREEN), 0);
            char nb[56];
            snprintf(nb, sizeof(nb), "OWN NODE | %s",
                     st->node.source_label[0] ? st->node.source_label : "BITCOIN TERMINAL");
            lv_label_set_text(s_status_txt, nb);
            lv_obj_set_style_text_color(s_status_txt, bt_col(BT_COL_GREEN), 0);
        } else if (st->sys.wifi_connected) {
            lv_obj_set_style_bg_color(s_status_dot, bt_col(BT_COL_GREEN), 0);
            lv_label_set_text(s_status_txt, "ONLINE | BITCOIN TERMINAL");
            lv_obj_set_style_text_color(s_status_txt, bt_col(BT_COL_TEXT_MUT), 0);
        } else if (st->sys.ap_mode) {
            lv_obj_set_style_bg_color(s_status_dot, bt_col(BT_COL_AMBER), 0);
            lv_label_set_text(s_status_txt, "HOTSPOT | 192.168.4.1");
            lv_obj_set_style_text_color(s_status_txt, bt_col(BT_COL_AMBER), 0);
        } else if (st->sys.wifi_connecting) {
            lv_obj_set_style_bg_color(s_status_dot, bt_col(BT_COL_AMBER), 0);
            lv_label_set_text(s_status_txt, "CONNECTING WI-FI...");
            lv_obj_set_style_text_color(s_status_txt, bt_col(BT_COL_AMBER), 0);
        } else {
            lv_obj_set_style_bg_color(s_status_dot, bt_col(BT_COL_RED), 0);
            lv_label_set_text(s_status_txt, "OFFLINE | WI-FI SETUP");
            lv_obj_set_style_text_color(s_status_txt, bt_col(BT_COL_TEXT_MUT), 0);
        }
    }
    if (s_status_right) {
        char buf[48];
        const char *pwr = st->sys.on_battery ? "BAT" : "USB";
        const char *snd = (cfg->sound_master && !(st->sys.nightmode_active && cfg->sound_mute_night))
                          ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE;
        const char *nm = st->sys.nightmode_active ? " | NIGHT" : "";
        snprintf(buf, sizeof(buf), "%s  %s%s", pwr, snd, nm);
        lv_label_set_text(s_status_right, buf);
    }
    if (s_bright_slider && !lv_obj_has_state(s_bright_slider, LV_STATE_PRESSED)) {
        lv_slider_set_value(s_bright_slider, cfg->brightness, LV_ANIM_OFF);
        if (s_bright_lbl) {
            char bb[12];
            snprintf(bb, sizeof(bb), "%u%%", cfg->brightness);
            lv_label_set_text(s_bright_lbl, bb);
        }
    }
    bt_page_id_t cur = bt_ui_current_page();
    for (int i = 0; i < BT_PAGE_COUNT; i++) {
        if (!s_tiles[i]) continue;
        bool vis = bt_settings_is_page_visible(cfg, (bt_page_id_t)i);
        bool active = ((bt_page_id_t)i == cur);
        lv_obj_set_style_border_color(s_tiles[i],
            bt_col(active ? BT_COL_AMBER : (vis ? BT_COL_BORDER : 0x1A1D24)), 0);
        lv_obj_set_style_border_width(s_tiles[i], active ? 2 : 1, 0);
        lv_obj_set_style_bg_opa(s_tiles[i], vis ? LV_OPA_COVER : LV_OPA_50, 0);
        if (s_tile_badges[i]) {
            if (i == BT_PAGE_CONFIG) {
                lv_label_set_text(s_tile_badges[i], "");
            } else if (vis) {
                lv_label_set_text(s_tile_badges[i], "AN");
                lv_obj_set_style_text_color(s_tile_badges[i], bt_col(BT_COL_GREEN), 0);
            } else {
                lv_label_set_text(s_tile_badges[i], "AUS");
                lv_obj_set_style_text_color(s_tile_badges[i], bt_col(BT_COL_TEXT_MUT), 0);
            }
        }
    }
}
