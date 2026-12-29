#include "bt_ui_screens.h"
#include "bt_ui_theme.h"
#include "bt_format.h"
#include "bt_state.h"
#include "bt_chart_cache.h"
#include "bt_net_service.h"
#include "bt_audio.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define LOADING_WAVE_PTS 48

static lv_obj_t *s_scr = NULL;
static lv_obj_t *s_tf_btns[BT_TF_COUNT] = { 0 };
static lv_obj_t *s_price_lbl = NULL;
static lv_obj_t *s_delta_lbl = NULL;
static lv_obj_t *s_chart = NULL;
static lv_chart_series_t *s_ser = NULL;
static lv_obj_t *s_y_lbl[4] = { 0 };
static lv_obj_t *s_x_lbl[5] = { 0 };
static lv_obj_t *s_load_badge = NULL;
static lv_obj_t *s_load_badge_lbl = NULL;

/* Smooth point-to-point curve morph animation state (60 fps ease-out) */
static int32_t s_from_pts[BT_CHART_MAX_POINTS];
static int32_t s_to_pts[BT_CHART_MAX_POINTS];
static int32_t s_cur_pts[BT_CHART_MAX_POINTS];
static uint16_t s_pt_count = 0;

static float s_from_y_lo = 0.0f, s_from_y_hi = 1000.0f;
static float s_to_y_lo = 0.0f,   s_to_y_hi = 1000.0f;
static float s_cur_y_lo = 0.0f,  s_cur_y_hi = 1000.0f;

static float s_from_delta = 0.0f, s_to_delta = 0.0f, s_cur_delta = 0.0f;
static lv_color_t s_from_col;
static lv_color_t s_to_col;
static lv_color_t s_cur_col;

static bool s_has_curve = false;
static bool s_morph_running = false;
static bool s_loading = false;
static bt_timeframe_t s_displayed_tf = (bt_timeframe_t)255;
static bt_currency_t s_displayed_cur = (bt_currency_t)255;
static bt_timeframe_t s_pending_tf = BT_TF_24H;
static bt_currency_t s_pending_cur = BT_CUR_EUR;

/* Lightweight fingerprint of last committed target curve to avoid redundant restarts */
static uint16_t s_fp_count = 0;
static float s_fp_first = 0.0f, s_fp_last = 0.0f, s_fp_min = 0.0f, s_fp_max = 0.0f, s_fp_delta = 0.0f;
static int64_t s_fp_ts0 = 0, s_fp_ts_last = 0;

/* Smooth spot price roll animation state */
static double s_price_from = 0.0, s_price_to = 0.0, s_price_cur = 0.0;
static bt_currency_t s_price_cur_id = (bt_currency_t)255;
static bool s_price_has_val = false;

/* Static scratch buffers (zero malloc on LVGL touch path!) */
static bt_settings_t s_click_cfg;
static bt_chart_data_t s_click_chart;

static const char *s_tf_txt[BT_TF_COUNT] = { "24H", "3D", "5D", "1W", "1M", "1Y", "Live" };

/* ----------------------------------------------------------------------------
 * Helpers: Y-axis & X-axis & Delta label formatting
 * ---------------------------------------------------------------------------- */

static void compute_padded_range(float mn, float mx, float *out_lo, float *out_hi)
{
    float pad = (mx - mn) * 0.08f;
    if (pad < 10.0f) pad = 10.0f;
    *out_lo = mn - pad;
    *out_hi = mx + pad;
}

static void update_y_labels(float y_lo, float y_hi, bt_currency_t cur, bool dimmed)
{
    char pb[32];
    for (int i = 0; i < 4; i++) {
        if (!s_y_lbl[i]) continue;
        if (dimmed) {
            lv_label_set_text(s_y_lbl[i], "--");
            lv_obj_set_style_text_color(s_y_lbl[i], bt_col(BT_COL_TEXT_MUT), 0);
        } else {
            float val = y_hi - (y_hi - y_lo) * ((float)i / 3.0f);
            bt_fmt_price(val, cur, false, pb, sizeof(pb));
            lv_label_set_text(s_y_lbl[i], pb);
            lv_obj_set_style_text_color(s_y_lbl[i], bt_col(BT_COL_TEXT_DIM), 0);
        }
    }
}

