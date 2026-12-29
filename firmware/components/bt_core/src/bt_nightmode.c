#include "bt_nightmode.h"

bool bt_nightmode_is_active(const bt_settings_t *cfg, int hour, int minute)
{
    if (!cfg || !cfg->nightmode_enabled) return false;
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return false;

    int now_m = hour * 60 + minute;
    int start_m = (int)cfg->night_start_hour * 60 + (int)cfg->night_start_min;
    int end_m = (int)cfg->night_end_hour * 60 + (int)cfg->night_end_min;

    if (start_m == end_m) return false;
    if (start_m < end_m) {
        /* Same-day window, e.g. 13:00 -> 15:00 */
        return (now_m >= start_m && now_m < end_m);
    }
    /* Midnight wrap-around, e.g. 22:30 -> 07:00 */
    return (now_m >= start_m || now_m < end_m);
}

uint8_t bt_nightmode_effective_brightness(const bt_settings_t *cfg, bool night_active, bt_power_state_t pwr)
{
    if (!cfg) return 80;
    if (pwr == BT_POWER_SLEEP) return 0;

    uint8_t base = cfg->brightness;
    if (night_active) {
        if (cfg->night_dim_percent == 0) return 0;
        base = cfg->night_dim_percent;
    }
    if (pwr == BT_POWER_DIMMED) {
        uint8_t dim = (uint8_t)(base / 4);
        return (dim < 5) ? 5 : dim;
    }
    return base;
}
