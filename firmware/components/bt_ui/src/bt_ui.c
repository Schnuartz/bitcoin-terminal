#include "bt_ui.h"
#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_state.h"
#include <stdlib.h>

static lv_obj_t *s_screens[BT_PAGE_COUNT] = { 0 };
static bt_page_id_t s_cur_page = BT_PAGE_PRICE;
static bool s_inited = false;
static bt_state_t *s_refresh_st = NULL;
static bt_settings_t *s_refresh_cfg = NULL;

void bt_ui_init(void)
{
    if (s_inited) return;
    s_inited = true;

    s_screens[BT_PAGE_PRICE]   = bt_scr_price_create();
    s_screens[BT_PAGE_CHART]   = bt_scr_chart_create();
    s_screens[BT_PAGE_MEMPOOL] = bt_scr_mempool_create();
    s_screens[BT_PAGE_MINING]  = bt_scr_mining_create();
    s_screens[BT_PAGE_MARKET]  = bt_scr_market_create();
    s_screens[BT_PAGE_BITAXE]  = bt_scr_bitaxe_create();
    s_screens[BT_PAGE_CALC]    = bt_scr_calc_create();
    s_screens[BT_PAGE_CLOCK]     = bt_scr_clock_create();
    s_screens[BT_PAGE_CONFIG]    = bt_scr_config_create();
    s_screens[BT_PAGE_SLIDESHOW] = bt_scr_slideshow_create();

    bt_ui_nav_init(lv_layer_top());

    s_cur_page = BT_PAGE_PRICE;
    lv_screen_load(s_screens[BT_PAGE_PRICE]);
    bt_ui_refresh();
}

void bt_ui_show_page(bt_page_id_t page)
{
    if (!s_inited || page >= BT_PAGE_COUNT || !s_screens[page]) return;
    bt_page_id_t prev = s_cur_page;
    bool changed = (page != prev);
    if (changed && prev == BT_PAGE_SLIDESHOW) {
        bt_scr_slideshow_on_leave();
    }
    s_cur_page = page;
    lv_screen_load(s_screens[page]);
    if (changed && page == BT_PAGE_SLIDESHOW) {
        bt_scr_slideshow_on_enter();
    }
    bt_ui_refresh();
    if (changed) {
        if (page == BT_PAGE_CHART) bt_scr_chart_on_enter();
        else if (page == BT_PAGE_MINING) bt_scr_mining_on_enter();
        else if (page == BT_PAGE_MARKET) bt_scr_market_on_enter();
    }
}

bt_page_id_t bt_ui_current_page(void)
{
    return s_cur_page;
}

void bt_ui_toggle_menu(bool show)
{
    bt_ui_nav_show_menu(show);
}

void bt_ui_set_price_split(bool split)
{
    bt_scr_price_set_split(split);
}

void bt_ui_set_block_classic(bool classic)
{
    bt_scr_mempool_set_classic(classic);
}

void bt_ui_set_clock_world(bool world)
{
    bt_scr_clock_set_world(world);
}

void bt_ui_open_world_map(int city_slot, bool open)
{
    bt_scr_clock_open_map(city_slot, open);
}

void bt_ui_open_wifi_setup(bool open)
{
    bt_scr_config_open_wifi_setup(open);
}

void bt_ui_handle_pinch(float scale_ratio)
{
    if (s_cur_page == BT_PAGE_MEMPOOL) {
        bt_scr_mempool_zoom(scale_ratio);
    }
}

void bt_ui_refresh(void)
{
    if (!s_inited) return;
    if (!s_refresh_st) s_refresh_st = calloc(1, sizeof(*s_refresh_st));
    if (!s_refresh_cfg) s_refresh_cfg = calloc(1, sizeof(*s_refresh_cfg));
    if (!s_refresh_st || !s_refresh_cfg) return;

    bt_state_get(s_refresh_st);
    bt_state_get_settings(s_refresh_cfg);

    bt_ui_nav_refresh(s_refresh_st, s_refresh_cfg);
    switch (s_cur_page) {
        case BT_PAGE_PRICE:   bt_scr_price_refresh(s_refresh_st, s_refresh_cfg);   break;
        case BT_PAGE_CHART:   bt_scr_chart_refresh(s_refresh_st, s_refresh_cfg);   break;
        case BT_PAGE_MEMPOOL: bt_scr_mempool_refresh(s_refresh_st, s_refresh_cfg); break;
        case BT_PAGE_MINING:  bt_scr_mining_refresh(s_refresh_st, s_refresh_cfg);  break;
        case BT_PAGE_MARKET:  bt_scr_market_refresh(s_refresh_st, s_refresh_cfg);  break;
        case BT_PAGE_BITAXE:  bt_scr_bitaxe_refresh(s_refresh_st, s_refresh_cfg);  break;
        case BT_PAGE_CALC:    bt_scr_calc_refresh(s_refresh_st, s_refresh_cfg);    break;
        case BT_PAGE_CLOCK:     bt_scr_clock_refresh(s_refresh_st, s_refresh_cfg);     break;
        case BT_PAGE_CONFIG:    bt_scr_config_refresh(s_refresh_st, s_refresh_cfg);    break;
        case BT_PAGE_SLIDESHOW: bt_scr_slideshow_refresh(s_refresh_st, s_refresh_cfg); break;
        default: break;
    }
}