static void update_x_labels_from_chart(const bt_chart_data_t *chart, int utc_offset_min)
{
    if (!chart || !chart->valid || chart->count < 2) {
        for (int i = 0; i < 5; i++) {
            if (s_x_lbl[i]) lv_label_set_text(s_x_lbl[i], "");
        }
        return;
    }

    /* Always format using chart->timeframe (NEVER cfg->chart_timeframe!) so labels never mismatch */
    bt_timeframe_t tf = chart->timeframe;
    for (int i = 0; i < 5; i++) {
        if (!s_x_lbl[i]) continue;
        int idx = (i * ((int)chart->count - 1)) / 4;
        char hhmm[12], ds[32], buf[20];
        int hh, mm, mo, da, yr;
        bt_ui_format_clock_now(chart->timestamps[idx], utc_offset_min,
                               false, hhmm, sizeof(hhmm), ds, sizeof(ds),
                               &hh, &mm, &mo, &da, &yr);
        if (tf == BT_TF_1Y) {
            snprintf(buf, sizeof(buf), "%02d.%02d.%02d", da, mo, yr % 100);
            lv_label_set_text(s_x_lbl[i], buf);
        } else if (tf == BT_TF_1W || tf == BT_TF_1M) {
            snprintf(buf, sizeof(buf), "%02d.%02d", da, mo);
            lv_label_set_text(s_x_lbl[i], buf);
        } else {
            lv_label_set_text(s_x_lbl[i], hhmm);
        }
    }
}

static void set_delta_display(float delta, lv_color_t col)
{
    if (!s_delta_lbl) return;
    char db[16];
    bt_fmt_pct(delta, db, sizeof(db));
    lv_obj_set_style_text_font(s_delta_lbl, BT_FONT_XL, 0);
    lv_obj_set_pos(s_delta_lbl, 682, 36);
    lv_label_set_text(s_delta_lbl, db);
    lv_obj_set_style_text_color(s_delta_lbl, col, 0);
}

/* ----------------------------------------------------------------------------
 * Smooth live spot price animation (220ms ease-out)
 * ---------------------------------------------------------------------------- */

static void price_anim_exec_cb(void *var, int32_t v)
{
    (void)var;
    if (!s_price_lbl) return;
    double t = (double)v / 1000.0;
    s_price_cur = s_price_from + (s_price_to - s_price_from) * t;
    char pb[32];
    bt_fmt_price(s_price_cur, s_price_cur_id, true, pb, sizeof(pb));
    lv_label_set_text(s_price_lbl, pb);
}

static void update_spot_price_smooth(double price, bt_currency_t cur)
{
    if (!s_price_lbl) return;
    if (!isfinite(price) || price <= 0.0) {
        lv_anim_delete(s_price_lbl, price_anim_exec_cb);
        s_price_has_val = false;
        s_price_cur_id = cur;
        lv_label_set_text(s_price_lbl, "--");
        return;
    }

    if (!s_price_has_val || s_price_cur_id != cur) {
        lv_anim_delete(s_price_lbl, price_anim_exec_cb);
        s_price_has_val = true;
        s_price_cur_id = cur;
        s_price_from = price;
        s_price_to = price;
        s_price_cur = price;
        char pb[32];
        bt_fmt_price(price, cur, true, pb, sizeof(pb));
        lv_label_set_text(s_price_lbl, pb);
        return;
    }

    if (fabs(price - s_price_to) < 0.5) return;

    lv_anim_delete(s_price_lbl, price_anim_exec_cb);
    s_price_from = s_price_cur;
    s_price_to = price;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_price_lbl);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, price_anim_exec_cb);
    lv_anim_start(&a);
}

/* ----------------------------------------------------------------------------
 * Cold-miss traveling loading wave animation (60 fps subtle amber sine pulse)
 * ---------------------------------------------------------------------------- */

