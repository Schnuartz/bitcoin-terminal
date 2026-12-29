#ifndef BT_POWER_H
#define BT_POWER_H

#include "bt_types.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bt_power_state_t state;
    uint32_t last_activity_sec;
} bt_power_mgr_t;

void bt_power_init(bt_power_mgr_t *pm, uint32_t now_sec);

/** Record touch or button activity — immediately wakes back to ACTIVE. */
void bt_power_touch(bt_power_mgr_t *pm, uint32_t now_sec);

/** Thread-safe activity ping callable from touch driver callback. */
void bt_power_note_activity(void);

/** Consume pending activity ping (returns true if activity occurred). */
bool bt_power_consume_activity(void);

/** Update power state machine. On USB power (or battery_mode disabled), always ACTIVE. */
bt_power_state_t bt_power_tick(bt_power_mgr_t *pm, const bt_settings_t *cfg,
                               bool on_battery, uint32_t now_sec);

/** Returns effective network polling interval multiplied on battery save mode. */
uint32_t bt_power_poll_interval(const bt_settings_t *cfg, bool on_battery, uint32_t base_sec);

#ifdef __cplusplus
}
#endif

#endif /* BT_POWER_H */
