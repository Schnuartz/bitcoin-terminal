#include "bt_board.h"
#include "bt_format.h"
#include "bt_state.h"
#include "bt_power.h"
#include "bt_camera.h"
#include "bt_ui.h"
#include "esp_log.h"
#include "driver/ledc.h"
#include "lcd43.h"
#include "esp_lv_adapter.h"
#include <math.h>
#include <stdatomic.h>

static const char *TAG = "bt_board";
static const char *TTAG = "bt_touch";

static lv_display_t *s_disp = NULL;
static periph_ledc_handle_t *s_bl_handle = NULL;
static uint32_t s_bl_max_duty = 1023;
static bool s_bl_invert = true;
static bool s_rot_180 = false;

static bool s_was_pressed = false;
static bool s_swallow_wake = false;
static float s_pinch_prev_dist = 0.0f;
static atomic_bool s_sleeping = false;
static atomic_int s_pending_pinch_x1000 = 0;
static atomic_bool s_pinch_async_queued = false;

static void deferred_pinch_cb(void *arg)
{
    (void)arg;
    int rx = atomic_exchange(&s_pending_pinch_x1000, 0);
    atomic_store(&s_pinch_async_queued, false);
    if (rx > 0) {
        bt_ui_handle_pinch((float)rx / 1000.0f);
    }
}