static void render_loading_wave_frame(int32_t deg)
{
    if (!s_chart || !s_ser || !s_loading) return;
    float phase = ((float)deg * (float)M_PI) / 180.0f;

    for (uint16_t i = 0; i < LOADING_WAVE_PTS; i++) {
        float x = (float)i / (float)(LOADING_WAVE_PTS - 1);
        float env = sinf(x * (float)M_PI); /* smooth zero-taper at edges */
        float w = sinf(x * 7.8f - phase) * 82.0f + sinf(x * 15.6f - phase * 1.5f) * 26.0f;
        int32_t y = (int32_t)(500.0f + w * env);
        s_cur_pts[i] = y;
        lv_chart_set_value_by_id(s_chart, s_ser, i, y);
    }
    lv_chart_refresh(s_chart);
}

static void loading_wave_exec_cb(void *var, int32_t v)
{
    (void)var;
    render_loading_wave_frame(v);
}

static void morph_anim_exec_cb(void *var, int32_t v);

static void enter_loading_state(bt_timeframe_t tf, bt_currency_t cur)
{
    if (!s_chart || !s_ser) return;

    bool already_same = s_loading && (s_pending_tf == tf) && (s_pending_cur == cur);
    s_pending_tf = tf;
    s_pending_cur = cur;
    s_displayed_tf = (bt_timeframe_t)255;
    s_displayed_cur = (bt_currency_t)255;
    s_fp_count = 0;

    /* Clear stale delta & axes immediately (NEVER show old timeframe data!) */
    if (s_delta_lbl) {
        char buf[24];
        snprintf(buf, sizeof(buf), "Lade %s", s_tf_txt[(unsigned)tf < BT_TF_COUNT ? tf : 0]);
        lv_obj_set_style_text_font(s_delta_lbl, BT_FONT_MD, 0);
        lv_obj_set_pos(s_delta_lbl, 682, 41);
        lv_label_set_text(s_delta_lbl, buf);
        lv_obj_set_style_text_color(s_delta_lbl, bt_col(BT_COL_AMBER), 0);
    }
    if (s_load_badge && s_load_badge_lbl) {
        char msg[40];
        snprintf(msg, sizeof(msg), "Lade %s Kursdaten...", s_tf_txt[(unsigned)tf < BT_TF_COUNT ? tf : 0]);
        lv_label_set_text(s_load_badge_lbl, msg);
        lv_obj_clear_flag(s_load_badge, LV_OBJ_FLAG_HIDDEN);
    }

    update_y_labels(0.0f, 1000.0f, cur, true);
    update_x_labels_from_chart(NULL, 0);

    if (already_same) return;

    lv_anim_delete(s_chart, morph_anim_exec_cb);
    lv_anim_delete(s_chart, loading_wave_exec_cb);
    s_morph_running = false;
    s_loading = true;
    s_pt_count = LOADING_WAVE_PTS;
    s_cur_y_lo = 0.0f;
    s_cur_y_hi = 1000.0f;
    s_cur_col = bt_col(BT_COL_AMBER);
    s_cur_delta = 0.0f;

    lv_chart_set_point_count(s_chart, LOADING_WAVE_PTS);
    lv_chart_set_axis_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    lv_chart_set_series_color(s_chart, s_ser, s_cur_col);
    render_loading_wave_frame(0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_chart);
    lv_anim_set_values(&a, 0, 360);
    lv_anim_set_duration(&a, 1150);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_exec_cb(&a, loading_wave_exec_cb);
    lv_anim_start(&a);
}

/* ----------------------------------------------------------------------------
 * Smooth 320ms Ease-Out Point-to-Point Curve Morph Animation
 * ---------------------------------------------------------------------------- */

