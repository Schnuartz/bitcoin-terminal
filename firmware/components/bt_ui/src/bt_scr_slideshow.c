#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_ui.h"
#include "bt_media.h"
#include "bt_state.h"
#include "bt_settings.h"
#include "bt_audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static uint16_t *alloc_fb_psram(size_t pixels)
{
    uint16_t *p = heap_caps_calloc(pixels, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : calloc(pixels, sizeof(uint16_t));
}
#else
static uint16_t *alloc_fb_psram(size_t pixels) { return calloc(pixels, sizeof(uint16_t)); }
#endif

#ifndef LV_SYMBOL_SD_CARD
#define LV_SYMBOL_SD_CARD LV_SYMBOL_IMAGE
#endif

static const uint16_t k_intervals[5] = { 3, 5, 10, 30, 60 };
static const char *k_interval_lbls[5] = { "3s", "5s", "10s", "30s", "60s" };

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_img = NULL;
static lv_obj_t *s_empty_card = NULL;
static lv_obj_t *s_empty_title = NULL;
static lv_obj_t *s_empty_sub = NULL;
static lv_obj_t *s_empty_iv_btn[5] = { 0 };

/* Translucent active HUD overlays */
static lv_obj_t *s_hud_top = NULL;
static lv_obj_t *s_hud_bot = NULL;
static lv_obj_t *s_hud_info = NULL;
static lv_obj_t *s_btn_play = NULL;
static lv_obj_t *s_btn_play_lbl = NULL;
static lv_obj_t *s_btn_mix = NULL;
static lv_obj_t *s_iv_btn[5] = { 0 };

/* On-demand PSRAM 800x480 RGB565 frame buffer (0 B when not on this screen!) */
static uint16_t *s_fb = NULL;
static lv_image_dsc_t s_img_dsc;
static lv_timer_t *s_adv_timer = NULL;
static lv_timer_t *s_vid_timer = NULL;
static lv_timer_t *s_hud_timer = NULL;

static int s_cur_idx = 0;
static bool s_playing = true;
static bool s_active_video = false;
static bool s_hud_visible = false;
static bool s_in_screen = false;
static uint32_t s_rng = 0xB7C21000u;

/* Swipe/tap tracker */
static lv_point_t s_press_pt = { 0, 0 };
static bool s_press_valid = false;

static void fade_opa_cb(void *var, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void trigger_fade_in(void)
{
    if (!s_img) return;
    lv_anim_delete(s_img, fade_opa_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_img);
    lv_anim_set_exec_cb(&a, fade_opa_cb);
    lv_anim_set_values(&a, LV_OPA_20, LV_OPA_COVER);
    lv_anim_set_duration(&a, 220);
    lv_anim_start(&a);
}

static void stop_timers(void)
{
    if (s_adv_timer) { lv_timer_delete(s_adv_timer); s_adv_timer = NULL; }
    if (s_vid_timer) { lv_timer_delete(s_vid_timer); s_vid_timer = NULL; }
    if (s_hud_timer) { lv_timer_delete(s_hud_timer); s_hud_timer = NULL; }
}

static void sync_interval_pills(uint16_t sec)
{
    for (int i = 0; i < 5; i++) {
        bool act = (k_intervals[i] == sec);
        if (s_iv_btn[i]) bt_ui_set_pill_active(s_iv_btn[i], act);
        if (s_empty_iv_btn[i]) bt_ui_set_pill_active(s_empty_iv_btn[i], act);
    }
}

static void sync_play_and_mix(const bt_settings_t *cfg)
{
    if (s_btn_play_lbl) lv_label_set_text(s_btn_play_lbl, s_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    if (s_btn_mix && cfg) bt_ui_set_pill_active(s_btn_mix, cfg->slideshow_shuffle);
}

static void hud_auto_hide_cb(lv_timer_t *t)
{
    (void)t;
    s_hud_timer = NULL;
    bt_scr_slideshow_set_hud_visible(false);
}

static void arm_hud_auto_hide(void)
{
    if (s_hud_timer) {
        lv_timer_reset(s_hud_timer);
        return;
    }
    s_hud_timer = lv_timer_create(hud_auto_hide_cb, 5000, NULL);
    if (s_hud_timer) lv_timer_set_repeat_count(s_hud_timer, 1);
}

static void update_hud_info(int idx, int total, const bt_media_entry_t *ent)
{
    if (!s_hud_info) return;
    char buf[120];
    if (!ent || total <= 0) {
        snprintf(buf, sizeof(buf), "SD DIASHOW");
    } else if (bt_media_is_video(ent->type)) {
        snprintf(buf, sizeof(buf), "VIDEO  %d / %d  |  %s", idx + 1, total, ent->name);
    } else {
        snprintf(buf, sizeof(buf), "%d / %d  |  %s", idx + 1, total, ent->name);
    }
    lv_label_set_text(s_hud_info, buf);
}

static int pick_next_index(int cur, int total, int dir, bool shuffle)
{
    if (total <= 1) return 0;
    if (shuffle && dir > 0) {
        s_rng = s_rng * 1664525u + 1013904223u;
        int next = (int)((s_rng >> 16) % (uint32_t)total);
        if (next == cur) next = (cur + 1) % total;
        return next;
    }
    int n = (cur + dir) % total;
    if (n < 0) n += total;
    return n;
}

static void show_media_item(int idx);

static void on_adv_timer(lv_timer_t *t)
{
    (void)t;
    if (!s_in_screen || !s_playing || s_active_video) return;
    int total = bt_media_count();
    if (total <= 0) return;
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    bool shuf = false;
    if (cfg) { bt_state_get_settings(cfg); shuf = cfg->slideshow_shuffle; free(cfg); }
    show_media_item(pick_next_index(s_cur_idx, total, 1, shuf));
}

static void on_vid_timer(lv_timer_t *t)
{
    (void)t;
    if (!s_in_screen || !s_playing || !s_active_video || !s_fb) return;
    bool eof = false;
    uint32_t delay_ms = bt_media_video_next_frame(s_fb, BT_SCR_W, BT_SCR_H, &eof);
    if (eof) {
        bt_media_video_close();
        s_active_video = false;
        if (s_vid_timer) { lv_timer_delete(s_vid_timer); s_vid_timer = NULL; }
        int total = bt_media_count();
        if (total == 1) {
            show_media_item(0);
        } else if (total > 1) {
            bt_settings_t *cfg = calloc(1, sizeof(*cfg));
            bool shuf = false;
            if (cfg) { bt_state_get_settings(cfg); shuf = cfg->slideshow_shuffle; free(cfg); }
            show_media_item(pick_next_index(s_cur_idx, total, 1, shuf));
        }
        return;
    }
    if (delay_ms >= 40 && s_vid_timer) lv_timer_set_period(s_vid_timer, delay_ms);
    if (s_img) lv_obj_invalidate(s_img);
}

static void show_empty_state(bool mounted)
{
    if (s_img) lv_obj_add_flag(s_img, LV_OBJ_FLAG_HIDDEN);
    if (s_hud_top) lv_obj_add_flag(s_hud_top, LV_OBJ_FLAG_HIDDEN);
    if (s_hud_bot) lv_obj_add_flag(s_hud_bot, LV_OBJ_FLAG_HIDDEN);
    if (s_empty_card) lv_obj_clear_flag(s_empty_card, LV_OBJ_FLAG_HIDDEN);

    if (s_empty_title) {
        lv_label_set_text(s_empty_title,
                          mounted ? "SD-Karte leer - keine Bilder/Videos"
                                  : "Keine microSD-Karte erkannt");
    }
    if (s_empty_sub) {
        lv_label_set_text(s_empty_sub,
                          "Kopiere JPG, PNG, BMP oder MJPEG/AVI Videos\n"
                          "auf eine FAT32 microSD-Karte (oben einstecken).");
    }
}

static void show_media_item(int idx)
{
    bt_media_video_close();
    s_active_video = false;
    if (s_vid_timer) { lv_timer_delete(s_vid_timer); s_vid_timer = NULL; }
    if (s_adv_timer) { lv_timer_delete(s_adv_timer); s_adv_timer = NULL; }

    int total = bt_media_count();
    if (total <= 0 || !s_fb) {
        show_empty_state(bt_media_is_mounted());
        return;
    }
    if (idx < 0 || idx >= total) idx = 0;
    s_cur_idx = idx;

    const bt_media_entry_t *ent = bt_media_get(idx);
    if (!ent) { show_empty_state(bt_media_is_mounted()); return; }

    lv_obj_add_flag(s_empty_card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_img, LV_OBJ_FLAG_HIDDEN);

    memset(&s_img_dsc, 0, sizeof(s_img_dsc));
    s_img_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_img_dsc.header.w = BT_SCR_W;
    s_img_dsc.header.h = BT_SCR_H;
    s_img_dsc.data_size = (uint32_t)(BT_SCR_W * BT_SCR_H * 2);
    s_img_dsc.data = (const uint8_t *)s_fb;

    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    uint16_t iv_sec = 10;
    if (cfg) {
        bt_state_get_settings(cfg);
        iv_sec = cfg->slideshow_interval_sec;
        sync_interval_pills(iv_sec);
        sync_play_and_mix(cfg);
        free(cfg);
    }

    if (bt_media_is_video(ent->type)) {
        if (bt_media_video_open(ent->path)) {
            s_active_video = true;
            bool eof = false;
            uint32_t delay = bt_media_video_next_frame(s_fb, BT_SCR_W, BT_SCR_H, &eof);
            lv_image_set_src(s_img, &s_img_dsc);
            lv_obj_invalidate(s_img);
            update_hud_info(idx, total, ent);
            s_vid_timer = lv_timer_create(on_vid_timer, delay >= 40 ? delay : 66, NULL);
            return;
        }
    } else {
        bt_media_decode_photo(ent->path, s_fb, BT_SCR_W, BT_SCR_H);
        lv_image_set_src(s_img, &s_img_dsc);
        lv_obj_invalidate(s_img);
        trigger_fade_in();
        update_hud_info(idx, total, ent);
    }

    if (s_playing && total > 1) {
        s_adv_timer = lv_timer_create(on_adv_timer, (uint32_t)iv_sec * 1000u, NULL);
    }
}

static void on_set_interval(lv_event_t *e)
{
    uint16_t sec = (uint16_t)(intptr_t)lv_event_get_user_data(e);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) {
        bt_state_get_settings(cfg);
        cfg->slideshow_interval_sec = sec;
        bt_state_set_settings(cfg, true);
        free(cfg);
    }
    sync_interval_pills(sec);
    if (s_adv_timer) {
        lv_timer_set_period(s_adv_timer, (uint32_t)sec * 1000u);
        lv_timer_reset(s_adv_timer);
    }
    if (s_hud_visible) arm_hud_auto_hide();
}

static void on_scan_sd(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_media_mount();
    if (bt_media_count() > 0 && s_fb) {
        show_media_item(0);
        bt_scr_slideshow_set_hud_visible(true);
    } else {
        show_empty_state(bt_media_is_mounted());
    }
}

static void on_prev_next(lv_event_t *e)
{
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    int total = bt_media_count();
    if (total <= 0) return;
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    bool shuf = false;
    if (cfg) { bt_state_get_settings(cfg); shuf = cfg->slideshow_shuffle; free(cfg); }
    show_media_item(pick_next_index(s_cur_idx, total, dir, shuf));
    arm_hud_auto_hide();
}

static void on_play_pause(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    s_playing = !s_playing;
    if (s_btn_play_lbl) lv_label_set_text(s_btn_play_lbl, s_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    if (s_playing && !s_active_video && bt_media_count() > 1 && !s_adv_timer) {
        bt_settings_t *cfg = calloc(1, sizeof(*cfg));
        uint16_t iv = 10;
        if (cfg) { bt_state_get_settings(cfg); iv = cfg->slideshow_interval_sec; free(cfg); }
        s_adv_timer = lv_timer_create(on_adv_timer, (uint32_t)iv * 1000u, NULL);
    }
    arm_hud_auto_hide();
}

static void on_mix_toggle(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) {
        bt_state_get_settings(cfg);
        cfg->slideshow_shuffle = !cfg->slideshow_shuffle;
        bt_state_set_settings(cfg, true);
        sync_play_and_mix(cfg);
        free(cfg);
    }
    arm_hud_auto_hide();
}

static void on_hud_menu_btn(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_ui_nav_show_menu(true);
}

static void on_scr_pressed_ss(lv_event_t *e)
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

static void on_scr_released_ss(lv_event_t *e)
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

    /* Swipe left/right always switches terminal pages smoothly */
    if (adx > 55 && adx > (ady * 13) / 10) {
        bt_settings_t *cfg = calloc(1, sizeof(*cfg));
        if (cfg) {
            bt_state_get_settings(cfg);
            bt_page_id_t next = bt_settings_next_page(cfg, bt_ui_current_page(), dx < 0 ? 1 : -1);
            free(cfg);
            bt_audio_play(BT_SOUND_TOUCH_CLICK);
            bt_ui_show_page(next);
        }
        return;
    }

    if (adx < 28 && ady < 28) {
        if (bt_media_count() > 0) {
            bt_audio_play(BT_SOUND_TOUCH_CLICK);
            bt_scr_slideshow_set_hud_visible(!s_hud_visible);
        } else if (rel.x < 160 || rel.x > 640) {
            bt_settings_t *cfg = calloc(1, sizeof(*cfg));
            if (cfg) {
                bt_state_get_settings(cfg);
                bt_page_id_t next = bt_settings_next_page(cfg, bt_ui_current_page(), rel.x < 160 ? -1 : 1);
                free(cfg);
                bt_audio_play(BT_SOUND_TOUCH_CLICK);
                bt_ui_show_page(next);
            }
        } else {
            bt_audio_play(BT_SOUND_TOUCH_CLICK);
            bt_ui_nav_show_menu(true);
        }
    }
}

lv_obj_t *bt_scr_slideshow_create(void)
{
    s_scr = bt_ui_make_screen();
    lv_obj_set_style_bg_color(s_scr, bt_col(0x000000), 0);

    /* Fullscreen photo/video canvas */
    s_img = lv_image_create(s_scr);
    lv_obj_set_pos(s_img, 0, 0);
    lv_obj_set_size(s_img, BT_SCR_W, BT_SCR_H);
    lv_obj_clear_flag(s_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_img, LV_OBJ_FLAG_HIDDEN);

    /* Empty / No-SD State Card */
    s_empty_card = bt_ui_make_card(s_scr, 90, 74, 620, 344);
    lv_obj_add_flag(s_empty_card, LV_OBJ_FLAG_CLICKABLE);
    bt_ui_add_brackets(s_empty_card, BT_COL_AMBER, 20, 3);

    lv_obj_t *ico = bt_ui_make_label(s_empty_card, LV_SYMBOL_SD_CARD, BT_FONT_HERO, BT_COL_AMBER, 0, 28);
    lv_obj_set_width(ico, 618);
    lv_obj_set_style_text_align(ico, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *hdr = bt_ui_make_label(s_empty_card, "SD-KARTEN DIASHOW", BT_FONT_XXL, BT_COL_AMBER, 0, 78);
    lv_obj_set_width(hdr, 618);
    lv_obj_set_style_text_align(hdr, LV_TEXT_ALIGN_CENTER, 0);

    s_empty_title = bt_ui_make_label(s_empty_card, "Keine microSD-Karte erkannt",
                                     BT_FONT_LG, BT_COL_TEXT, 20, 122);
    lv_obj_set_width(s_empty_title, 580);
    lv_obj_set_style_text_align(s_empty_title, LV_TEXT_ALIGN_CENTER, 0);

    s_empty_sub = bt_ui_make_label(s_empty_card,
                                   "Kopiere JPG, PNG, BMP oder MJPEG/AVI Videos\n"
                                   "auf eine FAT32 microSD-Karte (oben einstecken).",
                                   BT_FONT_SM, BT_COL_TEXT_DIM, 20, 156);
    lv_obj_set_width(s_empty_sub, 580);
    lv_obj_set_style_text_align(s_empty_sub, LV_TEXT_ALIGN_CENTER, 0);

    bt_ui_make_pill_btn(s_empty_card, LV_SYMBOL_REFRESH "  SD scannen", 205, 212, 210, 44,
                        true, on_scan_sd, NULL);

    bt_ui_make_label(s_empty_card, "Foto-Dauer:", BT_FONT_SM, BT_COL_TEXT_MUT, 52, 286);
    for (int i = 0; i < 5; i++) {
        s_empty_iv_btn[i] = bt_ui_make_pill_btn(s_empty_card, k_interval_lbls[i],
                                                164 + i * 82, 278, 72, 34,
                                                k_intervals[i] == 10, on_set_interval,
                                                (void *)(intptr_t)k_intervals[i]);
    }

    /* Translucent Top HUD Strip (hidden during unobstructed viewing) */
    s_hud_top = lv_obj_create(s_scr);
    lv_obj_set_pos(s_hud_top, 0, 28);
    lv_obj_set_size(s_hud_top, BT_SCR_W, 46);
    lv_obj_set_style_bg_color(s_hud_top, bt_col(0x0A0C10), 0);
    lv_obj_set_style_bg_opa(s_hud_top, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_hud_top, 0, 0);
    lv_obj_set_style_pad_all(s_hud_top, 0, 0);
    lv_obj_clear_flag(s_hud_top, LV_OBJ_FLAG_SCROLLABLE);

    s_hud_info = bt_ui_make_label(s_hud_top, "1 / 1  |  photo.png", BT_FONT_MD, BT_COL_TEXT, 20, 13);
    lv_obj_set_width(s_hud_info, 560);
    lv_label_set_long_mode(s_hud_info, LV_LABEL_LONG_DOT);
    bt_ui_make_pill_btn(s_hud_top, "Reload", 600, 7, 84, 32, false, on_scan_sd, NULL);
    bt_ui_make_pill_btn(s_hud_top, "MENU", 694, 7, 86, 32, true, on_hud_menu_btn, NULL);
    lv_obj_add_flag(s_hud_top, LV_OBJ_FLAG_HIDDEN);

    /* Translucent Bottom HUD Dock */
    s_hud_bot = lv_obj_create(s_scr);
    lv_obj_set_pos(s_hud_bot, 0, 412);
    lv_obj_set_size(s_hud_bot, BT_SCR_W, 68);
    lv_obj_set_style_bg_color(s_hud_bot, bt_col(0x0A0C10), 0);
    lv_obj_set_style_bg_opa(s_hud_bot, LV_OPA_80, 0);
    lv_obj_set_style_border_color(s_hud_bot, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_side(s_hud_bot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(s_hud_bot, 1, 0);
    lv_obj_set_style_pad_all(s_hud_bot, 0, 0);
    lv_obj_clear_flag(s_hud_bot, LV_OBJ_FLAG_SCROLLABLE);

    bt_ui_make_pill_btn(s_hud_bot, LV_SYMBOL_LEFT, 16, 13, 56, 40, false, on_prev_next, (void *)(intptr_t)-1);
    s_btn_play = bt_ui_make_pill_btn(s_hud_bot, LV_SYMBOL_PAUSE, 80, 13, 62, 40, true, on_play_pause, NULL);
    s_btn_play_lbl = lv_obj_get_child(s_btn_play, 0);
    bt_ui_make_pill_btn(s_hud_bot, LV_SYMBOL_RIGHT, 150, 13, 56, 40, false, on_prev_next, (void *)(intptr_t)1);

    for (int i = 0; i < 5; i++) {
        s_iv_btn[i] = bt_ui_make_pill_btn(s_hud_bot, k_interval_lbls[i],
                                          254 + i * 80, 15, 70, 36,
                                          k_intervals[i] == 10, on_set_interval,
                                          (void *)(intptr_t)k_intervals[i]);
    }
    s_btn_mix = bt_ui_make_pill_btn(s_hud_bot, "Mix", 698, 13, 86, 40, false, on_mix_toggle, NULL);
    lv_obj_add_flag(s_hud_bot, LV_OBJ_FLAG_HIDDEN);

    /* Whole-screen swipe & tap handler */
    lv_obj_add_flag(s_scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_scr, on_scr_pressed_ss, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_scr, on_scr_released_ss, LV_EVENT_RELEASED, NULL);
    return s_scr;
}

void bt_scr_slideshow_set_hud_visible(bool visible)
{
    s_hud_visible = visible;
    if (!s_hud_top || !s_hud_bot) return;
    if (visible && bt_media_count() > 0) {
        lv_obj_clear_flag(s_hud_top, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_hud_bot, LV_OBJ_FLAG_HIDDEN);
        arm_hud_auto_hide();
    } else {
        s_hud_visible = false;
        lv_obj_add_flag(s_hud_top, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_hud_bot, LV_OBJ_FLAG_HIDDEN);
        if (s_hud_timer) { lv_timer_delete(s_hud_timer); s_hud_timer = NULL; }
    }
}

void bt_scr_slideshow_on_enter(void)
{
    s_in_screen = true;
    if (!s_fb) {
        s_fb = alloc_fb_psram((size_t)BT_SCR_W * (size_t)BT_SCR_H);
    }
    s_playing = true;
    if (bt_media_is_mounted() && bt_media_count() > 0) {
        show_media_item(s_cur_idx);
        bt_scr_slideshow_set_hud_visible(false);
    } else {
        show_empty_state(bt_media_is_mounted());
    }
}

void bt_scr_slideshow_on_leave(void)
{
    s_in_screen = false;
    stop_timers();
    bt_media_video_close();
    s_active_video = false;
    if (s_img) lv_image_set_src(s_img, NULL);
    if (s_fb) {
        free(s_fb);
        s_fb = NULL;
    }
}

void bt_scr_slideshow_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg) return;
    sync_interval_pills(cfg->slideshow_interval_sec);
    sync_play_and_mix(cfg);
    if (bt_media_count() <= 0) {
        show_empty_state(bt_media_is_mounted());
    }
}
