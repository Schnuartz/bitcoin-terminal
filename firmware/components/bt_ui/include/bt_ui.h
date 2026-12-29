#ifndef BT_UI_H
#define BT_UI_H

#include "bt_types.h"
#include "lvgl.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize LVGL 9.5 Dark Industrial HUD (call with LVGL mutex held). */
void bt_ui_init(void);

/** Refresh active screen from latest bt_state snapshot (call with LVGL mutex held). */
void bt_ui_refresh(void);

/** Switch to a specific screen (0..8). */
void bt_ui_show_page(bt_page_id_t page);

/** Return currently displayed page ID. */
bt_page_id_t bt_ui_current_page(void);

/** Open/close the 3x3 tile navigation menu overlay. */
void bt_ui_toggle_menu(bool show);

/** Switch sub-mode views (used by touch toggles & host screenshot renderer). */
void bt_ui_set_price_split(bool split);
void bt_ui_set_block_classic(bool classic);
void bt_ui_set_clock_world(bool world);
void bt_ui_open_world_map(int city_slot, bool open);
void bt_ui_open_wifi_setup(bool open);

/** Multi-touch pinch-to-zoom hook (called from raw GT911 driver with scale factor delta). */
void bt_ui_handle_pinch(float scale_ratio);

/** Set display backlight callback (bridges UI brightness slider to board hardware). */
typedef void (*bt_ui_brightness_cb_t)(uint8_t pct);
void bt_ui_set_brightness_cb(bt_ui_brightness_cb_t cb);

/** Set rotation callback (bridges 180° toggle to board hardware). */
typedef void (*bt_ui_rotation_cb_t)(bool rot_180);
void bt_ui_set_rotation_cb(bt_ui_rotation_cb_t cb);

#ifdef __cplusplus
}
#endif

#endif /* BT_UI_H */
