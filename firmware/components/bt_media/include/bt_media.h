#ifndef BT_MEDIA_H
#define BT_MEDIA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_MEDIA_MAX_FILES     128
#define BT_MEDIA_MAX_PATH      160
#define BT_MEDIA_MAX_PHOTO_SZ  (8u * 1024u * 1024u)
#define BT_MEDIA_MAX_FRAME_SZ  (1024u * 1024u)

typedef enum {
    BT_MEDIA_NONE = 0,
    BT_MEDIA_JPEG,
    BT_MEDIA_PNG,
    BT_MEDIA_BMP,
    BT_MEDIA_MJPEG,
    BT_MEDIA_AVI
} bt_media_type_t;

typedef struct {
    char path[BT_MEDIA_MAX_PATH];
    char name[64];
    bt_media_type_t type;
    uint32_t size_bytes;
} bt_media_entry_t;

/** Configure custom root dir (used by host tests / render_screens; default "/sdcard"). */
void bt_media_set_root_dir(const char *path);

/** Return active root dir. */
const char *bt_media_get_root_dir(void);

/** Classify file extension (case-insensitive). */
bt_media_type_t bt_media_classify_name(const char *name);

/** Return true for streaming video types (MJPEG / AVI). */
bool bt_media_is_video(bt_media_type_t type);

/** Mount microSD card (non-fatal if absent) and scan media files. */
bool bt_media_mount(void);

/** Unmount microSD card cleanly and clear media index. */
void bt_media_unmount(void);

/** Rescan root + 1 subdir level, sorted alphabetically (updates bt_state.sys.sd_*). */
int bt_media_rescan(void);

/** Number of indexed media files. */
int bt_media_count(void);

/** Get indexed entry by index (NULL if out of range). */
const bt_media_entry_t *bt_media_get(int idx);

/** Is SD card currently mounted? */
bool bt_media_is_mounted(void);

/**
 * Decode a still photo (JPEG / PNG / 24- or 32-bit BMP) into `dst_rgb565`
 * (`dst_w * dst_h` RGB565 pixels), aspect-ratio-preserving letterboxed on `#000000`.
 */
bool bt_media_decode_photo(const char *path, uint16_t *dst_rgb565, int dst_w, int dst_h);

/** Open a streaming MJPEG or MJPEG-AVI video file. Returns false on error. */
bool bt_media_video_open(const char *path);

/**
 * Read & decode next video frame into `dst_rgb565` (letterboxed on `#000000`).
 * Sets `*eof = true` when stream reaches end (no error).
 * Returns recommended frame delay in ms (clamped 40..200 ms, 0 on error/EOF).
 */
uint32_t bt_media_video_next_frame(uint16_t *dst_rgb565, int dst_w, int dst_h, bool *eof);

/** Close active video stream and release all PSRAM frame buffers. */
void bt_media_video_close(void);

/** Get target frame delay (ms) of currently open video (e.g. from AVI `avih`). */
uint32_t bt_media_video_frame_delay_ms(void);

#ifdef __cplusplus
}
#endif

#endif /* BT_MEDIA_H */
