#include "bt_media.h"
#include "bt_state.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lcd43.h"
#include "esp_jpeg_dec.h"
#include "esp_jpeg_common.h"
static const char *TAG = "bt_media";
static void *media_calloc(size_t n, size_t sz)
{
    void *p = heap_caps_calloc(n, sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : calloc(n, sz);
}
#else
static void *media_calloc(size_t n, size_t sz) { return calloc(n, sz); }
#endif

#if defined(ESP_PLATFORM) || defined(BT_HAVE_LIBPNG)
#include <png.h>
#define USE_LIBPNG 1
#endif

static char s_root_dir[128] = "/sdcard";
static bool s_mounted = false;
static bt_media_entry_t *s_files = NULL;
static int s_file_count = 0;

/* Active video streamer state */
static FILE *s_vid_fp = NULL;
static bt_media_type_t s_vid_type = BT_MEDIA_NONE;
static uint8_t *s_vid_buf = NULL;
static uint32_t s_vid_delay_ms = 66;
static uint32_t s_avi_movi_end = 0;

static inline uint16_t pack_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void update_sys_sd(bool mounted, int count)
{
    bt_state_t *st = bt_state_lock();
    st->sys.sd_mounted = mounted;
    st->sys.sd_media_count = (uint16_t)(count > 0 ? (count > 65535 ? 65535 : count) : 0);
    bt_state_unlock(true);
}

void bt_media_set_root_dir(const char *path)
{
    if (!path || !path[0]) return;
    snprintf(s_root_dir, sizeof(s_root_dir), "%s", path);
    size_t len = strlen(s_root_dir);
    while (len > 1 && s_root_dir[len - 1] == '/') s_root_dir[--len] = '\0';
}

const char *bt_media_get_root_dir(void)
{
    return s_root_dir;
}

bt_media_type_t bt_media_classify_name(const char *name)
{
    if (!name || !name[0]) return BT_MEDIA_NONE;
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name || !dot[1]) return BT_MEDIA_NONE;
    const char *ext = dot + 1;
    if (strcasecmp(ext, "jpg") == 0 || strcasecmp(ext, "jpeg") == 0) return BT_MEDIA_JPEG;
    if (strcasecmp(ext, "png") == 0) return BT_MEDIA_PNG;
    if (strcasecmp(ext, "bmp") == 0) return BT_MEDIA_BMP;
    if (strcasecmp(ext, "mjpg") == 0 || strcasecmp(ext, "mjpeg") == 0) return BT_MEDIA_MJPEG;
    if (strcasecmp(ext, "avi") == 0) return BT_MEDIA_AVI;
    return BT_MEDIA_NONE;
}

bool bt_media_is_video(bt_media_type_t type)
{
    return (type == BT_MEDIA_MJPEG || type == BT_MEDIA_AVI);
}

bool bt_media_is_mounted(void) { return s_mounted; }
int bt_media_count(void) { return s_file_count; }

const bt_media_entry_t *bt_media_get(int idx)
{
    if (!s_files || idx < 0 || idx >= s_file_count) return NULL;
    return &s_files[idx];
}

static bool skip_entry_name(const char *name)
{
    if (!name || !name[0]) return true;
    if (name[0] == '.') return true; /* skips ., .., ._*, .DS_Store, .Spotlight */
    if (strcasecmp(name, "System Volume Information") == 0) return true;
    return false;
}

static int cmp_media_entry(const void *a, const void *b)
{
    const bt_media_entry_t *ea = (const bt_media_entry_t *)a;
    const bt_media_entry_t *eb = (const bt_media_entry_t *)b;
    return strcasecmp(ea->path, eb->path);
}

