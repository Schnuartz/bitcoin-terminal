#ifndef BT_SETTINGS_H
#define BT_SETTINGS_H

#include "bt_types.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Fill settings with clean Bitcoin Terminal defaults. */
void bt_settings_defaults(bt_settings_t *cfg);

/** Clamp & sanitize all fields (bounds, page_order permutation, URLs). */
void bt_settings_validate(bt_settings_t *cfg);

/** Load settings from NVS (on ESP32) or in-memory store (on host). Falls back to defaults. */
bool bt_settings_load(bt_settings_t *cfg);

/** Persist settings to NVS (on ESP32) or in-memory store (on host). */
bool bt_settings_save(const bt_settings_t *cfg);

/** Reset persisted settings to defaults. */
bool bt_settings_reset(bt_settings_t *cfg);

/** Helper: is a given page visible in auto-rotation / navigation? */
bool bt_settings_is_page_visible(const bt_settings_t *cfg, bt_page_id_t page);

/** Helper: toggle visibility of a page (never allows hiding all pages or CONFIG). */
bool bt_settings_toggle_page_visible(bt_settings_t *cfg, bt_page_id_t page);

/** Helper: find next/previous visible page in custom page_order. */
bt_page_id_t bt_settings_next_page(const bt_settings_t *cfg, bt_page_id_t current, int dir);

/** Helper: currency ISO code ("EUR", "USD", "CHF"). */
const char *bt_currency_code(bt_currency_t cur);

/** Helper: currency symbol ("€", "$", "CHF"). */
const char *bt_currency_symbol(bt_currency_t cur);

/** Helper: parse currency string (case-insensitive). Returns BT_CUR_EUR if unknown. */
bt_currency_t bt_currency_parse(const char *str);

/** Helper: timeframe label ("24H", "3D", "5D", "1W", "1M", "1Y", "Live"). */
const char *bt_timeframe_label(bt_timeframe_t tf);

/** Validate HTTP/HTTPS URL (no whitespace/CRLF/control chars, valid scheme & host). */
bool bt_validate_url(const char *url);

/** Validate LAN IPv4 or hostname with optional :port (no scheme/path/whitespace/CRLF). */
bool bt_validate_host(const char *host);

/** Compute deterministic 8-char alphanumeric WPA2 SoftAP passphrase from 6-byte MAC. */
void bt_softap_derive_pass(const uint8_t mac[6], char *out, size_t out_len);

/** Compute CRC32 checksum (used by versioned NVS wrapper). */
uint32_t bt_crc32(const void *data, size_t len);

/** Migrate a raw NVS v3 settings blob (magic+version=3+crc+bt_settings_v3_t) into v4 `out`. */
bool bt_settings_migrate_v3_blob(const void *blob, size_t blob_len, bt_settings_t *out);

/** Build a frozen v3 settings blob (helper for unit testing v3 -> v4 migration). */
size_t bt_settings_test_make_v3_blob(const bt_settings_t *src, void *out_buf, size_t out_cap);

/** Helper: parse timeframe string. */
bt_timeframe_t bt_timeframe_parse(const char *str);

#ifdef __cplusplus
}
#endif

#endif /* BT_SETTINGS_H */
