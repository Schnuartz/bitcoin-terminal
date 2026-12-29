#ifndef BT_NET_SERVICE_H
#define BT_NET_SERVICE_H

#include "bt_types.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Start background FreeRTOS polling, express chart/price task & watchdog. */
bool bt_net_service_start(void);

/**
 * Instant chart selector (< 0.2 ms):
 * - Checks PSRAM multi-resolution chart cache & slices/anchors live spot price immediately.
 * - If hit: fills instant_out and returns true (triggering async refresh only if TTL expired).
 * - If cold miss: wakes dedicated bt_chart_task (< 1 ms) and returns false.
 */
bool bt_net_service_select_chart(bt_timeframe_t tf, bt_currency_t cur, bt_chart_data_t *instant_out);

/** Trigger immediate refresh of chart for a new timeframe. */
void bt_net_service_request_chart(bt_timeframe_t tf);

/** Trigger immediate OTA check. */
void bt_net_service_request_ota(void);

/** Trigger immediate full refresh. */
void bt_net_service_request_refresh(void);

#ifdef __cplusplus
}
#endif

#endif /* BT_NET_SERVICE_H */
