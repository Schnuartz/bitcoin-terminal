#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_ui.h"
#include "bt_settings.h"
#include "bt_state.h"
#include "bt_audio.h"
#include "bt_wifi.h"
#include "bt_wifi_qr.h"
#include "bt_camera.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_qr = NULL;
static lv_obj_t *s_offline_box = NULL;
static lv_obj_t *s_ip_lbl = NULL;
static lv_obj_t *s_wifi_setup_btn = NULL;
static lv_obj_t *s_cur_btn[3] = { 0 };
static lv_obj_t *s_sw_split = NULL;
static lv_obj_t *s_sw_alert = NULL;
static lv_obj_t *s_sw_night = NULL;
static lv_obj_t *s_sw_sound = NULL;
static lv_obj_t *s_sw_bat = NULL;
static lv_obj_t *s_sw_rot = NULL;
static lv_obj_t *s_vol_slider = NULL;
static lv_obj_t *s_vol_lbl = NULL;
static lv_obj_t *s_rot_lbl = NULL;
static lv_obj_t *s_ota_lbl = NULL;
static lv_obj_t *s_node_lbl = NULL;
static char s_last_qr_url[96] = { 0 };

/* On-Device Wi-Fi Setup Modal */
static lv_obj_t *s_wifi_ov = NULL;
static lv_obj_t *s_wifi_ap_lbl = NULL;
static lv_obj_t *s_wifi_list = NULL;
static lv_obj_t *s_wifi_ssid_ta = NULL;
static lv_obj_t *s_wifi_pass_ta = NULL;
static lv_obj_t *s_wifi_show_btn = NULL;
static lv_obj_t *s_wifi_show_lbl = NULL;
static lv_obj_t *s_wifi_qr_btn = NULL;
static lv_obj_t *s_wifi_kb = NULL;
static lv_obj_t *s_wifi_status = NULL;

/* On-Demand Camera QR Scanner Modal (only created/shown if camera detected!) */
#define QR_PREV_W 320
#define QR_PREV_H 240
static lv_obj_t *s_qr_ov = NULL;
static lv_obj_t *s_qr_img = NULL;
static lv_obj_t *s_qr_hint = NULL;
static lv_timer_t *s_qr_timer = NULL;
static uint16_t *s_qr_buf = NULL;
static lv_image_dsc_t s_qr_dsc;
static bool s_wifi_pass_visible = false;
static bt_wifi_scan_state_t s_last_scan_state = BT_WIFI_SCAN_IDLE;
static uint8_t s_last_scan_count = 255;
static uint32_t s_last_seq_rendered = 0xFFFFFFFFu;
static char s_wifi_ssids[BT_WIFI_SCAN_MAX][33];

static bt_ui_rotation_cb_t s_rot_cb = NULL;
void bt_ui_set_rotation_cb(bt_ui_rotation_cb_t cb) { s_rot_cb = cb; }

static bt_settings_t *alloc_cfg_copy(void)
{
    bt_settings_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg) bt_state_get_settings(cfg);
    return cfg;
}

static void on_cur_btn(lv_event_t *e)
{
    bt_currency_t c = (bt_currency_t)(intptr_t)lv_event_get_user_data(e);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_settings_t *cfg = alloc_cfg_copy();
    if (!cfg) return;
    cfg->currency = c;
    bt_state_set_settings(cfg, true);
    free(cfg);
    for (int i = 0; i < 3; i++) bt_ui_set_pill_active(s_cur_btn[i], (bt_currency_t)i == c);
}

static void on_switch_toggle(lv_event_t *e)
{
    int which = (int)(intptr_t)lv_event_get_user_data(e);
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    bt_settings_t *cfg = alloc_cfg_copy();
    if (!cfg) return;
    switch (which) {
        case 0: cfg->split_screen = on; break;
        case 1: cfg->alert_enabled = on; break;
        case 2: cfg->nightmode_enabled = on; break;
        case 3: cfg->sound_master = on; break;
        case 4: cfg->battery_mode = on; break;
        case 5: cfg->rotate_180 = on; break;
    }
    bt_state_set_settings(cfg, true);
    free(cfg);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    if (which == 5 && s_rot_cb) {
        s_rot_cb(on);
    }
}

static void on_vol_change(lv_event_t *e)
{
    int v = lv_slider_get_value(lv_event_get_target(e));
    bt_settings_t *cfg = alloc_cfg_copy();
    if (cfg) {
        cfg->sound_volume = (uint8_t)v;
        bt_state_set_settings(cfg, true);
        free(cfg);
    }
    if (s_vol_lbl) {
        char b[16];
        snprintf(b, sizeof(b), "%d%%", v);
        lv_label_set_text(s_vol_lbl, b);
    }
}

static void on_test_sound(lv_event_t *e)
{
    (void)e;
    bt_audio_test(BT_SOUND_NEW_BLOCK);
}

static void on_cycle_autorot(lv_event_t *e)
{
    (void)e;
    static const uint16_t steps[5] = { 0, 15, 30, 60, 300 };
    bt_settings_t *cfg = alloc_cfg_copy();
    if (!cfg) return;
    int idx = 0;
    for (int i = 0; i < 5; i++) if (cfg->auto_rotate_sec == steps[i]) idx = (i + 1) % 5;
    cfg->auto_rotate_sec = steps[idx];
    uint16_t val = cfg->auto_rotate_sec;
    bt_state_set_settings(cfg, true);
    free(cfg);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    if (s_rot_lbl) {
        char b[24];
        if (val == 0) snprintf(b, sizeof(b), "Off");
        else snprintf(b, sizeof(b), "%us", val);
        lv_label_set_text(s_rot_lbl, b);
    }
}

