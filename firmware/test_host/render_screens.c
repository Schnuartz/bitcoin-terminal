#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <png.h>
#include <sys/stat.h>

#include "lvgl.h"
#include "bt_state.h"
#include "bt_chart_cache.h"
#include "bt_settings.h"
#include "bt_ui.h"
#include "bt_ui_screens.h"
#include "bt_camera.h"
#include "bt_media.h"

extern void bt_scr_config_test_get_wifi_widgets(lv_obj_t **out_ssid, lv_obj_t **out_pass, lv_obj_t **out_kb);

#define FB_W 800
#define FB_H 480

static uint16_t s_fb[FB_W * FB_H];
static uint32_t s_tick_ms = 0;

static uint32_t tick_cb(void) { return s_tick_ms; }

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    const uint16_t *src = (const uint16_t *)px_map;
    int w = area->x2 - area->x1 + 1;
    for (int y = area->y1; y <= area->y2; y++) {
        if (y < 0 || y >= FB_H) { src += w; continue; }
        for (int x = area->x1; x <= area->x2; x++) {
            if (x >= 0 && x < FB_W) s_fb[y * FB_W + x] = *src;
            src++;
        }
    }
    lv_display_flush_ready(disp);
}

static int save_png(const char *path)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png_create_info_struct(png);
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        fclose(fp);
        return -1;
    }
    png_init_io(png, fp);
    png_set_IHDR(png, info, FB_W, FB_H, 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    uint8_t row[FB_W * 3];
    for (int y = 0; y < FB_H; y++) {
        for (int x = 0; x < FB_W; x++) {
            uint16_t c = s_fb[y * FB_W + x];
            uint8_t r = (uint8_t)(((c >> 11) & 0x1F) * 255 / 31);
            uint8_t g = (uint8_t)(((c >> 5)  & 0x3F) * 255 / 63);
            uint8_t b = (uint8_t)((c & 0x1F) * 255 / 31);
            row[x * 3 + 0] = r;
            row[x * 3 + 1] = g;
            row[x * 3 + 2] = b;
        }
        png_write_row(png, row);
    }
    png_write_end(png, NULL);
    png_destroy_write_struct(&png, &info);
    fclose(fp);
    return 0;
}

static void render_and_save(const char *out_dir, const char *name)
{
    /* Advance 800ms so smooth ease-out chart/donut/gauge animations settle cleanly at 100% */
    for (int i = 0; i < 32; i++) {
        s_tick_ms += 25;
        lv_timer_handler();
    }
    lv_refr_now(NULL);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", out_dir, name);
    if (save_png(path) == 0) {
        printf("[PNG] %s (%dx%d)\n", path, FB_W, FB_H);
    } else {
        fprintf(stderr, "[ERR] failed writing %s\n", path);
    }
}

