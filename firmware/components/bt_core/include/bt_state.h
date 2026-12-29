#ifndef BT_STATE_H
#define BT_STATE_H

#include "bt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*bt_event_cb_t)(const bt_event_t *evt, void *user_ctx);

/** Initialize global thread-safe state store & event bus. */
void bt_state_init(void);

/** Thread-safe snapshot copy of the current app state. */
void bt_state_get(bt_state_t *out);

/** Thread-safe snapshot copy of current settings. */
void bt_state_get_settings(bt_settings_t *out);

/** Update settings, validate, notify observers. Optionally persist to NVS. */
void bt_state_set_settings(const bt_settings_t *cfg, bool persist);

/** Lock state for atomic multi-field updates (caller must call bt_state_unlock). */
bt_state_t *bt_state_lock(void);
void bt_state_unlock(bool notify_updated);

/** Subscribe to app events. Returns subscription slot (>=0) or -1 if full. */
int bt_state_subscribe(bt_event_cb_t cb, void *user_ctx);

/** Unsubscribe by slot ID. */
void bt_state_unsubscribe(int slot);

/** Broadcast an event to all subscribers. */
void bt_state_emit(const bt_event_t *evt);

/** Flush pending debounced settings save to NVS (safe to call from supervisor_task). */
bool bt_state_nvs_flush_if_due(uint32_t now_ms, bool force);

/** Populate honest initial state for real ESP32 hardware (no fake IP or fake miners). */
void bt_state_load_initial_hw(bt_state_t *st, const bt_settings_t *cfg);

/** Populate realistic demo snapshot data (used for host rendering & offline preview). */
void bt_state_load_demo_data(bt_state_t *st, const bt_settings_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* BT_STATE_H */