static void scan_dir_level(const char *dir_path, int depth)
{
    if (s_file_count >= BT_MEDIA_MAX_FILES) return;
    DIR *d = opendir(dir_path);
    if (!d) return;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && s_file_count < BT_MEDIA_MAX_FILES) {
        if (skip_entry_name(ent->d_name)) continue;

        char full[BT_MEDIA_MAX_PATH];
        int n = snprintf(full, sizeof(full), "%s/%s", dir_path, ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(full)) continue;

        struct stat st;
        if (stat(full, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            if (depth == 0) scan_dir_level(full, 1);
            continue;
        }
        if (!S_ISREG(st.st_mode)) continue;

        bt_media_type_t t = bt_media_classify_name(ent->d_name);
        if (t == BT_MEDIA_NONE) continue;

        bt_media_entry_t *dst = &s_files[s_file_count++];
        snprintf(dst->path, sizeof(dst->path), "%s", full);
        snprintf(dst->name, sizeof(dst->name), "%.63s", ent->d_name);
        dst->type = t;
        dst->size_bytes = (st.st_size > 0) ? (uint32_t)st.st_size : 0;
    }
    closedir(d);
}

int bt_media_rescan(void)
{
    if (!s_mounted) {
        s_file_count = 0;
        update_sys_sd(false, 0);
        return 0;
    }
    if (!s_files) {
        s_files = media_calloc(BT_MEDIA_MAX_FILES, sizeof(*s_files));
        if (!s_files) return 0;
    }
    s_file_count = 0;
    scan_dir_level(s_root_dir, 0);
    if (s_file_count > 1) {
        qsort(s_files, (size_t)s_file_count, sizeof(*s_files), cmp_media_entry);
    }
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "SD scan complete: %d media file(s) found", s_file_count);
#endif
    update_sys_sd(true, s_file_count);
    return s_file_count;
}

bool bt_media_mount(void)
{
    if (s_mounted) {
        bt_media_rescan();
        return true;
    }
#ifdef ESP_PLATFORM
#ifdef CONFIG_ESP_BOARD_DEV_FS_FAT_SUPPORT
    esp_err_t err = lcd43_mount_sd();
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "No microSD card inserted (insert FAT32 card and tap Scan)");
        s_mounted = false;
        s_file_count = 0;
        update_sys_sd(false, 0);
        return false;
    }
    s_mounted = true;
    bt_media_rescan();
    return true;
#else
    ESP_LOGW(TAG, "FAT SD support disabled in sdkconfig");
    return false;
#endif
#else
    /* Host: consider mounted if s_root_dir exists */
    struct stat st;
    if (stat(s_root_dir, &st) == 0 && S_ISDIR(st.st_mode)) {
        s_mounted = true;
        bt_media_rescan();
        return true;
    }
    s_mounted = false;
    s_file_count = 0;
    update_sys_sd(false, 0);
    return false;
#endif
}

void bt_media_unmount(void)
{
    bt_media_video_close();
    s_mounted = false;
    s_file_count = 0;
    if (s_files) {
        free(s_files);
        s_files = NULL;
    }
    update_sys_sd(false, 0);
}

