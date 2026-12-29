#ifndef BT_WEBUI_API_H
#define BT_WEBUI_API_H

#include "bt_types.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Serialize `bt_settings_t` to malloc'd JSON string (caller must free()). Never exposes wifi_pass plaintext. */
char *bt_webui_config_to_json(const bt_settings_t *cfg);

/** Apply partial JSON update onto `cfg` and validate. Returns true if valid JSON. */
bool bt_webui_config_apply_json(bt_settings_t *cfg, const char *json);

/** Serialize live `bt_state_t` snapshot to malloc'd JSON string (caller must free()). */
char *bt_webui_status_to_json(const bt_state_t *st, const bt_settings_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* BT_WEBUI_API_H */