static void apply_morph_progress(int32_t v)
{
    if (!s_chart || !s_ser || s_pt_count < 2) return;
    if (v < 0) v = 0;
    if (v > 1000) v = 1000;

    float t = (float)v / 1000.0f;
    s_cur_y_lo = s_from_y_lo + (s_to_y_lo - s_from_y_lo) * t;
    s_cur_y_hi = s_from_y_hi + (s_to_y_hi - s_from_y_hi) * t;
    s_cur_delta = s_from_delta + (s_to_delta - s_from_delta) * t;

    uint8_t mix_opa = (uint8_t)((v * 255) / 1000);
    s_cur_col = lv_color_mix(s_to_col, s_from_col, mix_opa);

    lv_chart_set_axis_range(s_chart, LV_CHART_AXIS_PRIMARY_Y,
                            (int32_t)s_cur_y_lo, (int32_t)s_cur_y_hi);
    lv_chart_set_series_color(s_chart, s_ser, s_cur_col);

    for (uint16_t i = 0; i < s_pt_count; i++) {
        int32_t val = s_from_pts[i] + (int32_t)(((int64_t)(s_to_pts[i] - s_from_pts[i]) * v) / 1000LL);
        s_cur_pts[i] = val;
        lv_chart_set_value_by_id(s_chart, s_ser, i, val);
    }
    lv_chart_refresh(s_chart);

    set_delta_display(s_cur_delta, s_cur_col);
    if (v == 1000 || (v % 100) < 35) {
        update_y_labels(s_cur_y_lo, s_cur_y_hi, s_displayed_cur, false);
    }
}

static void morph_anim_exec_cb(void *var, int32_t v)
{
    (void)var;
    apply_morph_progress(v);
}

static void morph_anim_done_cb(lv_anim_t *a)
{
    (void)a;
    s_morph_running = false;
    apply_morph_progress(1000);
}

/* Resample src[0..src_n-1] linearly into dst[0..dst_n-1] for seamless point-count transitions */
static void resample_i32(const int32_t *src, uint16_t src_n, int32_t *dst, uint16_t dst_n)
{
    if (src_n == 0 || dst_n == 0) return;
    if (src_n == dst_n) {
        memcpy(dst, src, (size_t)dst_n * sizeof(int32_t));
        return;
    }
    if (src_n == 1 || dst_n == 1) {
        for (uint16_t i = 0; i < dst_n; i++) dst[i] = src[0];
        return;
    }
    for (uint16_t i = 0; i < dst_n; i++) {
        float pos = ((float)i * (float)(src_n - 1)) / (float)(dst_n - 1);
        uint16_t idx0 = (uint16_t)pos;
        uint16_t idx1 = (idx0 + 1 < src_n) ? (uint16_t)(idx0 + 1) : idx0;
        float frac = pos - (float)idx0;
        dst[i] = (int32_t)((float)src[idx0] + ((float)src[idx1] - (float)src[idx0]) * frac);
    }
}