#ifdef ESP_PLATFORM
/* Aspect-ratio-preserving nearest/letterbox blit from src RGB565 into dst RGB565 (#000000 bg) */
static void blit_letterbox_rgb565(const uint16_t *src, int sw, int sh,
                                  uint16_t *dst, int dw, int dh)
{
    if (!src || !dst || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    memset(dst, 0, (size_t)dw * (size_t)dh * sizeof(uint16_t));

    /* Fit src inside dst preserving aspect ratio */
    int out_w = dw;
    int out_h = (int)(((int64_t)sh * dw) / sw);
    if (out_h > dh) {
        out_h = dh;
        out_w = (int)(((int64_t)sw * dh) / sh);
    }
    if (out_w < 1) out_w = 1;
    if (out_h < 1) out_h = 1;

    int ox = (dw - out_w) / 2;
    int oy = (dh - out_h) / 2;

    for (int y = 0; y < out_h; y++) {
        int sy = (int)(((int64_t)y * sh) / out_h);
        const uint16_t *srow = src + sy * sw;
        uint16_t *drow = dst + (oy + y) * dw + ox;
        for (int x = 0; x < out_w; x++) {
            int sx = (int)(((int64_t)x * sw) / out_w);
            drow[x] = srow[sx];
        }
    }
}
#endif

static bool decode_bmp_file(const char *path, uint16_t *dst, int dw, int dh)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;

    uint8_t hdr[54];
    if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr) || hdr[0] != 'B' || hdr[1] != 'M') {
        fclose(fp);
        return false;
    }
    uint32_t pix_off = rd_le32(hdr + 10);
    uint32_t dib_sz = rd_le32(hdr + 14);
    if (dib_sz < 40) { fclose(fp); return false; }

    int32_t w = (int32_t)rd_le32(hdr + 18);
    int32_t h_raw = (int32_t)rd_le32(hdr + 22);
    uint16_t bpp = rd_le16(hdr + 28);
    uint32_t comp = rd_le32(hdr + 30);
    if (w <= 0 || w > 4096 || h_raw == 0 || (bpp != 24 && bpp != 32) || (comp != 0 && comp != 3)) {
        fclose(fp);
        return false;
    }
    bool top_down = (h_raw < 0);
    int32_t h = top_down ? -h_raw : h_raw;
    if (h > 4096) { fclose(fp); return false; }

    /* Compute letterbox placement and stream one source row at a time (tiny RAM!) */
    memset(dst, 0, (size_t)dw * (size_t)dh * sizeof(uint16_t));
    int out_w = dw;
    int out_h = (int)(((int64_t)h * dw) / w);
    if (out_h > dh) {
        out_h = dh;
        out_w = (int)(((int64_t)w * dh) / h);
    }
    int ox = (dw - out_w) / 2;
    int oy = (dh - out_h) / 2;

    size_t row_bytes = (((size_t)w * bpp + 31u) / 32u) * 4u;
    uint8_t *row_buf = media_calloc(1, row_bytes);
    if (!row_buf) { fclose(fp); return false; }

    int32_t prev_sy = -1;
    for (int y = 0; y < out_h; y++) {
        int32_t sy = (int32_t)(((int64_t)y * h) / out_h);
        if (sy != prev_sy) {
            int32_t file_row = top_down ? sy : (h - 1 - sy);
            long pos = (long)pix_off + (long)file_row * (long)row_bytes;
            if (fseek(fp, pos, SEEK_SET) != 0 || fread(row_buf, 1, row_bytes, fp) != row_bytes) {
                free(row_buf);
                fclose(fp);
                return false;
            }
            prev_sy = sy;
        }
        uint16_t *drow = dst + (oy + y) * dw + ox;
        int stride = bpp / 8;
        for (int x = 0; x < out_w; x++) {
            int sx = (int)(((int64_t)x * w) / out_w);
            const uint8_t *px = row_buf + sx * stride;
            drow[x] = pack_rgb565(px[2], px[1], px[0]); /* BMP is BGR(A) */
        }
    }

    free(row_buf);
    fclose(fp);
    return true;
}