int main(int argc, char **argv)
{
    const char *out_dir = (argc > 1) ? argv[1] : "screenshots";
    mkdir(out_dir, 0755);

    bt_state_init();
    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    bt_state_set_settings(&cfg, false);
    bt_state_t *st = bt_state_lock();
    bt_state_load_demo_data(st, &cfg);
    bt_state_unlock(false);

    lv_init();
    lv_tick_set_cb(tick_cb);

    lv_display_t *disp = lv_display_create(FB_W, FB_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    static uint8_t draw_buf[FB_W * FB_H * 2];
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(disp, flush_cb);

    bt_ui_init();

    /* 01 Price + Split */
    bt_ui_show_page(BT_PAGE_PRICE);
    bt_ui_set_price_split(false);
    bt_ui_refresh();
    render_and_save(out_dir, "01_price.png");

    bt_ui_set_price_split(true);
    bt_ui_refresh();
    render_and_save(out_dir, "01b_price_split.png");
    bt_ui_set_price_split(false);

    /* 02 Chart (24H + instant 3D switch + rapid mid-flight morph test + cold loading wave) */
    bt_ui_show_page(BT_PAGE_CHART);
    render_and_save(out_dir, "02_chart.png");
    if (bt_scr_chart_is_loading() || bt_scr_chart_displayed_tf() != BT_TF_24H) {
        fprintf(stderr, "[FAIL] Chart 24H state mismatch!\n");
        return 10;
    }

    /* Rapid mid-flight timeframe switching test (interrupting morphs every 50ms) */
    {
        const bt_timeframe_t taps[8] = {
            BT_TF_5D, BT_TF_3D, BT_TF_24H, BT_TF_1W, BT_TF_1M, BT_TF_1Y, BT_TF_LIVE, BT_TF_3D
        };
        for (int k = 0; k < 8; k++) {
            bt_scr_chart_select_tf(taps[k]);
            if (bt_scr_chart_is_loading() || bt_scr_chart_displayed_tf() != taps[k]) {
                fprintf(stderr, "[FAIL] Rapid chart switch stale on step %d (tf=%d)\n", k, (int)taps[k]);
                return 11;
            }
            for (int f = 0; f < 3; f++) {
                s_tick_ms += 17;
                lv_timer_handler();
            }
        }
        render_and_save(out_dir, "02b_chart_3d.png");
        printf("[CHECK] Chart rapid 8-tap mid-flight morph + 3D switch verified!\n");
    }

    /* Cold cache miss -> clean loading wave (ZERO stale old curve/delta) -> clean arrival morph */
    {
        bt_chart_cache_clear_all();
        bt_scr_chart_select_tf(BT_TF_1Y);
        if (!bt_scr_chart_is_loading() || bt_scr_chart_displayed_tf() != (bt_timeframe_t)255) {
            fprintf(stderr, "[FAIL] Cold cache miss did not enter clean loading state!\n");
            return 12;
        }
        /* Advance 260ms so traveling amber sine wave is crisp mid-motion */
        for (int i = 0; i < 16; i++) {
            s_tick_ms += 16;
            lv_timer_handler();
        }
        lv_refr_now(NULL);
        char lpath[512];
        snprintf(lpath, sizeof(lpath), "%s/02c_chart_loading.png", out_dir);
        if (save_png(lpath) == 0) {
            printf("[PNG] %s (%dx%d)\n", lpath, FB_W, FB_H);
        } else {
            fprintf(stderr, "[ERR] failed writing %s\n", lpath);
            return 13;
        }

        /* Simulate bt_chart_task delivering 1Y bundle & verify seamless exit from loading wave */
        bt_chart_cache_populate_demo(BT_CUR_EUR, 89420.0, 1798459200LL);
        bt_chart_cache_populate_demo(BT_CUR_USD, 96850.0, 1798459200LL);
        bt_chart_cache_populate_demo(BT_CUR_CHF, 83910.0, 1798459200LL);
        bt_ui_refresh();
        if (bt_scr_chart_is_loading() || bt_scr_chart_displayed_tf() != BT_TF_1Y) {
            fprintf(stderr, "[FAIL] Chart did not transition out of loading wave upon 1Y data arrival!\n");
            return 14;
        }
        /* Let wave->1Y morph settle and restore 24H */
        for (int i = 0; i < 24; i++) { s_tick_ms += 20; lv_timer_handler(); }
        bt_scr_chart_select_tf(BT_TF_24H);
        printf("[CHECK] Chart cold loading wave -> 1Y morph transition verified!\n");
    }

    /* 03 Block Classic + Mempool Live */
    bt_ui_show_page(BT_PAGE_MEMPOOL);
    bt_ui_set_block_classic(true);
    bt_ui_refresh();
    render_and_save(out_dir, "03a_block_classic.png");

    bt_ui_set_block_classic(false);
    bt_ui_refresh();
    render_and_save(out_dir, "03b_mempool_strip.png");

    /* 04 Mining */
    bt_ui_show_page(BT_PAGE_MINING);
    render_and_save(out_dir, "04_mining.png");

    /* 05 Market */
    bt_ui_show_page(BT_PAGE_MARKET);
    render_and_save(out_dir, "05_market.png");

    /* 06 Bitaxe (2 active miners from demo data) */
    bt_ui_show_page(BT_PAGE_BITAXE);
    render_and_save(out_dir, "06_bitaxe.png");

    /* 07 Calculator */
    bt_ui_show_page(BT_PAGE_CALC);
    render_and_save(out_dir, "07_calculator.png");

    /* 08 Clock + World Clock + World Map */
    bt_ui_show_page(BT_PAGE_CLOCK);
    bt_ui_set_clock_world(false);
    bt_ui_open_world_map(0, false);
    bt_ui_refresh();
    render_and_save(out_dir, "08a_clock.png");

    bt_ui_set_clock_world(true);
    bt_ui_refresh();
    render_and_save(out_dir, "08b_world_clock.png");

    bt_ui_open_world_map(2, true);
    render_and_save(out_dir, "08c_world_map.png");
    bt_ui_open_world_map(2, false);

    /* 09a Menu + 09b Config */
    bt_ui_show_page(BT_PAGE_PRICE);
    bt_ui_toggle_menu(true);
    bt_ui_refresh();
    render_and_save(out_dir, "09a_menu.png");

    bt_ui_toggle_menu(false);
    bt_ui_show_page(BT_PAGE_CONFIG);
    render_and_save(out_dir, "09b_config.png");

    /* 09c On-Device Wi-Fi Setup Modal + automated keyboard geometry & Password focus verification */
    {
        bt_camera_set_detected_for_test(true);
        bt_state_t *st2 = bt_state_lock();
        st2->sys.wifi_connected = false;
        st2->sys.ap_mode = false;
        st2->sys.ip_addr[0] = '\0';
        st2->sys.scan_state = BT_WIFI_SCAN_DONE;
        st2->sys.scan_count = 3;
        snprintf(st2->sys.scan_aps[0].ssid, 33, "HomeFiber_5G");
        st2->sys.scan_aps[0].rssi = -48; st2->sys.scan_aps[0].secure = true;
        snprintf(st2->sys.scan_aps[1].ssid, 33, "SatoshiLAN");
        st2->sys.scan_aps[1].rssi = -62; st2->sys.scan_aps[1].secure = true;
        snprintf(st2->sys.scan_aps[2].ssid, 33, "GuestWiFi");
        st2->sys.scan_aps[2].rssi = -74; st2->sys.scan_aps[2].secure = false;
        bt_state_unlock(false);

        /* First capture offline Config page (verify zero 192.168.4.1 / SoftAP text when AP is off) */
        bt_ui_refresh();
        render_and_save(out_dir, "09d_config_offline.png");

        /* Open Wi-Fi Setup modal, restore scan list (since open triggers scan stub), click Password field */
        bt_ui_open_wifi_setup(true);
        st2 = bt_state_lock();
        st2->sys.scan_state = BT_WIFI_SCAN_DONE;
        st2->sys.scan_count = 3;
        bt_state_unlock(false);
        bt_ui_refresh();

        lv_obj_t *ssid_ta = NULL, *pass_ta = NULL, *kb = NULL;
        bt_scr_config_test_get_wifi_widgets(&ssid_ta, &pass_ta, &kb);
        if (!ssid_ta || !pass_ta || !kb) {
            fprintf(stderr, "[FAIL] Wi-Fi setup widgets missing!\n");
            return 2;
        }
        lv_textarea_set_text(ssid_ta, "HomeFiber_5G");
        /* Simulate hiding keyboard via CANCEL, then tapping Password field! */
        lv_obj_send_event(kb, LV_EVENT_CANCEL, NULL);
        if (!lv_obj_has_flag(kb, LV_OBJ_FLAG_HIDDEN)) {
            fprintf(stderr, "[FAIL] Keyboard did not hide on CANCEL\n");
            return 3;
        }
        lv_obj_send_event(pass_ta, LV_EVENT_PRESSED, NULL);
        lv_obj_send_event(pass_ta, LV_EVENT_CLICKED, NULL);
        lv_obj_update_layout(kb);

        if (lv_obj_has_flag(kb, LV_OBJ_FLAG_HIDDEN)) {
            fprintf(stderr, "[FAIL] Keyboard stayed HIDDEN after tapping Password field!\n");
            return 4;
        }
        if (lv_keyboard_get_textarea(kb) != pass_ta) {
            fprintf(stderr, "[FAIL] Keyboard not bound to Password textarea!\n");
            return 5;
        }
        lv_area_t a;
        lv_obj_get_coords(kb, &a);
        printf("[CHECK] Wi-Fi Keyboard coords: x=%d..%d y=%d..%d (w=%d h=%d)\n",
               (int)a.x1, (int)a.x2, (int)a.y1, (int)a.y2,
               (int)(a.x2 - a.x1 + 1), (int)(a.y2 - a.y1 + 1));
        if (a.x1 < 0 || a.x2 >= FB_W || a.y1 < 220 || a.y2 >= FB_H || (a.y2 - a.y1) < 200) {
            fprintf(stderr, "[FAIL] Keyboard rendered OFF-SCREEN or wrong size!\n");
            return 6;
        }
        /* Verify typing into bound textarea works */
        lv_textarea_add_text(lv_keyboard_get_textarea(kb), "satoshi21");
        if (strcmp(lv_textarea_get_text(pass_ta), "satoshi21") != 0) {
            fprintf(stderr, "[FAIL] Password textarea did not receive typed text!\n");
            return 7;
        }
        render_and_save(out_dir, "09c_wifi_setup.png");
        bt_ui_open_wifi_setup(false);
        bt_camera_set_detected_for_test(false);
    }

    /* 10a Slideshow Empty (no SD card) + 10b Slideshow Active (decoded test PNG + HUD) */
    bt_media_unmount();
    bt_ui_show_page(BT_PAGE_SLIDESHOW);
    bt_ui_refresh();
    render_and_save(out_dir, "10a_slideshow_empty.png");

    {
        mkdir("/tmp/bt_test_sd", 0755);
        const char *demo_bmp = "/tmp/bt_test_sd/bitcoin_horizon.bmp";
        FILE *fp = fopen(demo_bmp, "wb");
        if (fp) {
            int w = 640, h = 360;
            uint32_t row_sz = (uint32_t)(w * 3);
            uint32_t fsz = 54u + row_sz * (uint32_t)h;
            uint8_t hdr[54] = { 0 };
            hdr[0] = 'B'; hdr[1] = 'M';
            hdr[2] = (uint8_t)fsz; hdr[3] = (uint8_t)(fsz >> 8); hdr[4] = (uint8_t)(fsz >> 16); hdr[5] = (uint8_t)(fsz >> 24);
            hdr[10] = 54; hdr[14] = 40;
            hdr[18] = (uint8_t)w; hdr[19] = (uint8_t)(w >> 8);
            hdr[22] = (uint8_t)h; hdr[23] = (uint8_t)(h >> 8);
            hdr[26] = 1; hdr[28] = 24;
            fwrite(hdr, 1, 54, fp);
            uint8_t *row = malloc(row_sz);
            for (int y = 0; y < h; y++) {
                float fy = (float)y / (float)h;
                for (int x = 0; x < w; x++) {
                    float fx = (float)x / (float)w;
                    float dx = fx - 0.5f, dy = fy - 0.52f;
                    float d = dx * dx + dy * dy * 0.55f;
                    /* Crisp dark-sunset Bitcoin horizon + glowing amber sun disc */
                    int rr = (int)(18 + 45 * (1.0f - fy) + (d < 0.032f ? 225 : (d < 0.09f ? (0.09f - d) * 1800.0f : 0)));
                    int gg = (int)(22 + 28 * (1.0f - fy) + (d < 0.032f ? 135 : (d < 0.09f ? (0.09f - d) * 900.0f : 0)));
                    int bb = (int)(36 + 52 * fy + (d < 0.032f ? 15 : 0));
                    if (y < 95) { rr = rr / 3; gg = gg / 3; bb = bb / 2; } /* mountain horizon */
                    if (rr > 255) rr = 255;
                    if (gg > 255) gg = 255;
                    if (bb > 255) bb = 255;
                    row[x * 3 + 0] = (uint8_t)bb;
                    row[x * 3 + 1] = (uint8_t)gg;
                    row[x * 3 + 2] = (uint8_t)rr;
                }
                fwrite(row, 1, row_sz, fp);
            }
            free(row);
            fclose(fp);
        }
        bt_media_set_root_dir("/tmp/bt_test_sd");
        bt_media_mount();
        bt_scr_slideshow_on_leave();
        bt_scr_slideshow_on_enter();
        bt_scr_slideshow_set_hud_visible(true);
        bt_ui_refresh();
        render_and_save(out_dir, "10b_slideshow_active.png");
        bt_scr_slideshow_on_leave();
        bt_media_unmount();
    }

    printf("All 20 screenshots rendered, Chart morph/loading & Wi-Fi keyboard verified cleanly!\n");
    return 0;
}
