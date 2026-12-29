#ifndef BT_CAMERA_H
#define BT_CAMERA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Probe shared I2C bus for MIPI-CSI camera sensors (OV5647 0x36, SC2336 0x30,
 * GC0308/etc 0x21, OV5640 0x3c). Safe when no camera is attached.
 * Updates `bt_state.sys.camera_detected` and returns detection result.
 */
bool bt_camera_probe(void *i2c_bus_handle);

/** Returns true if a supported MIPI-CSI camera sensor was detected at boot. */
bool bt_camera_is_detected(void);

/**
 * Open the camera via esp_video + allocate PSRAM preview/quirc buffers on demand.
 * Returns false cleanly if no camera is attached or initialization fails.
 */
bool bt_camera_qr_start(int *out_w, int *out_h);

/**
 * Capture one frame, optionally scale RGB565 preview into `out_rgb565`
 * (`preview_w * preview_h` pixels), and decode any QR code via quirc.
 * Returns true when a valid QR payload has been decoded into `out_payload`.
 */
bool bt_camera_qr_poll(uint16_t *out_rgb565, int preview_w, int preview_h,
                       char *out_payload, size_t out_len);

/** Close esp_video, release camera device, and free all PSRAM QR/frame buffers. */
void bt_camera_qr_stop(void);

/** Helper for host unit tests: override detected flag cleanly. */
void bt_camera_set_detected_for_test(bool detected);

#ifdef __cplusplus
}
#endif

#endif /* BT_CAMERA_H */
