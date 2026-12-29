#include "bt_camera.h"
#include "bt_state.h"
#include "quirc.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static atomic_bool s_detected = false;

#ifdef ESP_PLATFORM
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "linux/videodev2.h"

static const char *TAG = "bt_camera";
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static uint8_t s_sensor_addr = 0;

/* Active QR scan session (allocated strictly on demand, freed immediately on stop!) */
#define CAM_BUF_COUNT 2
static int s_fd = -1;
static bool s_video_inited = false;
static bool s_streaming = false;
static int s_cam_w = 0;
static int s_cam_h = 0;
static uint8_t *s_mmap_bufs[CAM_BUF_COUNT] = { 0 };
static size_t s_mmap_lens[CAM_BUF_COUNT] = { 0 };
static struct quirc *s_qr = NULL;

bool bt_camera_probe(void *i2c_bus_handle)
{
    s_i2c_bus = (i2c_master_bus_handle_t)i2c_bus_handle;
    if (!s_i2c_bus) {
        atomic_store(&s_detected, false);
        return false;
    }

    /* 7-bit I2C addresses of common MIPI-CSI sensors (distinct from ES8311=0x18, ES7210=0x40, GT911=0x5D/0x14) */
    static const struct {
        uint8_t addr;
        const char *name;
    } k_sensors[] = {
        { 0x36, "OV5647" },
        { 0x30, "SC2336" },
        { 0x21, "GC0308/SC" },
        { 0x3C, "OV5640" },
    };

    bool found = false;
    for (size_t i = 0; i < sizeof(k_sensors) / sizeof(k_sensors[0]); i++) {
        if (i2c_master_probe(s_i2c_bus, k_sensors[i].addr, 50) == ESP_OK) {
            s_sensor_addr = k_sensors[i].addr;
            found = true;
            ESP_LOGI(TAG, "MIPI-CSI camera DETECTED: %s (0x%02X)", k_sensors[i].name, k_sensors[i].addr);
            break;
        }
    }
    if (!found) {
        ESP_LOGI(TAG, "MIPI-CSI camera not connected - QR scan hidden");
    }

    atomic_store(&s_detected, found);
    bt_state_t *st = bt_state_lock();
    st->sys.camera_detected = found;
    bt_state_unlock(true);
    return found;
}

bool bt_camera_is_detected(void)
{
    return atomic_load(&s_detected);
}

