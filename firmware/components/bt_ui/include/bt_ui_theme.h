#ifndef BT_UI_THEME_H
#define BT_UI_THEME_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Screen geometry (landscape) */
#define BT_SCR_W 800
#define BT_SCR_H 480

/* Dark Industrial HUD Palette */
#define BT_COL_BG         0x000000
#define BT_COL_SURFACE    0x101318
#define BT_COL_CARD       0x13161B
#define BT_COL_CARD_HI    0x1B1F27
#define BT_COL_BORDER     0x242A34
#define BT_COL_BRACKET    0x4B5566
#define BT_COL_AMBER      0xF7931A
#define BT_COL_AMBER_DIM  0x3A2508
#define BT_COL_GREEN      0x22C55E
#define BT_COL_TEAL       0x10B981
#define BT_COL_BLUE       0x3B82F6
#define BT_COL_INDIGO     0x6366F1
#define BT_COL_PURPLE     0x7C3AED
#define BT_COL_RED        0xEF4444
#define BT_COL_YELLOW     0xEAB308
#define BT_COL_TEXT       0xF5F7FA
#define BT_COL_TEXT_DIM   0x9AA4B2
#define BT_COL_TEXT_MUT   0x5E6877

/* Helper font aliases (LVGL 9.5 Montserrat built-in) */
#define BT_FONT_XS   (&lv_font_montserrat_12)
#define BT_FONT_SM   (&lv_font_montserrat_14)
#define BT_FONT_MD   (&lv_font_montserrat_16)
#define BT_FONT_LG   (&lv_font_montserrat_20)
#define BT_FONT_XL   (&lv_font_montserrat_24)
#define BT_FONT_XXL  (&lv_font_montserrat_28)
#define BT_FONT_HERO (&lv_font_montserrat_36)
#define BT_FONT_MEGA (&lv_font_montserrat_48)

static inline lv_color_t bt_col(uint32_t hex) { return lv_color_hex(hex); }

/** Create a clean flat dark screen container (800x480, no scroll). */
lv_obj_t *bt_ui_make_screen(void);

/** Create a subtle dark industrial card (#13161B) with thin border. */
lv_obj_t *bt_ui_make_card(lv_obj_t *parent, int x, int y, int w, int h);

/** Overlay crisp L-shaped corner brackets onto any card object. */
void bt_ui_add_brackets(lv_obj_t *card, uint32_t color_hex, int len, int thick);

/** Create a clean non-wrapping styled label positioned absolutely. */
lv_obj_t *bt_ui_make_label(lv_obj_t *parent, const char *txt, const lv_font_t *font,
                           uint32_t color_hex, int x, int y);

/** Create a pill button with dark or amber style. */
lv_obj_t *bt_ui_make_pill_btn(lv_obj_t *parent, const char *txt, int x, int y, int w, int h,
                              bool active, lv_event_cb_t cb, void *user_data);

/** Set pill button active visual state. */
void bt_ui_set_pill_active(lv_obj_t *btn, bool active);

/** Create a crisp horizontal progress bar (rounded corners, amber or custom fill). */
lv_obj_t *bt_ui_make_bar(lv_obj_t *parent, int x, int y, int w, int h, uint32_t fill_hex);

/** Format HH:MM clock + date string from bt_sys_status_t + tz offset. */
void bt_ui_format_clock_now(int64_t epoch, int offset_min, bool english,
                            char *hhmm, size_t hhmm_len,
                            char *date_str, size_t date_len,
                            int *out_hour, int *out_min, int *out_month, int *out_day, int *out_year);

#ifdef __cplusplus
}
#endif

#endif /* BT_UI_THEME_H */
