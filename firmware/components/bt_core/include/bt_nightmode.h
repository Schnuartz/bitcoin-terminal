#ifndef BT_NIGHTMODE_H
#define BT_NIGHTMODE_H

#include "bt_types.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Evaluate whether nightmode is active for the given local hour/minute.
 * Properly handles midnight wrap-around (e.g., 22:00 -> 07:00),
 * same-day windows (e.g., 13:00 -> 15:00), and equal start/end (inactive).
 */
bool bt_nightmode_is_active(const bt_settings_t *cfg, int hour, int minute);

/**
 * Compute effective display brightness (0..100) considering nightmode and power state.
 */
uint8_t bt_nightmode_effective_brightness(const bt_settings_t *cfg, bool night_active, bt_power_state_t pwr);

#ifdef __cplusplus
}
#endif

#endif /* BT_NIGHTMODE_H */
