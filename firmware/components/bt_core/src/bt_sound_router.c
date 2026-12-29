#include "bt_sound_router.h"

bt_sound_id_t bt_sound_route(const bt_settings_t *cfg, bool nightmode_active, bt_sound_id_t requested)
{
    if (!cfg || requested == BT_SOUND_NONE || requested >= BT_SOUND_COUNT) {
        return BT_SOUND_NONE;
    }
    if (!cfg->sound_master || cfg->sound_volume == 0) {
        return BT_SOUND_NONE;
    }
    if (nightmode_active && cfg->sound_mute_night) {
        return BT_SOUND_NONE;
    }
    switch (requested) {
        case BT_SOUND_NEW_BLOCK:
            return cfg->sound_new_block ? requested : BT_SOUND_NONE;
        case BT_SOUND_PRICE_ALERT_UP:
        case BT_SOUND_PRICE_ALERT_DOWN:
            return cfg->sound_price_alert ? requested : BT_SOUND_NONE;
        case BT_SOUND_BITAXE_WARN:
            return cfg->sound_bitaxe_warn ? requested : BT_SOUND_NONE;
        case BT_SOUND_TOUCH_CLICK:
            return cfg->sound_touch_click ? requested : BT_SOUND_NONE;
        default:
            return BT_SOUND_NONE;
    }
}

const char *bt_sound_name(bt_sound_id_t id)
{
    switch (id) {
        case BT_SOUND_NEW_BLOCK:        return "new_block";
        case BT_SOUND_PRICE_ALERT_UP:   return "price_alert_up";
        case BT_SOUND_PRICE_ALERT_DOWN: return "price_alert_down";
        case BT_SOUND_BITAXE_WARN:      return "bitaxe_warn";
        case BT_SOUND_TOUCH_CLICK:      return "touch_click";
        default:                        return "none";
    }
}
