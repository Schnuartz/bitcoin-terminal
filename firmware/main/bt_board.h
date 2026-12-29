#ifndef BT_BOARD_H
#define BT_BOARD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3 display (ST7701 800x480 landscape) & rotated GT911 touch. */
bool bt_board_display_init(bool rotate_180);

/** Lock/unlock LVGL adapter mutex. */
bool bt_board_lvgl_lock(int timeout_ms);
void bt_board_lvgl_unlock(void);

/** Set display backlight brightness (0..100%). */
void bt_board_set_brightness(uint8_t pct);

/** Request 180-degree display rotation (reboots cleanly so framebuffer + GT911 touch stay aligned). */
void bt_board_set_rotation_180(bool rot_180);

/** Read battery voltage/percent if divider wired; returns false when running on USB-only. */
bool bt_board_read_battery(bool *on_battery, uint8_t *pct);

#ifdef __cplusplus
}
#endif

#endif /* BT_BOARD_H */
