#include "bt_audio.h"
#include "bt_synth.h"
#include "bt_sound_router.h"
#include "bt_state.h"

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"
#include "esp_codec_dev.h"
#include "lcd43.h"
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

static const char *TAG = "bt_audio";
#define BT_PA_ENABLE_GPIO   53
#define BT_PA_IDLE_MS       1500

typedef struct {
    bt_sound_id_t id;
    bool bypass_mute;
    bool quit;
} audio_cmd_t;

static QueueHandle_t s_queue = NULL;
static TaskHandle_t s_task = NULL;
static esp_codec_dev_handle_t s_codec = NULL;
static bool s_codec_open = false;
static atomic_bool s_running = false;

static void pa_set_enabled(bool on)
{
    gpio_set_level(BT_PA_ENABLE_GPIO, on ? 1 : 0);
}

static void audio_task(void *arg)
{
    (void)arg;
    int16_t *mono = heap_caps_malloc(BT_SYNTH_MAX_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mono) mono = malloc(BT_SYNTH_MAX_SAMPLES * sizeof(int16_t));
    int16_t *stereo = heap_caps_malloc(512 * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!stereo) stereo = malloc(512 * 2 * sizeof(int16_t));
    bt_settings_t *cfg = heap_caps_calloc(1, sizeof(*cfg), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cfg) cfg = calloc(1, sizeof(*cfg));
    bt_state_t *st = heap_caps_calloc(1, sizeof(*st), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st) st = calloc(1, sizeof(*st));

    if (!mono || !stereo || !cfg || !st) {
        ESP_LOGE(TAG, "OOM allocating audio buffers");
        free(mono); free(stereo); free(cfg); free(st);
        atomic_store(&s_running, false);
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    bool pa_on = false;
    audio_cmd_t cmd;

    while (atomic_load(&s_running)) {
        /* Keep PA warm for BT_PA_IDLE_MS to eliminate pop/click on rapid touch clicks */
        TickType_t wait_ticks = pa_on ? pdMS_TO_TICKS(BT_PA_IDLE_MS) : portMAX_DELAY;
        if (xQueueReceive(s_queue, &cmd, wait_ticks) != pdTRUE) {
            /* Idle timeout reached: play brief silence tail then power down PA cleanly */
            if (pa_on && s_codec_open) {
                memset(stereo, 0, 256 * 2 * sizeof(int16_t));
                esp_codec_dev_write(s_codec, stereo, 256 * 2 * sizeof(int16_t));
                vTaskDelay(pdMS_TO_TICKS(40));
            }
            pa_set_enabled(false);
            pa_on = false;
            continue;
        }

        if (cmd.quit) break;

        bt_state_get_settings(cfg);
        bt_state_get(st);

        bt_sound_id_t play_id = cmd.bypass_mute
            ? cmd.id
            : bt_sound_route(cfg, st->sys.nightmode_active, cmd.id);

        if (play_id == BT_SOUND_NONE || !s_codec_open) continue;

        uint8_t vol = cfg->sound_volume;
        if (cmd.bypass_mute && vol < 30) vol = 65;

        size_t n = bt_synth_render(play_id, vol, mono, BT_SYNTH_MAX_SAMPLES);
        if (n == 0) continue;

        esp_codec_dev_set_out_vol(s_codec, (int)vol);
        if (!pa_on) {
            pa_set_enabled(true);
            pa_on = true;
            vTaskDelay(pdMS_TO_TICKS(15)); /* clean amp wake settle */
        }

        size_t off = 0;
        while (off < n) {
            size_t chunk = n - off;
            if (chunk > 512) chunk = 512;
            for (size_t i = 0; i < chunk; i++) {
                stereo[i * 2] = mono[off + i];
                stereo[i * 2 + 1] = mono[off + i];
            }
            esp_codec_dev_write(s_codec, stereo, (int)(chunk * 2 * sizeof(int16_t)));
            off += chunk;
        }
    }

    pa_set_enabled(false);
    free(mono);
    free(stereo);
    free(cfg);
    free(st);
    s_task = NULL;
    vTaskDelete(NULL);
}

bool bt_audio_init(void)
{
    if (s_queue) return true;

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << BT_PA_ENABLE_GPIO),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    pa_set_enabled(false);

    s_codec = lcd43_codec_init(ESP_BOARD_DEVICE_NAME_AUDIO_DAC);
    if (s_codec) {
        esp_codec_dev_sample_info_t info = {
            .bits_per_sample = 16,
            .channel = 2,
            .channel_mask = 0x03,
            .sample_rate = BT_AUDIO_SAMPLE_RATE,
            .mclk_multiple = 256,
        };
        if (esp_codec_dev_open(s_codec, &info) == ESP_CODEC_DEV_OK) {
            s_codec_open = true;
            esp_codec_dev_set_out_vol(s_codec, 70);
            ESP_LOGI(TAG, "ES8311 initialized @ %d Hz", BT_AUDIO_SAMPLE_RATE);
        } else {
            ESP_LOGW(TAG, "Failed to open ES8311 codec");
        }
    } else {
        ESP_LOGW(TAG, "ES8311 not available (running muted)");
    }

    s_queue = xQueueCreate(8, sizeof(audio_cmd_t));
    if (!s_queue) return false;
    atomic_store(&s_running, true);
    if (xTaskCreatePinnedToCoreWithCaps(audio_task, "bt_audio", 8192, NULL, 4, &s_task, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        xTaskCreatePinnedToCore(audio_task, "bt_audio", 6144, NULL, 4, &s_task, 1);
    }
    return true;
}

void bt_audio_play(bt_sound_id_t id)
{
    if (!s_queue || id == BT_SOUND_NONE) return;
    audio_cmd_t cmd = { .id = id, .bypass_mute = false, .quit = false };
    xQueueSend(s_queue, &cmd, 0);
}

void bt_audio_test(bt_sound_id_t id)
{
    if (!s_queue || id == BT_SOUND_NONE) return;
    audio_cmd_t cmd = { .id = id, .bypass_mute = true, .quit = false };
    xQueueSend(s_queue, &cmd, 0);
}

void bt_audio_deinit(void)
{
    if (s_task && s_queue) {
        atomic_store(&s_running, false);
        audio_cmd_t q = { .id = BT_SOUND_NONE, .bypass_mute = false, .quit = true };
        xQueueSend(s_queue, &q, pdMS_TO_TICKS(100));
        for (int i = 0; i < 40 && s_task != NULL; i++) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    if (s_queue) {
        vQueueDelete(s_queue);
        s_queue = NULL;
    }
    if (s_codec_open && s_codec) {
        esp_codec_dev_close(s_codec);
        s_codec_open = false;
    }
    pa_set_enabled(false);
}

#else /* Host stub */

bool bt_audio_init(void) { return true; }
void bt_audio_play(bt_sound_id_t id) { (void)id; }
void bt_audio_test(bt_sound_id_t id) { (void)id; }
void bt_audio_deinit(void) {}

#endif
