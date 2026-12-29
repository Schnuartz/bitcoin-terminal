#ifndef BT_SOUND_ROUTER_H
#define BT_SOUND_ROUTER_H

#include "bt_types.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Determine if a sound should play under current settings & nightmode state.
 * Returns BT_SOUND_NONE if muted or disabled.
 */
bt_sound_id_t bt_sound_route(const bt_settings_t *cfg, bool nightmode_active, bt_sound_id_t requested);

/** Human-readable name for logs & tests. */
const char *bt_sound_name(bt_sound_id_t id);

#ifdef __cplusplus
}
#endif

#endif /* BT_SOUND_ROUTER_H */