#ifdef USE_LIBPNG
static bool decode_png_file(const char *path, uint16_t *dst, int dw, int dh)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;

    uint8_t sig[8];
    if (fread(sig, 1, 8, fp) != 8 || png_sig_cmp(sig, 0, 8) != 0) {
        fclose(fp);
        return false;
    }
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) { fclose(fp); return false; }
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_read_struct(&png, NULL, NULL);
        fclose(fp);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return false;
    }

    png_init_io(png, fp);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);

    png_uint_32 w = png_get_image_width(png, info);
    png_uint_32 h = png_get_image_height(png, info);
    int color_type = png_get_color_type(png, info);
    int bit_depth = png_get_bit_depth(png, info);
    if (w == 0 || h == 0 || w > 4096 || h > 4096) {
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return false;
    }

    if (bit_depth == 16) png_set_strip_16(png);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }
    /* Composite alpha cleanly onto pure black (#000000) */
    png_color_16 bg = { 0, 0, 0, 0, 0 };
    png_set_background(png, &bg, PNG_BACKGROUND_GAMMA_SCREEN, 0, 1.0);
    if (color_type & PNG_COLOR_MASK_ALPHA) png_set_strip_alpha(png);
    png_read_update_info(png, info);

    /* Allocate full RGB565 scaled image only — stream rows directly into dst! */
    int out_w = dw;
    int out_h = (int)(((int64_t)h * dw) / w);
    if (out_h > dh) {
        out_h = dh;
        out_w = (int)(((int64_t)w * dh) / h);
    }
    int ox = (dw - out_w) / 2;
    int oy = (dh - out_h) / 2;
    memset(dst, 0, (size_t)dw * (size_t)dh * sizeof(uint16_t));

    size_t row_bytes = png_get_rowbytes(png, info);
    uint8_t *row_buf = media_calloc(1, row_bytes);
    if (!row_buf) {
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return false;
    }

    int next_dy = 0;
    for (png_uint_32 sy = 0; sy < h; sy++) {
        png_read_row(png, row_buf, NULL);
        while (next_dy < out_h && (int)(((int64_t)next_dy * h) / out_h) == (int)sy) {
            uint16_t *drow = dst + (oy + next_dy) * dw + ox;
            for (int x = 0; x < out_w; x++) {
                int sx = (int)(((int64_t)x * w) / out_w);
                const uint8_t *px = row_buf + sx * 3;
                drow[x] = pack_rgb565(px[0], px[1], px[2]);
            }
            next_dy++;
        }
    }

    free(row_buf);
    png_destroy_read_struct(&png, &info, NULL);
    fclose(fp);
    return true;
}
#endif

#ifdef ESP_PLATFORM
static bool decode_jpeg_mem(const uint8_t *data, size_t data_len,
                            uint16_t *dst, int dw, int dh)
{
    if (!data || data_len < 4 || !dst) return false;

    /* Pass 1: probe dimensions without full decode */
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;

    jpeg_dec_handle_t dec = NULL;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) return false;

    jpeg_dec_io_t io = { 0 };
    io.inbuf = (uint8_t *)data;
    io.inbuf_len = (int)data_len;
    jpeg_dec_header_info_t info = { 0 };
    jpeg_error_t err = jpeg_dec_parse_header(dec, &io, &info);
    jpeg_dec_close(dec);
    if (err != JPEG_ERR_OK || info.width == 0 || info.height == 0) return false;

    /* Choose integer 1/2, 1/4, 1/8 hardware-friendly downscale for large phone photos */
    int div = 1;
    while (div < 8 && ((info.width / div) > dw * 2 || (info.height / div) > dh * 2)) {
        div *= 2;
    }
    int sw = ((info.width / div) / 8) * 8;
    int sh = ((info.height / div) / 8) * 8;
    if (div > 1 && sw >= 8 && sh >= 8) {
        cfg.scale.width = (uint16_t)sw;
        cfg.scale.height = (uint16_t)sh;
    } else {
        sw = info.width;
        sh = info.height;
    }

    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) return false;
    io = (jpeg_dec_io_t){ .inbuf = (uint8_t *)data, .inbuf_len = (int)data_len };
    if (jpeg_dec_parse_header(dec, &io, &info) != JPEG_ERR_OK) {
        jpeg_dec_close(dec);
        return false;
    }

    int out_len = 0;
    if (jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK || out_len <= 0) {
        jpeg_dec_close(dec);
        return false;
    }

    uint8_t *out_buf = jpeg_calloc_align((size_t)out_len, 16);
    if (!out_buf) {
        jpeg_dec_close(dec);
        return false;
    }
    io.outbuf = out_buf;
    err = jpeg_dec_process(dec, &io);
    jpeg_dec_close(dec);

    bool ok = false;
    if (err == JPEG_ERR_OK) {
        int aw = (cfg.scale.width > 0) ? cfg.scale.width : info.width;
        int ah = (cfg.scale.height > 0) ? cfg.scale.height : info.height;
        blit_letterbox_rgb565((const uint16_t *)out_buf, aw, ah, dst, dw, dh);
        ok = true;
    }
    jpeg_free_align(out_buf);
    return ok;
}
#else
static bool decode_jpeg_mem(const uint8_t *data, size_t data_len,
                            uint16_t *dst, int dw, int dh)
{
    (void)data; (void)data_len; (void)dst; (void)dw; (void)dh;
    return false;
}
#endif