static void commit_chart_data(const bt_chart_data_t *chart, int utc_offset_min,
                              bool force_morph, uint32_t duration_ms)
{
    if (!s_chart || !s_ser || !chart || !chart->valid || chart->count < 2) return;

    uint16_t cnt = (chart->count > BT_CHART_MAX_POINTS) ? BT_CHART_MAX_POINTS : chart->count;
    bool was_loading = s_loading;
    bool tf_or_cur_changed = (chart->timeframe != s_displayed_tf) || (chart->currency != s_displayed_cur);

    /* Skip no-op redraws if identical curve is already displayed */
    if (!was_loading && !tf_or_cur_changed && !force_morph &&
        s_fp_count == cnt &&
        fabsf(s_fp_first - chart->prices[0]) < 0.05f &&
        fabsf(s_fp_last - chart->prices[cnt - 1]) < 0.05f &&
        fabsf(s_fp_min - chart->min_price) < 0.05f &&
        fabsf(s_fp_max - chart->max_price) < 0.05f &&
        fabsf(s_fp_delta - chart->delta_pct) < 0.005f &&
        s_fp_ts0 == chart->timestamps[0] &&
        s_fp_ts_last == chart->timestamps[cnt - 1]) {
        return;
    }

    float new_lo = 0.0f, new_hi = 0.0f;
    compute_padded_range(chart->min_price, chart->max_price, &new_lo, &new_hi);
    lv_color_t new_col = bt_col((chart->delta_pct >= 0.0f) ? BT_COL_GREEN : BT_COL_RED);

    /* Stop any active loading wave or in-flight morph and capture exact current visual state */
    lv_anim_delete(s_chart, loading_wave_exec_cb);
    lv_anim_delete(s_chart, morph_anim_exec_cb);
    s_loading = false;
    if (s_load_badge) lv_obj_add_flag(s_load_badge, LV_OBJ_FLAG_HIDDEN);

    if (was_loading && s_pt_count >= 2) {
        /* Map normalized [0..1000] loading wave smoothly into new chart Y coordinates! */
        int32_t mapped_wave[LOADING_WAVE_PTS];
        float span_y = new_hi - new_lo;
        for (uint16_t i = 0; i < LOADING_WAVE_PTS; i++) {
            float norm = (float)s_cur_pts[i] / 1000.0f;
            mapped_wave[i] = (int32_t)(new_lo + norm * span_y);
        }
        resample_i32(mapped_wave, LOADING_WAVE_PTS, s_from_pts, cnt);
        s_from_y_lo = new_lo;
        s_from_y_hi = new_hi;
        s_from_delta = 0.0f;
        s_from_col = bt_col(BT_COL_AMBER);
    } else if (s_has_curve && s_pt_count >= 2) {
        /* Capture exact mid-flight curve (zero jump even on rapid 5D->3D->24H->1W->3D taps!) */
        resample_i32(s_cur_pts, s_pt_count, s_from_pts, cnt);
        s_from_y_lo = s_cur_y_lo;
        s_from_y_hi = s_cur_y_hi;
        s_from_delta = s_cur_delta;
        s_from_col = s_cur_col;
    } else {
        /* First curve ever: morph gracefully up from flat midpoint baseline */
        int32_t mid = (int32_t)((new_lo + new_hi) * 0.5f);
        for (uint16_t i = 0; i < cnt; i++) s_from_pts[i] = mid;
        s_from_y_lo = new_lo;
        s_from_y_hi = new_hi;
        s_from_delta = 0.0f;
        s_from_col = new_col;
    }

    for (uint16_t i = 0; i < cnt; i++) {
        s_to_pts[i] = (int32_t)chart->prices[i];
    }
    s_pt_count = cnt;
    s_to_y_lo = new_lo;
    s_to_y_hi = new_hi;
    s_to_delta = chart->delta_pct;
    s_to_col = new_col;
    s_has_curve = true;
    s_displayed_tf = chart->timeframe;
    s_displayed_cur = chart->currency;

    s_fp_count = cnt;
    s_fp_first = chart->prices[0];
    s_fp_last = chart->prices[cnt - 1];
    s_fp_min = chart->min_price;
    s_fp_max = chart->max_price;
    s_fp_delta = chart->delta_pct;
    s_fp_ts0 = chart->timestamps[0];
    s_fp_ts_last = chart->timestamps[cnt - 1];

    lv_chart_set_point_count(s_chart, cnt);
    update_x_labels_from_chart(chart, utc_offset_min);

    if (duration_ms == 0) {
        s_morph_running = false;
        apply_morph_progress(1000);
        return;
    }

    s_morph_running = true;
    apply_morph_progress(0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_chart);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, duration_ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, morph_anim_exec_cb);
    lv_anim_set_completed_cb(&a, morph_anim_done_cb);
    lv_anim_start(&a);
}

/* ----------------------------------------------------------------------------
 * Screen lifecycle & zero-blocking timeframe pill click handler
 * ---------------------------------------------------------------------------- */

void bt_scr_chart_on_enter(void)
{
    if (!s_chart || !s_ser || s_loading) return;
    if (!s_has_curve || s_pt_count < 2) return;

    /* Subtle entrance morph from calm midpoint line into current curve */
    lv_anim_delete(s_chart, morph_anim_exec_cb);
    int32_t mid = (int32_t)((s_to_y_lo + s_to_y_hi) * 0.5f);
    for (uint16_t i = 0; i < s_pt_count; i++) s_from_pts[i] = mid;
    s_from_y_lo = s_to_y_lo;
    s_from_y_hi = s_to_y_hi;
    s_from_delta = s_to_delta;
    s_from_col = s_to_col;

    s_morph_running = true;
    apply_morph_progress(0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_chart);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 340);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, morph_anim_exec_cb);
    lv_anim_set_completed_cb(&a, morph_anim_done_cb);
    lv_anim_start(&a);
}