static esp_err_t bt_custom_touch_read(esp_lcd_touch_handle_t tp,
                                      esp_lcd_touch_point_data_t *points,
                                      uint8_t *count,
                                      uint8_t max_count,
                                      void *user_ctx)
{
    (void)user_ctx;
    if (!tp || !points || !count || max_count == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t rerr = esp_lcd_touch_read_data(tp);
    if (rerr != ESP_OK) {
        *count = 0;
        return rerr;
    }

    esp_lcd_touch_point_data_t raw[5] = { 0 };
    uint8_t cap = (max_count > 5) ? 5 : max_count;
    uint8_t cnt = 0;
    esp_err_t err = esp_lcd_touch_get_data(tp, raw, &cnt, cap);
    if (err != ESP_OK) {
        *count = 0;
        return err;
    }
    if (cnt > max_count) cnt = max_count;

    for (uint8_t i = 0; i < cnt; i++) {
        uint16_t lx = 0, ly = 0;
        bt_touch_map_coords(raw[i].x, raw[i].y, s_rot_180, &lx, &ly);
        points[i] = raw[i];
        points[i].x = lx;
        points[i].y = ly;
    }

    /* Power-save activity & wake tap suppression (C4) */
    if (cnt > 0 && !s_was_pressed) {
        s_was_pressed = true;
        bt_power_note_activity();
        if (atomic_load(&s_sleeping)) {
            s_swallow_wake = true;
            ESP_LOGI(TTAG, "WAKE tap swallowed");
        } else {
            ESP_LOGI(TTAG, "PRESS (%u,%u) raw=(%u,%u) cnt=%u rot180=%d",
                     (unsigned)points[0].x, (unsigned)points[0].y,
                     (unsigned)raw[0].x, (unsigned)raw[0].y,
                     (unsigned)cnt, (int)s_rot_180);
        }
    } else if (cnt == 0 && s_was_pressed) {
        s_was_pressed = false;
        s_swallow_wake = false;
        s_pinch_prev_dist = 0.0f;
        ESP_LOGI(TTAG, "RELEASE");
    }

    if (s_swallow_wake) {
        *count = 0;
        return ESP_OK;
    }

    /* Deferred 2-finger pinch-to-zoom (H7: never mutate LVGL tree inside indev_read_cb!) */
    if (cnt >= 2) {
        float dx = (float)points[1].x - (float)points[0].x;
        float dy = (float)points[1].y - (float)points[0].y;
        float dist = sqrtf(dx * dx + dy * dy);
        if (s_pinch_prev_dist > 30.0f && dist > 30.0f) {
            float ratio = dist / s_pinch_prev_dist;
            if (ratio > 1.06f || ratio < 0.94f) {
                atomic_store(&s_pending_pinch_x1000, (int)(ratio * 1000.0f));
                if (!atomic_exchange(&s_pinch_async_queued, true)) {
                    lv_async_call(deferred_pinch_cb, NULL);
                }
                s_pinch_prev_dist = dist;
            }
        } else {
            s_pinch_prev_dist = dist;
        }
        *count = 0; /* suppress accidental single-pointer click during pinch */
        return ESP_OK;
    }
    s_pinch_prev_dist = 0.0f;

    *count = cnt;
    return ESP_OK;
}

bool bt_board_display_init(bool rotate_180)
{
    s_rot_180 = rotate_180;
    ESP_LOGI(TAG, "Initializing ST7701 4.3\" MIPI-DSI 800x480 landscape (rot180=%d) + rotated GT911 touch",
             (int)rotate_180);

    esp_lv_adapter_config_t adapter = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter.task_stack_size = 16384;
    adapter.stack_in_psram = true;
    esp_lcd_panel_handle_t panel = NULL;
    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_touch_handle_t touch = NULL;

    if (esp_lv_adapter_init(&adapter) != ESP_OK) {
        ESP_LOGE(TAG, "esp_lv_adapter_init failed");
        return false;
    }
    if (lcd43_panel_init(&panel, &io) != ESP_OK) {
        ESP_LOGE(TAG, "lcd43_panel_init failed");
        return false;
    }

    esp_lv_adapter_display_config_t cfg = { 0 };
    cfg.panel = panel;
    cfg.panel_io = io;
    cfg.profile.interface = ESP_LV_ADAPTER_PANEL_IF_MIPI_DSI;
    cfg.profile.rotation = rotate_180 ? ESP_LV_ADAPTER_ROTATE_270 : ESP_LV_ADAPTER_ROTATE_90;
    cfg.profile.hor_res = LCD43_WIDTH;
    cfg.profile.ver_res = LCD43_HEIGHT;
    cfg.profile.buffer_height = 24;
    cfg.profile.use_psram = true;
    cfg.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_PARTIAL;

    s_disp = esp_lv_adapter_register_display(&cfg);
    if (!s_disp) {
        ESP_LOGE(TAG, "esp_lv_adapter_register_display failed");
        return false;
    }

    if (lcd43_touch_init(&touch) == ESP_OK) {
        esp_lv_adapter_touch_config_t input = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(s_disp, touch);
        input.scale.x = 1.0f;
        input.scale.y = 1.0f;
        input.callbacks.custom_touch_read = bt_custom_touch_read;
        lv_indev_t *indev = esp_lv_adapter_register_touch(&input);
        if (!indev) {
            ESP_LOGW(TAG, "Failed to register GT911 touch input");
        } else if (bt_board_lvgl_lock(500)) {
            lv_timer_t *t = lv_indev_get_read_timer(indev);
            if (t) lv_timer_set_period(t, 18);
            bt_board_lvgl_unlock();
            ESP_LOGI(TTAG, "GT911 custom rotated touch callback registered (period=18ms, rot180=%d)",
                     (int)rotate_180);
        }
    } else {
        ESP_LOGW(TAG, "GT911 touch init failed — continuing display-only");
    }

    if (esp_lv_adapter_start() != ESP_OK) {
        ESP_LOGE(TAG, "esp_lv_adapter_start failed");
        return false;
    }

    dev_ledc_ctrl_config_t *ctrl = NULL;
    periph_ledc_config_t *lcfg = NULL;
    if (esp_board_manager_get_device_handle(ESP_BOARD_DEVICE_NAME_LCD_BRIGHTNESS, (void **)&s_bl_handle) == ESP_OK &&
        esp_board_manager_get_device_config(ESP_BOARD_DEVICE_NAME_LCD_BRIGHTNESS, (void **)&ctrl) == ESP_OK &&
        esp_board_periph_get_config(ctrl->ledc_name, (void **)&lcfg) == ESP_OK) {
        s_bl_max_duty = (1U << lcfg->duty_resolution) - 1U;
        s_bl_invert = lcfg->output_invert;
        ESP_LOGI(TAG, "Backlight LEDC ready (max_duty=%lu invert=%d)",
                 (unsigned long)s_bl_max_duty, (int)s_bl_invert);
    }

    bt_board_set_brightness(85);

    /* Auto-detect optional MIPI-CSI camera on shared i2c_master bus (zero RAM if absent) */
    void *i2c_bus = NULL;
    if (esp_board_periph_ref_handle(ESP_BOARD_PERIPH_NAME_I2C_MASTER, &i2c_bus) == ESP_OK && i2c_bus) {
        bt_camera_probe(i2c_bus);
    } else {
        bt_camera_probe(NULL);
    }
    return true;
}

bool bt_board_lvgl_lock(int timeout_ms)
{
    return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
}

void bt_board_lvgl_unlock(void)
{
    esp_lv_adapter_unlock();
}

void bt_board_set_brightness(uint8_t pct)
{
    if (pct > 100) pct = 100;
    atomic_store(&s_sleeping, (pct == 0));
    if (!s_bl_handle) {
        if (pct > 0) lcd43_backlight_on();
        return;
    }
    uint32_t duty = ((uint32_t)pct * s_bl_max_duty) / 100U;
    ledc_set_duty(s_bl_handle->speed_mode, s_bl_handle->channel, duty);
    ledc_update_duty(s_bl_handle->speed_mode, s_bl_handle->channel);
}

void bt_board_set_rotation_180(bool rot_180)
{
    if (rot_180 == s_rot_180) return;
    ESP_LOGI(TAG, "Rotation changed (%d -> %d); requesting clean reboot", (int)s_rot_180, (int)rot_180);
    bt_event_t ev = { .type = BT_EVT_REBOOT_REQUESTED };
    bt_state_emit(&ev);
}

bool bt_board_read_battery(bool *on_battery, uint8_t *pct)
{
    if (on_battery) *on_battery = false;
    if (pct) *pct = 255;
    return false;
}