static uint8_t *read_file_bounded(const char *path, size_t max_bytes, size_t *out_len)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0 || (size_t)st.st_size > max_bytes) {
        return NULL;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    size_t sz = (size_t)st.st_size;
    uint8_t *buf = media_calloc(1, sz);
    if (!buf) { fclose(fp); return NULL; }
    size_t got = fread(buf, 1, sz, fp);
    fclose(fp);
    if (got != sz) { free(buf); return NULL; }
    if (out_len) *out_len = sz;
    return buf;
}

bool bt_media_decode_photo(const char *path, uint16_t *dst_rgb565, int dst_w, int dst_h)
{
    if (!path || !dst_rgb565 || dst_w <= 0 || dst_h <= 0) return false;
    bt_media_type_t t = bt_media_classify_name(path);
    if (t == BT_MEDIA_BMP) {
        return decode_bmp_file(path, dst_rgb565, dst_w, dst_h);
    }
#ifdef USE_LIBPNG
    if (t == BT_MEDIA_PNG) {
        return decode_png_file(path, dst_rgb565, dst_w, dst_h);
    }
#endif
    if (t == BT_MEDIA_JPEG) {
        size_t len = 0;
        uint8_t *raw = read_file_bounded(path, BT_MEDIA_MAX_PHOTO_SZ, &len);
        if (!raw) return false;
        bool ok = decode_jpeg_mem(raw, len, dst_rgb565, dst_w, dst_h);
        free(raw);
        return ok;
    }
    return false;
}

/* ---- Streaming MJPEG / MJPEG-AVI Video Decoder ---- */
static bool parse_avi_header(FILE *fp)
{
    uint8_t hdr[12];
    if (fread(hdr, 1, 12, fp) != 12) return false;
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "AVI ", 4) != 0) return false;

    s_vid_delay_ms = 66;
    s_avi_movi_end = 0;

    while (!feof(fp)) {
        uint8_t ch[8];
        if (fread(ch, 1, 8, fp) != 8) break;
        uint32_t sz = rd_le32(ch + 4);
        long data_pos = ftell(fp);

        if (memcmp(ch, "LIST", 4) == 0 && sz >= 4) {
            uint8_t lt[4];
            if (fread(lt, 1, 4, fp) != 4) break;
            if (memcmp(lt, "hdrl", 4) == 0) {
                /* descend into hdrl to find avih */
                continue;
            }
            if (memcmp(lt, "movi", 4) == 0) {
                s_avi_movi_end = (uint32_t)(data_pos + (long)sz);
                return true;
            }
            fseek(fp, data_pos + (long)sz + (sz & 1u), SEEK_SET);
            continue;
        }
        if (memcmp(ch, "avih", 4) == 0 && sz >= 4) {
            uint8_t ub[4];
            if (fread(ub, 1, 4, fp) == 4) {
                uint32_t us = rd_le32(ub);
                if (us > 0) {
                    uint32_t ms = us / 1000u;
                    if (ms < 40u) ms = 40u;
                    if (ms > 200u) ms = 200u;
                    s_vid_delay_ms = ms;
                }
            }
        }
        fseek(fp, data_pos + (long)sz + (sz & 1u), SEEK_SET);
    }
    return false;
}

bool bt_media_video_open(const char *path)
{
    bt_media_video_close();
    if (!path) return false;
    bt_media_type_t t = bt_media_classify_name(path);
    if (!bt_media_is_video(t)) return false;

    FILE *fp = fopen(path, "rb");
    if (!fp) return false;

    if (t == BT_MEDIA_AVI) {
        if (!parse_avi_header(fp)) {
            fclose(fp);
            return false;
        }
    } else {
        s_vid_delay_ms = 66;
        s_avi_movi_end = 0;
    }

    s_vid_buf = media_calloc(1, BT_MEDIA_MAX_FRAME_SZ);
    if (!s_vid_buf) {
        fclose(fp);
        return false;
    }
    s_vid_fp = fp;
    s_vid_type = t;
    return true;
}

