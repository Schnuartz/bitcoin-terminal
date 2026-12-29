#include "bt_power.h"
#include <stdatomic.h>

static atomic_bool s_activity_pending = false;

void bt_power_note_activity(void)
{
    atomic_store(&s_activity_pending, true);
}

bool bt_power_consume_activity(void)
{
    return atomic_exchange(&s_activity_pending, false);
}

void bt_power_init(bt_power_mgr_t *pm, uint32_t now_sec)
{
    if (!pm) return;
    pm->state = BT_POWER_ACTIVE;
    pm->last_activity_sec = now_sec;
}

void bt_power_touch(bt_power_mgr_t *pm, uint32_t now_sec)
{
    if (!pm) return;
    pm->state = BT_POWER_ACTIVE;
    pm->last_activity_sec = now_sec;
}

bt_power_state_t bt_power_tick(bt_power_mgr_t *pm, const bt_settings_t *cfg,
                               bool on_battery, uint32_t now_sec)
{
    if (!pm || !cfg) return BT_POWER_ACTIVE;
    if (!cfg->battery_mode || !on_battery) {
        pm->state = BT_POWER_ACTIVE;
        return pm->state;
    }
    uint32_t idle = (now_sec >= pm->last_activity_sec) ? (now_sec - pm->last_activity_sec) : 0;
    if (cfg->auto_sleep_sec > 0 && idle >= cfg->auto_sleep_sec) {
        pm->state = BT_POWER_SLEEP;
    } else if (cfg->auto_dim_sec > 0 && idle >= cfg->auto_dim_sec) {
        pm->state = BT_POWER_DIMMED;
    } else {
        pm->state = BT_POWER_ACTIVE;
    }
    return pm->state;
}

uint32_t bt_power_poll_interval(const bt_settings_t *cfg, bool on_battery, uint32_t base_sec)
{
    if (!cfg || !cfg->battery_mode || !on_battery) return base_sec;
    uint32_t mul = (cfg->polling_multiplier < 1) ? 1 : cfg->polling_multiplier;
    return base_sec * mul;
}
