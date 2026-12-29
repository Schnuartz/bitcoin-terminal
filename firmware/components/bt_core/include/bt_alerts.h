#ifndef BT_ALERTS_H
#define BT_ALERTS_H

#include "bt_types.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BT_ALERT_NONE = 0,
    BT_ALERT_HIGH = 1,
    BT_ALERT_LOW  = 2
} bt_alert_result_t;

typedef struct {
    int64_t last_high_epoch;
    int64_t last_low_epoch;
    bool high_armed;
    bool low_armed;
    double hysteresis_pct; /* e.g. 0.5% to avoid threshold chatter */
} bt_alert_state_t;

void bt_alert_init(bt_alert_state_t *st);

/**
 * Evaluate current price against settings thresholds.
 * Enforces cooldown and hysteresis (re-arms after dropping/rising 0.5% past threshold).
 */
bt_alert_result_t bt_alert_evaluate(bt_alert_state_t *st, const bt_settings_t *cfg,
                                    double price, int64_t now_epoch);

#ifdef __cplusplus
}
#endif

#endif /* BT_ALERTS_H */