void bt_scr_chart_select_tf(bt_timeframe_t tf)
{
    if ((unsigned)tf >= BT_TF_COUNT) return;

    bt_state_get_settings(&s_click_cfg);
    s_click_cfg.chart_timeframe = tf;
    bt_currency_t cur = s_click_cfg.currency;
    int utc_off = s_click_cfg.cities[0].utc_offset_min;

    /* Highlight tapped pill IMMEDIATELY on same LVGL frame */
    for (int i = 0; i < BT_TF_COUNT; i++) {
        bt_ui_set_pill_active(s_tf_btns[i], (bt_timeframe_t)i == tf);
    }

    /* Persist debounced setting (zero NVS flash stall on LVGL thread!) */
    bt_state_set_settings(&s_click_cfg, true);

    /* Instant cache lookup (< 0.2 ms!) with live spot price anchored */
    memset(&s_click_chart, 0, sizeof(s_click_chart));
    if (bt_net_service_select_chart(tf, cur, &s_click_chart)) {
        /* Case A — Instant Hit: write into state & start silky 320ms curve morph RIGHT NOW! */
        bt_state_t *st = bt_state_lock();
        st->chart = s_click_chart;
        double spot = st->price.valid ? st->price.price[cur] : 0.0;
        bt_state_unlock(false);

        if (spot > 0.0) update_spot_price_smooth(spot, cur);
        commit_chart_data(&s_click_chart, utc_off, false, 320);
    } else {
        /* Case B — Cold Cache Miss: NEVER show stale old curve/delta; launch smooth loading wave! */
        enter_loading_state(tf, cur);
    }
}

bool bt_scr_chart_is_loading(void)
{
    return s_loading;
}

bt_timeframe_t bt_scr_chart_displayed_tf(void)
{
    return s_displayed_tf;
}

static void on_tf_click(lv_event_t *e)
{
    bt_timeframe_t tf = (bt_timeframe_t)(intptr_t)lv_event_get_user_data(e);
    bt_audio_play(BT_SOUND_TOUCH_CLICK);
    bt_scr_chart_select_tf(tf);
}

