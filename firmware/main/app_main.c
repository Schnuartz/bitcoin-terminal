#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

#include "bt_board.h"
#include "bt_settings.h"
#include "bt_state.h"
#include "bt_nightmode.h"
#include "bt_power.h"
#include "bt_audio.h"
#include "bt_wifi.h"
#include "bt_api.h"
#include "bt_net_service.h"
#include "bt_webui.h"
#include "bt_media.h"
#include "bt_ui.h"

static const char *TAG = "bitcoin_terminal";
static bt_power_mgr_t s_power_mgr;
static atomic_bool s_ui_dirty = false;
static atomic_bool s_reboot_req = false;

static void log_heap(const char *stage)
{
    ESP_LOGI(TAG, "[HEAP %-8s] internal_dma=%u B (largest=%u B) | psram=%u B",
             stage,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

static void on_app_event(const bt_event_t *evt, void *ctx)
{
    (void)ctx;
    if (!evt) return;
    switch (evt->type) {
        case BT_EVT_STATE_UPDATED:
        case BT_EVT_SETTINGS_CHANGED:
        case BT_EVT_WIFI_CHANGED:
            atomic_store(&s_ui_dirty, true);
            break;
        case BT_EVT_REBOOT_REQUESTED:
            atomic_store(&s_reboot_req, true);
            break;
        default:
            break;
    }
}

static void supervisor_task(void *arg)
{
    (void)arg;
    uint32_t sec = 0;
    uint32_t sub = 0;
    uint32_t last_rot = 0;
    uint8_t last_bl = 255;
    bool last_time_synced = false;
    int last_min = -1;

    bt_settings_t *cfg = heap_caps_calloc(1, sizeof(*cfg), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cfg) cfg = calloc(1, sizeof(*cfg));
    if (!cfg) {
        ESP_LOGE(TAG, "OOM allocating supervisor cfg");
        vTaskDelete(NULL);
        return;
    }

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(50));
        sub++;
        uint32_t now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

        if (atomic_exchange(&s_reboot_req, false)) {
            ESP_LOGW(TAG, "Flushing NVS & rebooting...");
            bt_state_nvs_flush_if_due(now_ms, true);
            vTaskDelay(pdMS_TO_TICKS(250));
            esp_restart();
        }

        /* Fast touch wake handling (C4, <= 50ms latency) */
        if (bt_power_consume_activity()) {
            bt_power_touch(&s_power_mgr, sec);
            bt_state_get_settings(cfg);
            bt_state_t *st = bt_state_lock();
            bool night = st->sys.nightmode_active;
            st->sys.power_state = BT_POWER_ACTIVE;
            bt_state_unlock(false);
            uint8_t target_bl = bt_nightmode_effective_brightness(cfg, night, BT_POWER_ACTIVE);
            if (target_bl != last_bl) {
                last_bl = target_bl;
                bt_board_set_brightness(target_bl);
            }
        }

        /* Express async UI refresh on EVERY 50ms tick (20x faster than 1 Hz!) */
        if (atomic_exchange(&s_ui_dirty, false)) {
            if (bt_board_lvgl_lock(60)) {
                bt_ui_refresh();
                bt_board_lvgl_unlock();
            } else {
                /* Retry on next 50ms tick if LVGL lock was briefly contended */
                atomic_store(&s_ui_dirty, true);
            }
        }

        /* Debounced NVS persistence every 200ms (safe on internal RAM stack of supervisor_task!) */
        if ((sub % 4u) == 0) {
            bt_state_nvs_flush_if_due(now_ms, false);
        }

        if ((sub % 20u) != 0) continue; /* remainder runs at 1 Hz */
        sec++;

        bt_state_get_settings(cfg);

        time_t now = time(NULL);
        bool time_synced = (now > 1700000000LL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        /* NEVER trigger night mode while RTC is still at 1970-01-01 01:00 before NTP sync! */
        bool night = time_synced ? bt_nightmode_is_active(cfg, tmv.tm_hour, tmv.tm_min) : false;

        bool on_bat = false;
        uint8_t bat_pct = 255;
        bt_board_read_battery(&on_bat, &bat_pct);
        bt_power_state_t pwr = bt_power_tick(&s_power_mgr, cfg, on_bat, sec);

        bt_state_t *st = bt_state_lock();
        st->sys.now_epoch = (int64_t)now;
        st->sys.time_synced = time_synced;
        st->sys.nightmode_active = night;
        st->sys.on_battery = on_bat;
        st->sys.battery_pct = bat_pct;
        st->sys.power_state = pwr;
        bt_state_unlock(false);

        if (time_synced != last_time_synced || tmv.tm_min != last_min) {
            last_time_synced = time_synced;
            last_min = tmv.tm_min;
            atomic_store(&s_ui_dirty, true);
        }

        uint8_t target_bl = bt_nightmode_effective_brightness(cfg, night, pwr);
        if (target_bl != last_bl) {
            last_bl = target_bl;
            bt_board_set_brightness(target_bl);
        }

        if (cfg->auto_rotate_sec > 0 && (sec - last_rot) >= cfg->auto_rotate_sec) {
            last_rot = sec;
            if (bt_board_lvgl_lock(100)) {
                bt_page_id_t next = bt_settings_next_page(cfg, bt_ui_current_page(), 1);
                bt_ui_show_page(next);
                bt_board_lvgl_unlock();
            }
        }

        if (atomic_exchange(&s_ui_dirty, false) || (sec % 30 == 0)) {
            if (bt_board_lvgl_lock(100)) {
                bt_ui_refresh();
                bt_board_lvgl_unlock();
            }
        }

        if (sec % 10 == 0) {
            ESP_LOGI(TAG, "[HEARTBEAT] up=%lus scr=%d int_free=%uB psram_free=%uB sup_hwm=%uB",
                     (unsigned long)sec,
                     (int)bt_ui_current_page(),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                     (unsigned)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t)));
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== %s v%s starting ===", BT_PRODUCT_NAME, BT_FW_VERSION);

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    bt_state_init();
    bt_settings_t *cfg = heap_caps_calloc(1, sizeof(*cfg), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cfg) cfg = calloc(1, sizeof(*cfg));
    bt_settings_load(cfg);
    bt_state_set_settings(cfg, false);

    /* H8: Honest initial state on real ESP32 hardware (no fake IP or fake online miners!) */
    {
        bt_state_t *st = bt_state_lock();
        bt_state_load_initial_hw(st, cfg);
        bt_state_unlock(false);
    }
    bt_state_subscribe(on_app_event, NULL);
    bt_power_init(&s_power_mgr, 0);
    log_heap("boot");

    bt_audio_init();
    log_heap("audio");

    /* Non-fatal optional microSD card mount (0 B extra RAM when absent) */
    bt_media_mount();

    ESP_ERROR_CHECK(bt_board_display_init(cfg->rotate_180) ? ESP_OK : ESP_FAIL);
    bt_board_set_brightness(cfg->brightness);
    bt_ui_set_brightness_cb(bt_board_set_brightness);
    bt_ui_set_rotation_cb(bt_board_set_rotation_180);

    if (bt_board_lvgl_lock(2000)) {
        bt_ui_init();
        bt_board_lvgl_unlock();
    }
    log_heap("display");

    bt_wifi_init();
    log_heap("wifi");
    bt_sntp_init(cfg->tz_posix);
    bt_webui_start();
    log_heap("webui");
    bt_net_service_start();

    /* First-boot UX without saved Wi-Fi: open on-device touchscreen Wi-Fi Setup directly (no SoftAP!) */
    if (cfg->wifi_ssid[0] == '\0') {
        if (bt_board_lvgl_lock(2000)) {
            bt_ui_show_page(BT_PAGE_CONFIG);
            bt_ui_open_wifi_setup(true);
            bt_board_lvgl_unlock();
        }
    }
    free(cfg);

    /* H5: Internal RAM stack (6 KB) for supervisor_task so NVS flash writes are always SPI-cache safe! */
    xTaskCreatePinnedToCore(supervisor_task, "bt_sup", 6144, NULL, 2, NULL, 0);
    log_heap("ready");
    ESP_LOGI(TAG, "%s ready!", BT_PRODUCT_NAME);
}
