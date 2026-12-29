#ifndef BT_WIFI_QR_H
#define BT_WIFI_QR_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Parse a standard Wi-Fi QR code payload:
 *   WIFI:T:WPA;S:MyNetwork;P:MyPassword;H:false;;
 *
 * Handles:
 *   - Case-insensitive "WIFI:" prefix
 *   - Arbitrary field ordering (T, S, P, H)
 *   - Escaped chars: \;  \:  \\  \,
 *   - Open networks (T:nopass or omitted P:)
 *   - Strict bounds: SSID 1..32 bytes, password 0..63 bytes
 */
bool bt_parse_wifi_qr(const char *payload,
                      char *ssid, size_t ssid_len,
                      char *pass, size_t pass_len,
                      bool *hidden);

#ifdef __cplusplus
}
#endif

#endif /* BT_WIFI_QR_H */
