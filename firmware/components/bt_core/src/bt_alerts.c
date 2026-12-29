#include "bt_alerts.h"

void bt_alert_init(bt_alert_state_t *st)
{
    if (!st) return;
    st->last_high_epoch = 0;
    st->last_low_epoch = 0;
    st->high_armed = true;
    st->low_armed = true;
    st->hysteresis_pct = 0.5;
}

bt_alert_result_t bt_alert_evaluate(bt_alert_state_t *st, const bt_settings_t *cfg,
                                    double price, int64_t now_epoch)
{
    if (!st || !cfg || !cfg->alert_enabled || price <= 0.0) {
        return BT_ALERT_NONE;
    }

    const double h = st->hysteresis_pct / 100.0;
    const int64_t cd = (int64_t)cfg->alert_cooldown_sec;

    if (cfg->alert_high > 0.0) {
        if (!st->high_armed && price < cfg->alert_high * (1.0 - h)) {
            st->high_armed = true;
        }
        if (st->high_armed && price >= cfg->alert_high) {
            if (st->last_high_epoch == 0 || (now_epoch - st->last_high_epoch) >= cd) {
                st->last_high_epoch = now_epoch;
                st->high_armed = false;
                return BT_ALERT_HIGH;
            }
        }
    }

    if (cfg->alert_low > 0.0) {
        if (!st->low_armed && price > cfg->alert_low * (1.0 + h)) {
            st->low_armed = true;
        }
        if (st->low_armed && price <= cfg->alert_low) {
            if (st->last_low_epoch == 0 || (now_epoch - st->last_low_epoch) >= cd) {
                st->last_low_epoch = now_epoch;
                st->low_armed = false;
                return BT_ALERT_LOW;
            }
        }
    }

    return BT_ALERT_NONE;
}