/* ---- On-Device Wi-Fi Setup Modal (bulletproof keyboard placement + touch focus) ---- */
static void style_wifi_ta(lv_obj_t *ta, const char *placeholder)
{
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, placeholder);
    lv_obj_set_style_bg_color(ta, bt_col(0x11161E), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(ta, bt_col(BT_COL_TEXT), 0);
    lv_obj_set_style_text_color(ta, bt_col(BT_COL_TEXT_MUT), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_font(ta, BT_FONT_MD, 0);
    lv_obj_set_style_border_color(ta, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_width(ta, 1, 0);
    lv_obj_set_style_radius(ta, 6, 0);
    lv_obj_set_style_pad_top(ta, 9, 0);
    lv_obj_set_style_pad_bottom(ta, 9, 0);
    lv_obj_set_style_pad_left(ta, 10, 0);
    lv_obj_set_style_pad_right(ta, 10, 0);
    lv_obj_set_style_border_color(ta, bt_col(BT_COL_AMBER), LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_bg_color(ta, bt_col(0x161D28), LV_STATE_FOCUSED);
    lv_obj_set_style_border_color(ta, bt_col(BT_COL_AMBER), LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_opa(ta, LV_OPA_COVER, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_scrollbar_mode(ta, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_ext_click_area(ta, 6);
}

static void wifi_kb_attach(lv_obj_t *ta, bool show_kb)
{
    if (!ta) return;
    lv_obj_t *other = (ta == s_wifi_ssid_ta) ? s_wifi_pass_ta : s_wifi_ssid_ta;
    if (other) lv_obj_remove_state(other, LV_STATE_FOCUSED);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    lv_textarea_set_cursor_pos(ta, LV_TEXTAREA_CURSOR_LAST);
#if LV_USE_KEYBOARD
    if (s_wifi_kb) {
        if (lv_keyboard_get_textarea(s_wifi_kb) != ta) {
            lv_keyboard_set_textarea(s_wifi_kb, ta);
        }
        if (show_kb) {
            lv_obj_clear_flag(s_wifi_kb, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_wifi_kb);
        }
    }
#else
    (void)show_kb;
#endif
#ifdef ESP_PLATFORM
    ESP_LOGI("bt_wifi_ui", "Focus -> %s (kb_visible=%d)",
             (ta == s_wifi_pass_ta) ? "PASSWORD" : "SSID", (int)show_kb);
#endif
}

static void wifi_do_connect(void)
{
    const char *ssid = s_wifi_ssid_ta ? lv_textarea_get_text(s_wifi_ssid_ta) : "";
    const char *pass = s_wifi_pass_ta ? lv_textarea_get_text(s_wifi_pass_ta) : "";
    if (!ssid || ssid[0] == '\0') {
        if (s_wifi_status) lv_label_set_text(s_wifi_status, "Enter SSID");
        return;
    }
    size_t plen = pass ? strlen(pass) : 0;
    if (plen > 0 && (plen < 8 || plen > 63)) {
        if (s_wifi_status) lv_label_set_text(s_wifi_status, "Pass: 8-63 chars");
        return;
    }
    bt_settings_t *cfg = alloc_cfg_copy();
    char eff_pass[65] = { 0 };
    if (cfg) {
        snprintf(cfg->wifi_ssid, sizeof(cfg->wifi_ssid), "%s", ssid);
        if (pass && plen > 0) {
            snprintf(cfg->wifi_pass, sizeof(cfg->wifi_pass), "%s", pass);
        }
        snprintf(eff_pass, sizeof(eff_pass), "%s", cfg->wifi_pass);
        bt_state_set_settings(cfg, true);
        free(cfg);
    }
    bt_wifi_request_connect(ssid, eff_pass, 200);
    if (s_wifi_status) {
        lv_label_set_text(s_wifi_status, "Connecting...");
        lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_AMBER), 0);
    }
}

static void on_ssid_pick(lv_event_t *e)
{
    const char *ssid = (const char *)lv_event_get_user_data(e);
    if (ssid && s_wifi_ssid_ta) {
        lv_textarea_set_text(s_wifi_ssid_ta, ssid);
        if (s_wifi_pass_ta) wifi_kb_attach(s_wifi_pass_ta, true);
    }
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
}

static void render_wifi_scan_list(const bt_state_t *st)
{
    if (!s_wifi_list || !st) return;
    lv_obj_clean(s_wifi_list);

    if (st->sys.scan_state == BT_WIFI_SCAN_RUNNING) {
        bt_ui_make_label(s_wifi_list, "Scanning networks...", BT_FONT_SM, BT_COL_AMBER, 12, 14);
        if (s_wifi_status) {
            lv_label_set_text(s_wifi_status, "Scanning...");
            lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_AMBER), 0);
        }
        return;
    }

    if (st->sys.scan_state == BT_WIFI_SCAN_ERROR) {
        bt_ui_make_label(s_wifi_list, "Scan failed. Tap Scan again.", BT_FONT_SM, BT_COL_RED, 12, 14);
        if (s_wifi_status) {
            lv_label_set_text(s_wifi_status, "Scan error");
            lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_RED), 0);
        }
        return;
    }

    int n = (int)st->sys.scan_count;
    if (n > BT_WIFI_SCAN_MAX) n = BT_WIFI_SCAN_MAX;
    if (n <= 0) {
        const char *msg = (st->sys.scan_state == BT_WIFI_SCAN_DONE)
            ? "No networks found. Tap Scan."
            : "Tap Scan to search networks";
        bt_ui_make_label(s_wifi_list, msg, BT_FONT_SM, BT_COL_TEXT_DIM, 12, 14);
        if (s_wifi_status && st->sys.scan_state == BT_WIFI_SCAN_DONE) {
            lv_label_set_text(s_wifi_status, "0 found");
            lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_TEXT_DIM), 0);
        }
        return;
    }

    if (s_wifi_status && st->sys.scan_state == BT_WIFI_SCAN_DONE) {
        char sbuf[32];
        snprintf(sbuf, sizeof(sbuf), "%d networks", n);
        lv_label_set_text(s_wifi_status, sbuf);
        lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_GREEN), 0);
    }

    for (int i = 0; i < n; i++) {
        snprintf(s_wifi_ssids[i], sizeof(s_wifi_ssids[i]), "%s", st->sys.scan_aps[i].ssid);
        char row_txt[64];
        snprintf(row_txt, sizeof(row_txt), "%s%s  (%ddBm)",
                 st->sys.scan_aps[i].secure ? "* " : "",
                 st->sys.scan_aps[i].ssid,
                 (int)st->sys.scan_aps[i].rssi);

        lv_obj_t *b = lv_button_create(s_wifi_list);
        lv_obj_set_pos(b, 5, 5 + i * 42);
        lv_obj_set_size(b, 278, 38);
        lv_obj_set_style_bg_color(b, bt_col(BT_COL_CARD_HI), 0);
        lv_obj_set_style_border_color(b, bt_col(BT_COL_BORDER), 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_radius(b, 6, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_style_bg_color(b, bt_col(BT_COL_AMBER_DIM), LV_STATE_PRESSED);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, row_txt);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_width(l, 260);
        lv_obj_set_style_text_font(l, BT_FONT_SM, 0);
        lv_obj_set_style_text_color(l, bt_col(BT_COL_TEXT), 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
        lv_obj_add_event_cb(b, on_ssid_pick, LV_EVENT_CLICKED, (void *)s_wifi_ssids[i]);
    }
}

static void on_wifi_scan_btn(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_wifi_request_scan();
    if (s_wifi_list) {
        lv_obj_clean(s_wifi_list);
        bt_ui_make_label(s_wifi_list, "Scanning networks...", BT_FONT_SM, BT_COL_AMBER, 12, 14);
    }
    if (s_wifi_status) {
        lv_label_set_text(s_wifi_status, "Scanning...");
        lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_AMBER), 0);
    }
    s_last_scan_state = BT_WIFI_SCAN_RUNNING;
}