uint32_t bt_media_video_frame_delay_ms(void)
{
    return s_vid_delay_ms;
}

static size_t read_next_mjpeg_frame(FILE *fp, uint8_t *buf, size_t cap, bool *eof)
{
    /* Scan for SOI 0xFF 0xD8 */
    int prev = -1;
    int c;
    while ((c = fgetc(fp)) != EOF) {
        if (prev == 0xFF && c == 0xD8) {
            break;
        }
        prev = c;
    }
    if (c == EOF) {
        if (eof) *eof = true;
        return 0;
    }
    buf[0] = 0xFF;
    buf[1] = 0xD8;
    size_t len = 2;
    prev = -1;
    while ((c = fgetc(fp)) != EOF) {
        if (len >= cap) return 0; /* oversized frame guard */
        buf[len++] = (uint8_t)c;
        if (prev == 0xFF && c == 0xD9) {
            return len;
        }
        prev = c;
    }
    if (eof) *eof = true;
    return 0;
}

static size_t read_next_avi_frame(FILE *fp, uint8_t *buf, size_t cap, bool *eof)
{
    while (1) {
        long cur = ftell(fp);
        if (s_avi_movi_end > 0 && cur >= (long)s_avi_movi_end) {
            if (eof) *eof = true;
            return 0;
        }
        uint8_t ch[8];
        if (fread(ch, 1, 8, fp) != 8) {
            if (eof) *eof = true;
            return 0;
        }
        uint32_t sz = rd_le32(ch + 4);
        long pad = (long)(sz & 1u);

        if (memcmp(ch, "idx1", 4) == 0) {
            if (eof) *eof = true;
            return 0;
        }
        if ((memcmp(ch, "00dc", 4) == 0 || memcmp(ch, "00db", 4) == 0) && sz > 4 && sz <= cap) {
            if (fread(buf, 1, sz, fp) != sz) {
                if (eof) *eof = true;
                return 0;
            }
            if (pad) fseek(fp, pad, SEEK_CUR);
            return sz;
        }
        if (memcmp(ch, "LIST", 4) == 0) {
            uint8_t lt[4];
            if (fread(lt, 1, 4, fp) != 4) {
                if (eof) *eof = true;
                return 0;
            }
            continue;
        }
        fseek(fp, (long)sz + pad, SEEK_CUR);
    }
}

uint32_t bt_media_video_next_frame(uint16_t *dst_rgb565, int dst_w, int dst_h, bool *eof)
{
    if (eof) *eof = false;
    if (!s_vid_fp || !s_vid_buf || !dst_rgb565 || dst_w <= 0 || dst_h <= 0) {
        if (eof) *eof = true;
        return 0;
    }
    bool at_eof = false;
    size_t flen = (s_vid_type == BT_MEDIA_AVI)
        ? read_next_avi_frame(s_vid_fp, s_vid_buf, BT_MEDIA_MAX_FRAME_SZ, &at_eof)
        : read_next_mjpeg_frame(s_vid_fp, s_vid_buf, BT_MEDIA_MAX_FRAME_SZ, &at_eof);
    if (at_eof || flen < 4) {
        if (eof) *eof = true;
        return 0;
    }
    decode_jpeg_mem(s_vid_buf, flen, dst_rgb565, dst_w, dst_h);
    return s_vid_delay_ms;
}

void bt_media_video_close(void)
{
    if (s_vid_fp) {
        fclose(s_vid_fp);
        s_vid_fp = NULL;
    }
    if (s_vid_buf) {
        free(s_vid_buf);
        s_vid_buf = NULL;
    }
    s_vid_type = BT_MEDIA_NONE;
    s_avi_movi_end = 0;
}
