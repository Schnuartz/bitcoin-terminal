#include "bt_ui_theme.h"
#include <stdio.h>
#include <time.h>

lv_obj_t *bt_ui_make_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_size(scr, BT_SCR_W, BT_SCR_H);
    lv_obj_set_style_bg_color(scr, bt_col(BT_COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    return scr;
}

lv_obj_t *bt_ui_make_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_color(c, bt_col(BT_COL_CARD), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(c, bt_col(BT_COL_BORDER), 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_radius(c, 6, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return c;
}

static void add_rect(lv_obj_t *p, int x, int y, int w, int h, uint32_t col)
{
    lv_obj_t *r = lv_obj_create(p);
    lv_obj_set_pos(r, x, y);
    lv_obj_set_size(r, w, h);
    lv_obj_set_style_bg_color(r, bt_col(col), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_radius(r, 0, 0);
    lv_obj_set_style_pad_all(r, 0, 0);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
}

void bt_ui_add_brackets(lv_obj_t *card, uint32_t color_hex, int len, int thick)
{
    if (!card) return;
    lv_obj_update_layout(card);
    int w = lv_obj_get_width(card);
    int h = lv_obj_get_height(card);
    if (w < len * 2 || h < len * 2) return;

    /* Adjust for 1px border offset */
    int ox = -1, oy = -1;
    /* Top-Left */
    add_rect(card, ox, oy, len, thick, color_hex);
    add_rect(card, ox, oy, thick, len, color_hex);
    /* Top-Right */
    add_rect(card, w - len - 1, oy, len, thick, color_hex);
    add_rect(card, w - thick - 1, oy, thick, len, color_hex);
    /* Bottom-Left */
    add_rect(card, ox, h - thick - 1, len, thick, color_hex);
    add_rect(card, ox, h - len - 1, thick, len, color_hex);
    /* Bottom-Right */
    add_rect(card, w - len - 1, h - thick - 1, len, thick, color_hex);
    add_rect(card, w - thick - 1, h - len - 1, thick, len, color_hex);
}

lv_obj_t *bt_ui_make_label(lv_obj_t *parent, const char *txt, const lv_font_t *font,
                           uint32_t color_hex, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt ? txt : "");
    lv_obj_set_style_text_font(l, font ? font : BT_FONT_MD, 0);
    lv_obj_set_style_text_color(l, bt_col(color_hex), 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

lv_obj_t *bt_ui_make_pill_btn(lv_obj_t *parent, const char *txt, int x, int y, int w, int h,
                              bool active, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, bt_col(BT_COL_AMBER), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, bt_col(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, 8);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt ? txt : "");
    lv_obj_set_style_text_font(l, BT_FONT_SM, 0);
    lv_obj_center(l);

    bt_ui_set_pill_active(b, active);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    return b;
}

void bt_ui_set_pill_active(lv_obj_t *btn, bool active)
{
    if (!btn) return;
    lv_obj_set_style_bg_color(btn, bt_col(active ? BT_COL_AMBER : BT_COL_CARD), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(btn, bt_col(active ? BT_COL_AMBER : BT_COL_BORDER), 0);
    lv_obj_t *lbl = lv_obj_get_child(btn, 0);
    if (lbl) {
        lv_obj_set_style_text_color(lbl, bt_col(active ? 0x000000 : BT_COL_TEXT_DIM), 0);
    }
}

lv_obj_t *bt_ui_make_bar(lv_obj_t *parent, int x, int y, int w, int h, uint32_t fill_hex)
{
    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_set_pos(bar, x, y);
    lv_obj_set_size(bar, w, h);
    lv_bar_set_range(bar, 0, 1000);
    lv_obj_set_style_bg_color(bar, bt_col(0x1E242D), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, h / 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, bt_col(fill_hex), LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, h / 2, LV_PART_INDICATOR);
    return bar;
}

void bt_ui_format_clock_now(int64_t epoch, int offset_min, bool english,
                            char *hhmm, size_t hhmm_len,
                            char *date_str, size_t date_len,
                            int *out_hour, int *out_min, int *out_month, int *out_day, int *out_year)
{
    if (epoch <= 100000) epoch = 1798459200LL; /* clean fallback before SNTP sync */
    time_t adj = (time_t)(epoch + (int64_t)offset_min * 60LL);
    struct tm tmv;
    gmtime_r(&adj, &tmv);

    if (out_hour) *out_hour = tmv.tm_hour;
    if (out_min) *out_min = tmv.tm_min;
    if (out_month) *out_month = tmv.tm_mon + 1;
    if (out_day) *out_day = tmv.tm_mday;
    if (out_year) *out_year = 1900 + tmv.tm_year;

    if (hhmm && hhmm_len) {
        snprintf(hhmm, hhmm_len, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
    }
    if (date_str && date_len) {
        static const char *wd_de[7] = { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" };
        static const char *wd_en[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
        static const char *mo_de[12] = { "Jan","Feb","Mrz","Apr","Mai","Jun","Jul","Aug","Sep","Okt","Nov","Dez" };
        static const char *mo_en[12] = { "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec" };
        const char *wd = english ? wd_en[tmv.tm_wday % 7] : wd_de[tmv.tm_wday % 7];
        const char *mo = english ? mo_en[tmv.tm_mon % 12] : mo_de[tmv.tm_mon % 12];
        snprintf(date_str, date_len, "%s, %02d. %s %d", wd, tmv.tm_mday, mo, 1900 + tmv.tm_year);
    }
}
