#ifndef BT_UI_SCREENS_H
#define BT_UI_SCREENS_H

#include "bt_types.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Navigation / Menu / Status Chrome */
void bt_ui_nav_init(lv_obj_t *top_layer);
void bt_ui_nav_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_ui_nav_show_menu(bool show);
void bt_ui_nav_attach_zones(lv_obj_t *scr);

/* 01 Price (+ Split-Screen) */
lv_obj_t *bt_scr_price_create(void);
void bt_scr_price_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_scr_price_set_split(bool split);

/* 02 Chart */
lv_obj_t *bt_scr_chart_create(void);
void bt_scr_chart_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_scr_chart_on_enter(void);
void bt_scr_chart_select_tf(bt_timeframe_t tf);
bool bt_scr_chart_is_loading(void);
bt_timeframe_t bt_scr_chart_displayed_tf(void);

/* 03 Block & Mempool Live */
lv_obj_t *bt_scr_mempool_create(void);
void bt_scr_mempool_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_scr_mempool_set_classic(bool classic);
void bt_scr_mempool_zoom(float ratio);

/* 04 Mining */
lv_obj_t *bt_scr_mining_create(void);
void bt_scr_mining_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_scr_mining_on_enter(void);

/* 05 Market */
lv_obj_t *bt_scr_market_create(void);
void bt_scr_market_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_scr_market_on_enter(void);

/* 06 Bitaxe */
lv_obj_t *bt_scr_bitaxe_create(void);
void bt_scr_bitaxe_refresh(const bt_state_t *st, const bt_settings_t *cfg);

/* 07 Calculator */
lv_obj_t *bt_scr_calc_create(void);
void bt_scr_calc_refresh(const bt_state_t *st, const bt_settings_t *cfg);

/* 08 Clock & World Clock & Dot-Matrix Map */
lv_obj_t *bt_scr_clock_create(void);
void bt_scr_clock_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_scr_clock_set_world(bool world);
void bt_scr_clock_open_map(int city_slot, bool open);

/* 09 Config */
lv_obj_t *bt_scr_config_create(void);
void bt_scr_config_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_scr_config_open_wifi_setup(bool open);
void bt_scr_config_focus_wifi_pass(void);

/* 10 SD-Card Photo & Video Slideshow */
lv_obj_t *bt_scr_slideshow_create(void);
void bt_scr_slideshow_refresh(const bt_state_t *st, const bt_settings_t *cfg);
void bt_scr_slideshow_on_enter(void);
void bt_scr_slideshow_on_leave(void);
void bt_scr_slideshow_set_hud_visible(bool visible);

#ifdef __cplusplus
}
#endif

#endif /* BT_UI_SCREENS_H */