static void on_ta_activate(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    wifi_kb_attach(ta, true);
}

#if LV_USE_KEYBOARD
static void on_kb_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (!s_wifi_kb) return;
    if (code == LV_EVENT_READY) {
        lv_obj_t *cur = lv_keyboard_get_textarea(s_wifi_kb);
        if (cur == s_wifi_ssid_ta && s_wifi_pass_ta) {
            wifi_kb_attach(s_wifi_pass_ta, true);
        } else {
            wifi_do_connect();
        }
    } else if (code == LV_EVENT_CANCEL) {
        lv_obj_add_flag(s_wifi_kb, LV_OBJ_FLAG_HIDDEN);
        if (s_wifi_ssid_ta) lv_obj_remove_state(s_wifi_ssid_ta, LV_STATE_FOCUSED);
        if (s_wifi_pass_ta) lv_obj_remove_state(s_wifi_pass_ta, LV_STATE_FOCUSED);
    }
}
#endif

static void on_wifi_show_pass(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    s_wifi_pass_visible = !s_wifi_pass_visible;
    if (s_wifi_pass_ta) lv_textarea_set_password_mode(s_wifi_pass_ta, !s_wifi_pass_visible);
    if (s_wifi_show_lbl) lv_label_set_text(s_wifi_show_lbl, s_wifi_pass_visible ? "Hide" : "Show");
    if (s_wifi_show_btn) bt_ui_set_pill_active(s_wifi_show_btn, s_wifi_pass_visible);
}

static void on_wifi_connect_btn(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    wifi_do_connect();
}