bool bt_camera_qr_start(int *out_w, int *out_h)
{
    if (!atomic_load(&s_detected) || !s_i2c_bus) {
        return false;
    }
    if (s_fd >= 0 && s_qr) {
        if (out_w) *out_w = s_cam_w;
        if (out_h) *out_h = s_cam_h;
        return true;
    }

#if CONFIG_ESP_VIDEO_ENABLE_MIPI_CSI_VIDEO_DEVICE
    esp_video_init_csi_config_t csi = {
        .sccb_config = {
            .init_sccb = false,
            .i2c_handle = s_i2c_bus,
            .freq = 400000,
        },
        .reset_pin = GPIO_NUM_NC,
        .pwdn_pin = GPIO_NUM_NC,
        .dont_init_ldo = true,
    };
    esp_video_init_config_t vcfg = {
        .csi = &csi,
    };
    esp_err_t err = esp_video_init_with_flags(&vcfg, ESP_VIDEO_INIT_FLAGS_MIPI_CSI);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "esp_video_init_with_flags failed: %s", esp_err_to_name(err));
        return false;
    }
    s_video_inited = (err == ESP_OK);

    s_fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
    if (s_fd < 0) {
        ESP_LOGW(TAG, "open(%s) failed errno=%d", ESP_VIDEO_MIPI_CSI_DEVICE_NAME, errno);
        bt_camera_qr_stop();
        return false;
    }

    struct v4l2_format fmt = { 0 };
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(s_fd, VIDIOC_G_FMT, &fmt) != 0) {
        ESP_LOGW(TAG, "VIDIOC_G_FMT failed");
        bt_camera_qr_stop();
        return false;
    }
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_RGB565;
    if (ioctl(s_fd, VIDIOC_S_FMT, &fmt) != 0) {
        /* Fallback to whatever format the sensor prefers */
        if (ioctl(s_fd, VIDIOC_G_FMT, &fmt) != 0) {
            bt_camera_qr_stop();
            return false;
        }
    }
    s_cam_w = (int)fmt.fmt.pix.width;
    s_cam_h = (int)fmt.fmt.pix.height;
    if (s_cam_w <= 0 || s_cam_h <= 0) {
        bt_camera_qr_stop();
        return false;
    }

    struct v4l2_requestbuffers req = { 0 };
    req.count = CAM_BUF_COUNT;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (ioctl(s_fd, VIDIOC_REQBUFS, &req) != 0 || req.count == 0) {
        ESP_LOGW(TAG, "VIDIOC_REQBUFS failed");
        bt_camera_qr_stop();
        return false;
    }
    uint32_t bc = (req.count > CAM_BUF_COUNT) ? CAM_BUF_COUNT : req.count;
    for (uint32_t i = 0; i < bc; i++) {
        struct v4l2_buffer buf = { 0 };
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (ioctl(s_fd, VIDIOC_QUERYBUF, &buf) != 0) {
            bt_camera_qr_stop();
            return false;
        }
        s_mmap_bufs[i] = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, s_fd, buf.m.offset);
        if (s_mmap_bufs[i] == MAP_FAILED) {
            s_mmap_bufs[i] = NULL;
            bt_camera_qr_stop();
            return false;
        }
        s_mmap_lens[i] = buf.length;
        if (ioctl(s_fd, VIDIOC_QBUF, &buf) != 0) {
            bt_camera_qr_stop();
            return false;
        }
    }

    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(s_fd, VIDIOC_STREAMON, &type) != 0) {
        ESP_LOGW(TAG, "VIDIOC_STREAMON failed");
        bt_camera_qr_stop();
        return false;
    }
    s_streaming = true;

    /* Run quirc on a crisp 320x240 grayscale luma buffer allocated in PSRAM */
    s_qr = quirc_new();
    if (!s_qr || quirc_resize(s_qr, 320, 240) != 0) {
        ESP_LOGW(TAG, "quirc init failed");
        bt_camera_qr_stop();
        return false;
    }

    ESP_LOGI(TAG, "QR scanner started (%dx%d -> 320x240 quirc)", s_cam_w, s_cam_h);
    if (out_w) *out_w = s_cam_w;
    if (out_h) *out_h = s_cam_h;
    return true;
#else
    (void)out_w;
    (void)out_h;
    return false;
#endif
}

