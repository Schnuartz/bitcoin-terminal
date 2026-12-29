#ifndef BT_WIFI_H
#define BT_WIFI_H

#include "bt_types.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize ESP32-C6 Wi-Fi 6 subsystem (STA-only by default; SoftAP is never started automatically). */
bool bt_wifi_init(void);

/** Connect to a specific STA network. */
bool bt_wifi_connect(const char *ssid, const char *password);

/** Start WPA2 SoftAP provisioning network (`Bitcoin-Terminal-Setup`) strictly on manual demand. */
bool bt_wifi_start_ap(void);

/** Stop manual SoftAP and return cleanly to STA-only mode. */
bool bt_wifi_stop_ap(void);

/** Queue non-blocking manual SoftAP toggle (processed by bt_net_service). */
void bt_wifi_request_ap(bool enable);

/** Perform blocking Wi-Fi scan into `out_aps` (deduped, sorted strongest RSSI first). */
int bt_wifi_scan(bt_wifi_ap_t *out_aps, int max_aps);

/** Queue non-blocking async Wi-Fi scan (processed by bt_net_service, results in bt_state.sys.scan_aps). */
void bt_wifi_request_scan(void);

/** Queue non-blocking delayed Wi-Fi connect (allows HTTP response to finish cleanly first). */
void bt_wifi_request_connect(const char *ssid, const char *password, uint32_t delay_ms);

/** Service pending async Wi-Fi actions (scan, connect, AP fallback). Call from bt_net_service only. */
void bt_wifi_service_pending(void);

/** Check current STA connection state. */
bool bt_wifi_is_connected(void);

/** Check if SoftAP mode is active. */
bool bt_wifi_is_ap_mode(void);

/** Self-healing reconnect watchdog tick (skips when AP mode or scanning). */
void bt_wifi_watchdog_tick(void);

/** Verify DNS/Internet reachability; auto-heals dead DHCP DNS (1.1.1.1/8.8.8.8) or dead non-.1 gateway. */
bool bt_wifi_ensure_internet(void);

#ifdef __cplusplus
}
#endif

#endif /* BT_WIFI_H */