lv_obj_t *bt_scr_chart_create(void)
{
    s_scr = bt_ui_make_screen();
    s_from_col = bt_col(BT_COL_GREEN);
    s_to_col = bt_col(BT_COL_GREEN);
    s_cur_col = bt_col(BT_COL_GREEN);

    /* Timeframe pill bar (7 pills: x = 24..466) */
    for (int i = 0; i < BT_TF_COUNT; i++) {
        s_tf_btns[i] = bt_ui_make_pill_btn(s_scr, s_tf_txt[i], 24 + i * 64, 34, 58, 34,
                                           i == BT_TF_24H, on_tf_click, (void *)(intptr_t)i);
    }

    s_price_lbl = bt_ui_make_label(s_scr, "89.420 EUR", BT_FONT_XXL, BT_COL_TEXT, 474, 34);
    lv_obj_set_width(s_price_lbl, 204);
    lv_obj_set_style_text_align(s_price_lbl, LV_TEXT_ALIGN_RIGHT, 0);

    s_delta_lbl = bt_ui_make_label(s_scr, "+2.8%", BT_FONT_XL, BT_COL_GREEN, 682, 36);
    lv_obj_set_width(s_delta_lbl, 94);
    lv_obj_set_style_text_align(s_delta_lbl, LV_TEXT_ALIGN_RIGHT, 0);

    /* Chart frame */
    lv_obj_t *frame = bt_ui_make_card(s_scr, 24, 80, 672, 356);
    bt_ui_add_brackets(frame, BT_COL_BRACKET, 14, 2);

    s_chart = lv_chart_create(frame);
    lv_obj_set_pos(s_chart, 8, 8);
    lv_obj_set_size(s_chart, 656, 340);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_div_line_count(s_chart, 5, 6);
    lv_chart_set_point_count(s_chart, 48);
    lv_obj_set_style_bg_opa(s_chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_chart, 0, 0);
    lv_obj_set_style_line_color(s_chart, bt_col(0x1E2530), LV_PART_MAIN);
    lv_obj_set_style_line_width(s_chart, 1, LV_PART_MAIN);
    lv_obj_set_style_size(s_chart, 0, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(s_chart, 3, LV_PART_ITEMS);
    lv_obj_set_style_pad_all(s_chart, 0, 0);

    s_ser = lv_chart_add_series(s_chart, bt_col(BT_COL_GREEN), LV_CHART_AXIS_PRIMARY_Y);

    /* Sleek cold-load status badge inside chart frame (hidden unless cold cache miss) */
    s_load_badge = lv_obj_create(frame);
    lv_obj_set_size(s_load_badge, 224, 30);
    lv_obj_align(s_load_badge, LV_ALIGN_TOP_MID, 0, 18);
    lv_obj_set_style_bg_color(s_load_badge, bt_col(BT_COL_CARD_HI), 0);
    lv_obj_set_style_bg_opa(s_load_badge, LV_OPA_90, 0);
    lv_obj_set_style_border_color(s_load_badge, bt_col(BT_COL_AMBER), 0);
    lv_obj_set_style_border_width(s_load_badge, 1, 0);
    lv_obj_set_style_radius(s_load_badge, 15, 0);
    lv_obj_set_style_pad_all(s_load_badge, 0, 0);
    lv_obj_clear_flag(s_load_badge, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_load_badge_lbl = lv_label_create(s_load_badge);
    lv_label_set_text(s_load_badge_lbl, "Lade Kursdaten...");
    lv_obj_set_style_text_font(s_load_badge_lbl, BT_FONT_SM, 0);
    lv_obj_set_style_text_color(s_load_badge_lbl, bt_col(BT_COL_AMBER), 0);
    lv_obj_center(s_load_badge_lbl);
    lv_obj_add_flag(s_load_badge, LV_OBJ_FLAG_HIDDEN);

    /* Right Y-axis labels */
    for (int i = 0; i < 4; i++) {
        s_y_lbl[i] = bt_ui_make_label(s_scr, "--", BT_FONT_SM, BT_COL_TEXT_DIM, 706, 88 + i * 106);
    }

    /* Bottom X-axis timestamps */
    for (int i = 0; i < 5; i++) {
        s_x_lbl[i] = bt_ui_make_label(s_scr, "", BT_FONT_XS, BT_COL_TEXT_MUT, 28 + i * 155, 446);
    }

    bt_ui_nav_attach_zones(s_scr);
    return s_scr;
}

void bt_scr_chart_refresh(const bt_state_t *st, const bt_settings_t *cfg)
{
    if (!s_scr || !st || !cfg) return;

    for (int i = 0; i < BT_TF_COUNT; i++) {
        bt_ui_set_pill_active(s_tf_btns[i], (bt_timeframe_t)i == cfg->chart_timeframe);
    }

    /* Always keep live spot price fresh & smoothly animated (even during cold chart loads!) */
    double spot = st->price.valid ? st->price.price[cfg->currency] : 0.0;
    update_spot_price_smooth(spot, cfg->currency);

    bool matches = st->chart.valid &&
                   st->chart.count >= 2 &&
                   st->chart.timeframe == cfg->chart_timeframe &&
                   st->chart.currency == cfg->currency;

    if (matches) {
        /* Smoothly keep curve tail & delta synced with latest spot price */
        bt_chart_data_t synced = st->chart;
        if (spot > 100.0) {
            int64_t ep = st->sys.now_epoch > 1000000LL ? st->sys.now_epoch : st->price.updated_epoch;
            bt_chart_anchor_live_price(&synced, spot, ep);
        }
        bool tf_changed = s_loading ||
                          (synced.timeframe != s_displayed_tf) ||
                          (synced.currency != s_displayed_cur);
        uint32_t dur = tf_changed ? 320u : 180u;
        commit_chart_data(&synced, cfg->cities[0].utc_offset_min, false, dur);
        return;
    }

    /* State chart does not match active (timeframe, currency) — try instant PSRAM cache first! */
    memset(&s_click_chart, 0, sizeof(s_click_chart));
    if (bt_net_service_select_chart(cfg->chart_timeframe, cfg->currency, &s_click_chart)) {
        bt_state_t *dst = bt_state_lock();
        dst->chart = s_click_chart;
        bt_state_unlock(false);
        commit_chart_data(&s_click_chart, cfg->cities[0].utc_offset_min, false, 320);
        return;
    }

    /* Cold cache miss: display clean loading wave & zero stale data until bt_chart_task delivers */
    enter_loading_state(cfg->chart_timeframe, cfg->currency);
}