static void close_qr_scanner(void)
{
    if (s_qr_timer) {
        lv_timer_delete(s_qr_timer);
        s_qr_timer = NULL;
    }
    bt_camera_qr_stop();
    if (s_qr_buf) {
        free(s_qr_buf);
        s_qr_buf = NULL;
    }
    if (s_qr_ov) {
        lv_obj_add_flag(s_qr_ov, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_qr_cancel(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    close_qr_scanner();
}

static void on_qr_timer(lv_timer_t *t)
{
    (void)t;
    if (!s_qr_buf) return;
    char payload[192] = { 0 };
    if (bt_camera_qr_poll(s_qr_buf, QR_PREV_W, QR_PREV_H, payload, sizeof(payload))) {
        char ssid[33] = { 0 };
        char pass[65] = { 0 };
        bool hidden = false;
        if (bt_parse_wifi_qr(payload, ssid, sizeof(ssid), pass, sizeof(pass), &hidden)) {
            close_qr_scanner();
            bt_audio_play(BT_SOUND_NEW_BLOCK);
            if (s_wifi_ssid_ta) lv_textarea_set_text(s_wifi_ssid_ta, ssid);
            if (s_wifi_pass_ta) lv_textarea_set_text(s_wifi_pass_ta, pass);
            wifi_do_connect();
            return;
        } else if (s_qr_hint) {
            lv_label_set_text(s_qr_hint, "Not a Wi-Fi QR code - keep scanning");
        }
    }
    if (s_qr_img) lv_obj_invalidate(s_qr_img);
}

static void ensure_qr_modal(void)
{
    if (s_qr_ov) return;
    s_qr_ov = lv_obj_create(lv_layer_top());
    lv_obj_set_pos(s_qr_ov, 0, 0);
    lv_obj_set_size(s_qr_ov, BT_SCR_W, BT_SCR_H);
    lv_obj_set_style_bg_color(s_qr_ov, bt_col(0x05070A), 0);
    lv_obj_set_style_bg_opa(s_qr_ov, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_qr_ov, 0, 0);
    lv_obj_set_style_pad_all(s_qr_ov, 0, 0);
    lv_obj_clear_flag(s_qr_ov, LV_OBJ_FLAG_SCROLLABLE);

    bt_ui_make_label(s_qr_ov, "SCAN WI-FI QR CODE", BT_FONT_XL, BT_COL_AMBER, 24, 18);
    bt_ui_make_pill_btn(s_qr_ov, "Cancel", 676, 14, 100, 36, false, on_qr_cancel, NULL);

    lv_obj_t *vf = bt_ui_make_card(s_qr_ov, (BT_SCR_W - (QR_PREV_W + 24)) / 2, 74,
                                   QR_PREV_W + 24, QR_PREV_H + 24);
    bt_ui_add_brackets(vf, BT_COL_AMBER, 24, 3);
    s_qr_img = lv_image_create(vf);
    lv_obj_center(s_qr_img);

    s_qr_hint = bt_ui_make_label(s_qr_ov, "Hold your Wi-Fi QR code in front of the camera",
                                 BT_FONT_MD, BT_COL_TEXT_DIM, 0, 366);
    lv_obj_set_width(s_qr_hint, BT_SCR_W);
    lv_obj_set_style_text_align(s_qr_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(s_qr_ov, LV_OBJ_FLAG_HIDDEN);
}

static void on_wifi_qr_scan_btn(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    if (!bt_camera_is_detected()) return;
    ensure_qr_modal();

    int cw = 0, ch = 0;
    if (!bt_camera_qr_start(&cw, &ch)) {
        if (s_wifi_status) {
            lv_label_set_text(s_wifi_status, "Cam error");
            lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_RED), 0);
        }
        return;
    }
    s_qr_buf = calloc((size_t)(QR_PREV_W * QR_PREV_H), sizeof(uint16_t));
    if (!s_qr_buf) {
        bt_camera_qr_stop();
        return;
    }
    memset(&s_qr_dsc, 0, sizeof(s_qr_dsc));
    s_qr_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_qr_dsc.header.w = QR_PREV_W;
    s_qr_dsc.header.h = QR_PREV_H;
    s_qr_dsc.data_size = (uint32_t)(QR_PREV_W * QR_PREV_H * 2);
    s_qr_dsc.data = (const uint8_t *)s_qr_buf;
    lv_image_set_src(s_qr_img, &s_qr_dsc);
    lv_label_set_text(s_qr_hint, "Hold your Wi-Fi QR code in front of the camera");

    lv_obj_clear_flag(s_qr_ov, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_qr_ov);
    s_qr_timer = lv_timer_create(on_qr_timer, 80, NULL);
}

static void on_wifi_close_btn(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    close_qr_scanner();
    if (s_wifi_pass_ta) lv_textarea_set_text(s_wifi_pass_ta, "");
    if (s_wifi_ov) lv_obj_add_flag(s_wifi_ov, LV_OBJ_FLAG_HIDDEN);
}

static void ensure_wifi_modal(void)
{
    if (s_wifi_ov) return;
    s_wifi_ov = lv_obj_create(lv_layer_top());
    lv_obj_set_pos(s_wifi_ov, 0, 0);
    lv_obj_set_size(s_wifi_ov, BT_SCR_W, BT_SCR_H);
    lv_obj_set_style_bg_color(s_wifi_ov, bt_col(0x06080B), 0);
    lv_obj_set_style_bg_opa(s_wifi_ov, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_wifi_ov, 0, 0);
    lv_obj_set_style_pad_all(s_wifi_ov, 0, 0);
    lv_obj_clear_flag(s_wifi_ov, LV_OBJ_FLAG_SCROLLABLE);

    bt_ui_make_label(s_wifi_ov, "WI-FI SETUP", BT_FONT_XL, BT_COL_AMBER, 18, 10);
    s_wifi_ap_lbl = bt_ui_make_label(s_wifi_ov, "Netzwerk tippen & Passwort eingeben",
                                     BT_FONT_XS, BT_COL_TEXT_DIM, 174, 16);
    lv_obj_set_width(s_wifi_ap_lbl, 506);
    lv_label_set_long_mode(s_wifi_ap_lbl, LV_LABEL_LONG_DOT);
    bt_ui_make_pill_btn(s_wifi_ov, "Close", 698, 8, 84, 34, false, on_wifi_close_btn, NULL);

    /* Left: scanned Wi-Fi network list */
    s_wifi_list = lv_obj_create(s_wifi_ov);
    lv_obj_set_pos(s_wifi_list, 18, 48);
    lv_obj_set_size(s_wifi_list, 292, 178);
    lv_obj_set_style_bg_color(s_wifi_list, bt_col(BT_COL_CARD), 0);
    lv_obj_set_style_border_color(s_wifi_list, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_width(s_wifi_list, 1, 0);
    lv_obj_set_style_radius(s_wifi_list, 8, 0);
    lv_obj_set_style_pad_all(s_wifi_list, 0, 0);
    lv_obj_set_scroll_dir(s_wifi_list, LV_DIR_VER);
    bt_ui_make_label(s_wifi_list, "Tap Scan to search networks", BT_FONT_SM, BT_COL_TEXT_DIM, 12, 14);

    /* Right: SSID + Password fields + Show toggle + Action bar */
    bt_ui_make_label(s_wifi_ov, "SSID", BT_FONT_XS, BT_COL_TEXT_MUT, 324, 48);
    s_wifi_ssid_ta = lv_textarea_create(s_wifi_ov);
    lv_obj_set_pos(s_wifi_ssid_ta, 324, 64);
    lv_obj_set_size(s_wifi_ssid_ta, 458, 42);
    lv_textarea_set_max_length(s_wifi_ssid_ta, 32);
    style_wifi_ta(s_wifi_ssid_ta, "Netzwerkname (SSID)");
    lv_obj_add_event_cb(s_wifi_ssid_ta, on_ta_activate, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_wifi_ssid_ta, on_ta_activate, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_wifi_ssid_ta, on_ta_activate, LV_EVENT_FOCUSED, NULL);

    bt_ui_make_label(s_wifi_ov, "Password", BT_FONT_XS, BT_COL_TEXT_MUT, 324, 112);
    s_wifi_pass_ta = lv_textarea_create(s_wifi_ov);
    lv_obj_set_pos(s_wifi_pass_ta, 324, 128);
    lv_obj_set_size(s_wifi_pass_ta, 380, 42);
    lv_textarea_set_max_length(s_wifi_pass_ta, 64);
    lv_textarea_set_password_mode(s_wifi_pass_ta, true);
    style_wifi_ta(s_wifi_pass_ta, "WLAN-Passwort eingeben");
    lv_obj_add_event_cb(s_wifi_pass_ta, on_ta_activate, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_wifi_pass_ta, on_ta_activate, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_wifi_pass_ta, on_ta_activate, LV_EVENT_FOCUSED, NULL);

    s_wifi_show_btn = bt_ui_make_pill_btn(s_wifi_ov, "Show", 712, 128, 70, 42, false, on_wifi_show_pass, NULL);
    s_wifi_show_lbl = lv_obj_get_child(s_wifi_show_btn, 0);

    bt_ui_make_pill_btn(s_wifi_ov, "Scan", 324, 182, 86, 40, false, on_wifi_scan_btn, NULL);
    s_wifi_qr_btn = bt_ui_make_pill_btn(s_wifi_ov, "QR Scan", 418, 182, 98, 40, false, on_wifi_qr_scan_btn, NULL);
    lv_obj_set_style_border_color(s_wifi_qr_btn, bt_col(BT_COL_AMBER), 0);
    lv_obj_add_flag(s_wifi_qr_btn, LV_OBJ_FLAG_HIDDEN); /* auto-shown ONLY when camera detected */
    bt_ui_make_pill_btn(s_wifi_ov, "Connect", 524, 182, 110, 40, true, on_wifi_connect_btn, NULL);
    s_wifi_status = bt_ui_make_label(s_wifi_ov, "Ready", BT_FONT_SM, BT_COL_GREEN, 642, 193);
    lv_obj_set_width(s_wifi_status, 140);
    lv_label_set_long_mode(s_wifi_status, LV_LABEL_LONG_DOT);

#if LV_USE_KEYBOARD
    s_wifi_kb = lv_keyboard_create(s_wifi_ov);
    /* CRITICAL: lv_keyboard_constructor sets LV_ALIGN_BOTTOM_MID; reset to TOP_LEFT before set_pos! */
    lv_obj_set_align(s_wifi_kb, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(s_wifi_kb, 10, 234);
    lv_obj_set_size(s_wifi_kb, BT_SCR_W - 20, 240);
    lv_obj_set_style_bg_color(s_wifi_kb, bt_col(0x0D1117), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_wifi_kb, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_wifi_kb, bt_col(BT_COL_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_wifi_kb, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(s_wifi_kb, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_wifi_kb, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_wifi_kb, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_column(s_wifi_kb, 5, LV_PART_MAIN);

    lv_obj_set_style_bg_color(s_wifi_kb, bt_col(0x1B222D), LV_PART_ITEMS);
    lv_obj_set_style_text_color(s_wifi_kb, bt_col(BT_COL_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_text_font(s_wifi_kb, BT_FONT_MD, LV_PART_ITEMS);
    lv_obj_set_style_border_color(s_wifi_kb, bt_col(0x2D394A), LV_PART_ITEMS);
    lv_obj_set_style_border_width(s_wifi_kb, 1, LV_PART_ITEMS);
    lv_obj_set_style_radius(s_wifi_kb, 6, LV_PART_ITEMS);

    lv_obj_set_style_bg_color(s_wifi_kb, bt_col(0x292114), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_color(s_wifi_kb, bt_col(BT_COL_AMBER), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(s_wifi_kb, bt_col(BT_COL_AMBER), LV_PART_ITEMS | LV_STATE_CHECKED);

    lv_obj_set_style_bg_color(s_wifi_kb, bt_col(BT_COL_AMBER), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(s_wifi_kb, bt_col(0x0B0E12), LV_PART_ITEMS | LV_STATE_PRESSED);

    lv_keyboard_set_textarea(s_wifi_kb, s_wifi_ssid_ta);
    lv_obj_add_event_cb(s_wifi_kb, on_kb_event, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_wifi_kb, on_kb_event, LV_EVENT_CANCEL, NULL);
#endif
    lv_obj_add_flag(s_wifi_ov, LV_OBJ_FLAG_HIDDEN);
}

void bt_scr_config_open_wifi_setup(bool open)
{
    if (!open) {
        close_qr_scanner();
        if (s_wifi_ov) lv_obj_add_flag(s_wifi_ov, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    ensure_wifi_modal();
    bt_settings_t *cfg = alloc_cfg_copy();
    bool has_ssid = (cfg && cfg->wifi_ssid[0] != '\0');
    if (cfg && s_wifi_ssid_ta) {
        lv_textarea_set_text(s_wifi_ssid_ta, cfg->wifi_ssid);
    }
    free(cfg);
    if (s_wifi_pass_ta) {
        lv_textarea_set_text(s_wifi_pass_ta, "");
        lv_textarea_set_password_mode(s_wifi_pass_ta, true);
    }
    s_wifi_pass_visible = false;
    if (s_wifi_show_lbl) lv_label_set_text(s_wifi_show_lbl, "Show");
    if (s_wifi_show_btn) bt_ui_set_pill_active(s_wifi_show_btn, false);
    if (s_wifi_status) {
        lv_label_set_text(s_wifi_status, "Scanning...");
        lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_AMBER), 0);
    }
    if (s_wifi_qr_btn) {
        if (bt_camera_is_detected()) lv_obj_clear_flag(s_wifi_qr_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_wifi_qr_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_wifi_ap_lbl) {
        lv_label_set_text(s_wifi_ap_lbl,
                          bt_camera_is_detected()
                              ? "Netzwerk tippen, Passwort eingeben oder QR scannen"
                              : "Netzwerk tippen & Passwort direkt eingeben");
    }
    lv_obj_clear_flag(s_wifi_ov, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_wifi_ov);
    wifi_kb_attach(has_ssid ? s_wifi_pass_ta : s_wifi_ssid_ta, true);
    bt_wifi_request_scan();
    s_last_scan_state = BT_WIFI_SCAN_IDLE;
    s_last_scan_count = 255;
}

void bt_scr_config_focus_wifi_pass(void)
{
    if (s_wifi_pass_ta) wifi_kb_attach(s_wifi_pass_ta, true);
}

#ifndef ESP_PLATFORM
void bt_scr_config_test_get_wifi_widgets(lv_obj_t **out_ssid, lv_obj_t **out_pass, lv_obj_t **out_kb)
{
    if (out_ssid) *out_ssid = s_wifi_ssid_ta;
    if (out_pass) *out_pass = s_wifi_pass_ta;
    if (out_kb) *out_kb = s_wifi_kb;
}
#endif

static void on_open_wifi_setup(lv_event_t *e)
{
    (void)e;
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_scr_config_open_wifi_setup(true);
}

static lv_obj_t *make_switch(lv_obj_t *parent, int x, int y, int id)
{
    lv_obj_t *sw = lv_switch_create(parent);
    lv_obj_set_pos(sw, x, y);
    lv_obj_set_size(sw, 56, 28);
    lv_obj_set_style_bg_color(sw, bt_col(0x27303D), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, bt_col(BT_COL_AMBER), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_ext_click_area(sw, 12);
    lv_obj_add_event_cb(sw, on_switch_toggle, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)id);
    return sw;
}

lv_obj_t *bt_scr_config_create(void)
{
    s_scr = bt_ui_make_screen();
    bt_ui_make_label(s_scr, "KONFIGURATION", BT_FONT_XL, BT_COL_AMBER, 24, 34);

    /* Left Card: QR Code + Web-UI URL + OTA info */
    lv_obj_t *ql = bt_ui_make_card(s_scr, 24, 76, 250, 380);
    lv_obj_add_flag(ql, LV_OBJ_FLAG_CLICKABLE);
    bt_ui_add_brackets(ql, BT_COL_AMBER, 16, 2);
    bt_ui_make_label(ql, "WEB-KONFIGURATION", BT_FONT_XS, BT_COL_TEXT_MUT, 18, 14);

#if LV_USE_QRCODE
    s_qr = lv_qrcode_create(ql);
    lv_qrcode_set_size(s_qr, 178);
    lv_qrcode_set_dark_color(s_qr, bt_col(0x000000));
    lv_qrcode_set_light_color(s_qr, bt_col(0xFFFFFF));
    lv_obj_set_pos(s_qr, 36, 42);
    lv_obj_add_flag(s_qr, LV_OBJ_FLAG_HIDDEN);
#else
    lv_obj_t *qph = lv_obj_create(ql);
    lv_obj_set_pos(qph, 36, 42);
    lv_obj_set_size(qph, 178, 178);
    lv_obj_set_style_bg_color(qph, bt_col(0xFFFFFF), 0);
    bt_ui_make_label(qph, "QR", BT_FONT_MEGA, 0x000000, 48, 60);
#endif

    /* Shown instead of a fake 192.168.4.1 QR code whenever no Wi-Fi / Hotspot is active */
    s_offline_box = lv_obj_create(ql);
    lv_obj_set_pos(s_offline_box, 26, 46);
    lv_obj_set_size(s_offline_box, 198, 170);
    lv_obj_set_style_bg_color(s_offline_box, bt_col(0x11161E), 0);
    lv_obj_set_style_border_color(s_offline_box, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_width(s_offline_box, 1, 0);
    lv_obj_set_style_radius(s_offline_box, 10, 0);
    lv_obj_set_style_pad_all(s_offline_box, 0, 0);
    lv_obj_clear_flag(s_offline_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *wico = bt_ui_make_label(s_offline_box, LV_SYMBOL_WIFI, BT_FONT_MEGA, BT_COL_AMBER, 0, 22);
    lv_obj_set_width(wico, 196);
    lv_obj_set_style_text_align(wico, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *wmsg = bt_ui_make_label(s_offline_box, "WLAN direkt am\nTouchscreen einrichten",
                                      BT_FONT_SM, BT_COL_TEXT_DIM, 8, 96);
    lv_obj_set_width(wmsg, 180);
    lv_obj_set_style_text_align(wmsg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_event_cb(s_offline_box, on_open_wifi_setup, LV_EVENT_CLICKED, NULL);

    s_ip_lbl = bt_ui_make_label(ql, "Kein WLAN verbunden\nTippe auf Wi-Fi Setup", BT_FONT_SM, BT_COL_TEXT, 12, 228);
    lv_obj_set_width(s_ip_lbl, 226);
    lv_obj_set_style_text_align(s_ip_lbl, LV_TEXT_ALIGN_CENTER, 0);

    s_node_lbl = bt_ui_make_label(ql, "Node: Public mempool.space", BT_FONT_XS, BT_COL_TEXT_DIM, 12, 280);
    lv_obj_set_width(s_node_lbl, 226);
    lv_label_set_long_mode(s_node_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_node_lbl, LV_TEXT_ALIGN_CENTER, 0);

    s_ota_lbl = bt_ui_make_label(ql, "Firmware v" BT_FW_VERSION " | Latest", BT_FONT_XS, BT_COL_GREEN, 12, 302);
    lv_obj_set_width(s_ota_lbl, 226);
    lv_obj_set_style_text_align(s_ota_lbl, LV_TEXT_ALIGN_CENTER, 0);

    s_wifi_setup_btn = bt_ui_make_pill_btn(ql, "Wi-Fi Setup", 36, 328, 178, 36, true, on_open_wifi_setup, NULL);

    /* Right Card: Quick Controls (clickable so stray taps don't flip pages) */
    lv_obj_t *rc = bt_ui_make_card(s_scr, 290, 76, 486, 380);
    lv_obj_add_flag(rc, LV_OBJ_FLAG_CLICKABLE);
    bt_ui_add_brackets(rc, BT_COL_BRACKET, 16, 2);

    /* Row 0: Currency */
    bt_ui_make_label(rc, "Currency", BT_FONT_MD, BT_COL_TEXT, 22, 22);
    s_cur_btn[0] = bt_ui_make_pill_btn(rc, "EUR", 252, 16, 66, 32, true, on_cur_btn, (void *)(intptr_t)0);
    s_cur_btn[1] = bt_ui_make_pill_btn(rc, "USD", 326, 16, 66, 32, false, on_cur_btn, (void *)(intptr_t)1);
    s_cur_btn[2] = bt_ui_make_pill_btn(rc, "CHF", 400, 16, 66, 32, false, on_cur_btn, (void *)(intptr_t)2);

    /* Toggle rows */
    const char *lbls[6] = {
        "Split-Screen (2 Currencies)",
        "Price Alert Enabled",
        "Night Mode (Dim / Mute)",
        "Sound (ES8311 Chimes)",
        "Battery Save (Auto-Dim)",
        "180° Display Rotation"
    };
    lv_obj_t **sws[6] = { &s_sw_split, &s_sw_alert, &s_sw_night, &s_sw_sound, &s_sw_bat, &s_sw_rot };
    for (int i = 0; i < 6; i++) {
        int ry = 66 + i * 38;
        bt_ui_make_label(rc, lbls[i], BT_FONT_MD, BT_COL_TEXT, 22, ry + 3);
        *sws[i] = make_switch(rc, 408, ry, i);
    }

    /* Volume slider + Test button */
    bt_ui_make_label(rc, "Volume", BT_FONT_MD, BT_COL_TEXT, 22, 300);
    s_vol_slider = lv_slider_create(rc);
    lv_obj_set_pos(s_vol_slider, 134, 302);
    lv_obj_set_size(s_vol_slider, 178, 16);
    lv_slider_set_range(s_vol_slider, 0, 100);
    lv_obj_set_style_bg_color(s_vol_slider, bt_col(0x27303D), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_vol_slider, bt_col(BT_COL_AMBER), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_vol_slider, bt_col(BT_COL_TEXT), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_vol_slider, 6, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s_vol_slider, 10);
    lv_obj_add_event_cb(s_vol_slider, on_vol_change, LV_EVENT_VALUE_CHANGED, NULL);
    s_vol_lbl = bt_ui_make_label(rc, "70%", BT_FONT_SM, BT_COL_TEXT_DIM, 322, 300);
    bt_ui_make_pill_btn(rc, "Test", 386, 294, 78, 32, true, on_test_sound, NULL);

    /* Auto-rotate row */
    bt_ui_make_label(rc, "Auto Page Rotate", BT_FONT_MD, BT_COL_TEXT, 22, 340);
    s_rot_lbl = bt_ui_make_label(rc, "Off", BT_FONT_MD, BT_COL_AMBER, 280, 340);
    bt_ui_make_pill_btn(rc, "Cycle", 364, 334, 100, 32, false, on_cycle_autorot, NULL);

    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_config_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg) return;
    (void)s_last_seq_rendered;

    bool has_web_ip = (st->sys.wifi_connected && st->sys.ip_addr[0] != '\0') || st->sys.ap_mode;
    const char *ip = st->sys.ap_mode ? "192.168.4.1" : st->sys.ip_addr;
    if (has_web_ip) {
        char url[96];
        snprintf(url, sizeof(url), "http://%s", ip);
#if LV_USE_QRCODE
        if (s_qr) {
            if (strcmp(url, s_last_qr_url) != 0) {
                lv_qrcode_update(s_qr, url, (uint32_t)strlen(url));
                snprintf(s_last_qr_url, sizeof(s_last_qr_url), "%s", url);
            }
            lv_obj_clear_flag(s_qr, LV_OBJ_FLAG_HIDDEN);
        }
#endif
        if (s_offline_box) lv_obj_add_flag(s_offline_box, LV_OBJ_FLAG_HIDDEN);
    } else {
#if LV_USE_QRCODE
        if (s_qr) lv_obj_add_flag(s_qr, LV_OBJ_FLAG_HIDDEN);
#endif
        if (s_offline_box) lv_obj_clear_flag(s_offline_box, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_wifi_setup_btn) {
        bt_ui_set_pill_active(s_wifi_setup_btn, !st->sys.wifi_connected);
    }

    char ib[140];
    if (st->sys.ap_mode && st->sys.softap_pass[0]) {
        snprintf(ib, sizeof(ib), "Hotspot: %s\n192.168.4.1 | PW: %s", BT_SOFTAP_SSID, st->sys.softap_pass);
    } else if (st->sys.ap_mode) {
        snprintf(ib, sizeof(ib), "Hotspot: %s\nhttp://192.168.4.1", BT_SOFTAP_SSID);
    } else if (st->sys.wifi_connected && st->sys.ip_addr[0]) {
        snprintf(ib, sizeof(ib), "http://%s.local\n%s", BT_HOSTNAME, ip);
    } else if (st->sys.wifi_connecting) {
        snprintf(ib, sizeof(ib), "Verbinde WLAN...\n%s", cfg->wifi_ssid);
    } else {
        snprintf(ib, sizeof(ib), "Kein WLAN verbunden\nTippe auf Wi-Fi Setup");
    }
    lv_label_set_text(s_ip_lbl, ib);

    if (s_wifi_ov && !lv_obj_has_flag(s_wifi_ov, LV_OBJ_FLAG_HIDDEN)) {
        if (s_wifi_ap_lbl) {
            if (st->sys.ap_mode && st->sys.softap_pass[0]) {
                snprintf(ib, sizeof(ib), "Hotspot: %s  PW: %s  |  192.168.4.1",
                         BT_SOFTAP_SSID, st->sys.softap_pass);
            } else if (st->sys.ap_mode) {
                snprintf(ib, sizeof(ib), "Hotspot: %s  |  http://192.168.4.1", BT_SOFTAP_SSID);
            } else if (st->sys.camera_detected) {
                snprintf(ib, sizeof(ib), "Netzwerk tippen, Passwort eingeben oder QR scannen");
            } else {
                snprintf(ib, sizeof(ib), "Netzwerk tippen & Passwort direkt eingeben");
            }
            lv_label_set_text(s_wifi_ap_lbl, ib);
        }
        if (st->sys.scan_state != s_last_scan_state || st->sys.scan_count != s_last_scan_count) {
            s_last_scan_state = st->sys.scan_state;
            s_last_scan_count = st->sys.scan_count;
            render_wifi_scan_list(st);
        }
        if (s_wifi_status) {
            if (st->sys.wifi_connected) {
                snprintf(ib, sizeof(ib), "OK: %s", st->sys.ip_addr);
                lv_label_set_text(s_wifi_status, ib);
                lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_GREEN), 0);
            } else if (st->sys.wifi_connecting) {
                lv_label_set_text(s_wifi_status, "Connecting...");
                lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_AMBER), 0);
            } else if (st->sys.wifi_auth_failed && st->sys.scan_state != BT_WIFI_SCAN_RUNNING) {
                lv_label_set_text(s_wifi_status, "Failed - retry");
                lv_obj_set_style_text_color(s_wifi_status, bt_col(BT_COL_RED), 0);
            }
        }
    }

    if (s_wifi_qr_btn) {
        if (st->sys.camera_detected) lv_obj_clear_flag(s_wifi_qr_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_wifi_qr_btn, LV_OBJ_FLAG_HIDDEN);
    }

    if (s_node_lbl) {
        if (st->node.active && st->node.reachable) {
            snprintf(ib, sizeof(ib), "Node: %s (OK)",
                     st->node.source_label[0] ? st->node.source_label : "Own Node");
            lv_obj_set_style_text_color(s_node_lbl, bt_col(BT_COL_GREEN), 0);
        } else if (st->node.active) {
            snprintf(ib, sizeof(ib), "Node: Offline (Fallback)");
            lv_obj_set_style_text_color(s_node_lbl, bt_col(BT_COL_RED), 0);
        } else {
            snprintf(ib, sizeof(ib), "Node: Public mempool.space");
            lv_obj_set_style_text_color(s_node_lbl, bt_col(BT_COL_TEXT_DIM), 0);
        }
        lv_label_set_text(s_node_lbl, ib);
    }

    if (st->ota.update_available) {
        snprintf(ib, sizeof(ib), "Update: %s available", st->ota.latest_version);
        lv_obj_set_style_text_color(s_ota_lbl, bt_col(BT_COL_AMBER), 0);
    } else {
        snprintf(ib, sizeof(ib), "Firmware v%s | Latest", BT_FW_VERSION);
        lv_obj_set_style_text_color(s_ota_lbl, bt_col(BT_COL_GREEN), 0);
    }
    lv_label_set_text(s_ota_lbl, ib);

    for (int i = 0; i < 3; i++) bt_ui_set_pill_active(s_cur_btn[i], (bt_currency_t)i == cfg->currency);

    if (cfg->split_screen) lv_obj_add_state(s_sw_split, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw_split, LV_STATE_CHECKED);
    if (cfg->alert_enabled) lv_obj_add_state(s_sw_alert, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw_alert, LV_STATE_CHECKED);
    if (cfg->nightmode_enabled) lv_obj_add_state(s_sw_night, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw_night, LV_STATE_CHECKED);
    if (cfg->sound_master) lv_obj_add_state(s_sw_sound, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw_sound, LV_STATE_CHECKED);
    if (cfg->battery_mode) lv_obj_add_state(s_sw_bat, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw_bat, LV_STATE_CHECKED);
    if (cfg->rotate_180) lv_obj_add_state(s_sw_rot, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw_rot, LV_STATE_CHECKED);

    if (!lv_obj_has_state(s_vol_slider, LV_STATE_PRESSED)) {
        lv_slider_set_value(s_vol_slider, cfg->sound_volume, LV_ANIM_OFF);
        snprintf(ib, sizeof(ib), "%u%%", cfg->sound_volume);
        lv_label_set_text(s_vol_lbl, ib);
    }
    if (cfg->auto_rotate_sec == 0) snprintf(ib, sizeof(ib), "Off");
    else snprintf(ib, sizeof(ib), "%us", cfg->auto_rotate_sec);
    lv_label_set_text(s_rot_lbl, ib);
}