bool bt_camera_qr_poll(uint16_t *out_rgb565, int preview_w, int preview_h,
                       char *out_payload, size_t out_len)
{
    if (s_fd < 0 || !s_streaming || !s_qr) return false;
    if (out_payload && out_len > 0) out_payload[0] = '\0';

    struct v4l2_buffer buf = { 0 };
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    if (ioctl(s_fd, VIDIOC_DQBUF, &buf) != 0) {
        return false;
    }

    bool decoded = false;
    const uint16_t *src = (const uint16_t *)s_mmap_bufs[buf.index];
    if (src && buf.bytesused >= (uint32_t)(s_cam_w * s_cam_h * 2)) {
        /* 1. Optional scaled RGB565 live preview */
        if (out_rgb565 && preview_w > 0 && preview_h > 0) {
            for (int y = 0; y < preview_h; y++) {
                int sy = (y * s_cam_h) / preview_h;
                const uint16_t *row = src + sy * s_cam_w;
                uint16_t *dst = out_rgb565 + y * preview_w;
                for (int x = 0; x < preview_w; x++) {
                    int sx = (x * s_cam_w) / preview_w;
                    dst[x] = row[sx];
                }
            }
        }

        /* 2. Downsample to 320x240 grayscale luma & decode via quirc */
        int qw = 0, qh = 0;
        uint8_t *gray = quirc_begin(s_qr, &qw, &qh);
        if (gray && qw == 320 && qh == 240) {
            for (int y = 0; y < qh; y++) {
                int sy = (y * s_cam_h) / qh;
                const uint16_t *row = src + sy * s_cam_w;
                uint8_t *gd = gray + y * qw;
                for (int x = 0; x < qw; x++) {
                    uint16_t px = row[(x * s_cam_w) / qw];
                    uint8_t r = (uint8_t)(((px >> 11) & 0x1F) << 3);
                    uint8_t g = (uint8_t)(((px >> 5) & 0x3F) << 2);
                    uint8_t b = (uint8_t)((px & 0x1F) << 3);
                    gd[x] = (uint8_t)((r * 77u + g * 150u + b * 29u) >> 8);
                }
            }
            quirc_end(s_qr);

            int cnt = quirc_count(s_qr);
            for (int i = 0; i < cnt && !decoded; i++) {
                struct quirc_code code;
                struct quirc_data data;
                quirc_extract(s_qr, i, &code);
                if (quirc_decode(&code, &data) == QUIRC_SUCCESS && data.payload_len > 0) {
                    if (out_payload && out_len > 1) {
                        size_t n = (size_t)data.payload_len;
                        if (n >= out_len) n = out_len - 1;
                        memcpy(out_payload, data.payload, n);
                        out_payload[n] = '\0';
                    }
                    decoded = true;
                }
            }
        }
    }

    ioctl(s_fd, VIDIOC_QBUF, &buf);
    return decoded;
}

void bt_camera_qr_stop(void)
{
    if (s_streaming && s_fd >= 0) {
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        ioctl(s_fd, VIDIOC_STREAMOFF, &type);
        s_streaming = false;
    }
    for (int i = 0; i < CAM_BUF_COUNT; i++) {
        if (s_mmap_bufs[i]) {
            munmap(s_mmap_bufs[i], s_mmap_lens[i]);
            s_mmap_bufs[i] = NULL;
            s_mmap_lens[i] = 0;
        }
    }
    if (s_fd >= 0) {
        close(s_fd);
        s_fd = -1;
    }
    if (s_qr) {
        quirc_destroy(s_qr);
        s_qr = NULL;
    }
#if CONFIG_ESP_VIDEO_ENABLE_MIPI_CSI_VIDEO_DEVICE
    if (s_video_inited) {
        esp_video_deinit_with_flags(ESP_VIDEO_INIT_FLAGS_MIPI_CSI);
        s_video_inited = false;
    }
#endif
    s_cam_w = 0;
    s_cam_h = 0;
}

void bt_camera_set_detected_for_test(bool detected)
{
    atomic_store(&s_detected, detected);
}

#else /* Host stubs */

bool bt_camera_probe(void *i2c_bus_handle)
{
    (void)i2c_bus_handle;
    return atomic_load(&s_detected);
}

bool bt_camera_is_detected(void)
{
    return atomic_load(&s_detected);
}

bool bt_camera_qr_start(int *out_w, int *out_h)
{
    (void)out_w;
    (void)out_h;
    return false;
}

bool bt_camera_qr_poll(uint16_t *out_rgb565, int preview_w, int preview_h,
                       char *out_payload, size_t out_len)
{
    (void)out_rgb565; (void)preview_w; (void)preview_h;
    if (out_payload && out_len > 0) out_payload[0] = '\0';
    return false;
}

void bt_camera_qr_stop(void) {}

void bt_camera_set_detected_for_test(bool detected)
{
    atomic_store(&s_detected, detected);
    bt_state_t *st = bt_state_lock();
    st->sys.camera_detected = detected;
    bt_state_unlock(true);
}

#endif
