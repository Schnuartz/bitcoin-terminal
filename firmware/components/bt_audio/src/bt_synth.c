#include "bt_synth.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct {
    float freq_hz;
    float start_ms;
    float dur_ms;
    float gain;
    float harmonic2; /* gentle warmth */
} note_t;

size_t bt_synth_duration_samples(bt_sound_id_t id)
{
    switch (id) {
        case BT_SOUND_NEW_BLOCK:        return (size_t)(BT_AUDIO_SAMPLE_RATE * 0.62f);
        case BT_SOUND_PRICE_ALERT_UP:   return (size_t)(BT_AUDIO_SAMPLE_RATE * 0.68f);
        case BT_SOUND_PRICE_ALERT_DOWN: return (size_t)(BT_AUDIO_SAMPLE_RATE * 0.68f);
        case BT_SOUND_BITAXE_WARN:      return (size_t)(BT_AUDIO_SAMPLE_RATE * 0.48f);
        case BT_SOUND_TOUCH_CLICK:      return (size_t)(BT_AUDIO_SAMPLE_RATE * 0.012f);
        default:                        return 0;
    }
}

size_t bt_synth_render(bt_sound_id_t id, uint8_t volume_pct, int16_t *out_pcm, size_t max_samples)
{
    if (!out_pcm || max_samples == 0 || id == BT_SOUND_NONE || id >= BT_SOUND_COUNT) {
        return 0;
    }
    size_t count = bt_synth_duration_samples(id);
    if (count > max_samples) count = max_samples;
    if (count > BT_SYNTH_MAX_SAMPLES) count = BT_SYNTH_MAX_SAMPLES;
    if (volume_pct == 0) {
        memset(out_pcm, 0, count * sizeof(int16_t));
        return count;
    }

    float vol = (float)(volume_pct > 100 ? 100 : volume_pct) / 100.0f;
    vol = vol * vol * 0.85f + vol * 0.15f;

    static const note_t n_block[] = {
        { 523.25f,   0.0f, 360.0f, 0.55f, 0.16f }, /* C5 warm */
        { 783.99f, 150.0f, 440.0f, 0.50f, 0.12f }, /* G5 fifth */
    };
    static const note_t n_up[] = {
        { 523.25f,   0.0f, 220.0f, 0.48f, 0.14f }, /* C5 */
        { 659.25f, 130.0f, 240.0f, 0.50f, 0.14f }, /* E5 */
        { 783.99f, 260.0f, 390.0f, 0.56f, 0.16f }, /* G5 */
    };
    static const note_t n_down[] = {
        { 659.25f,   0.0f, 220.0f, 0.48f, 0.14f }, /* E5 */
        { 523.25f, 130.0f, 240.0f, 0.48f, 0.12f }, /* C5 */
        { 392.00f, 260.0f, 390.0f, 0.54f, 0.14f }, /* G4 */
    };
    static const note_t n_warn[] = {
        { 440.00f,   0.0f, 150.0f, 0.48f, 0.18f }, /* A4 */
        { 440.00f, 220.0f, 220.0f, 0.52f, 0.18f }, /* A4 */
    };
    static const note_t n_click[] = {
        { 1480.0f,   0.0f,  10.0f, 0.24f, 0.05f }, /* tactile crisp tick */
    };

    const note_t *notes = NULL;
    size_t nnotes = 0;
    switch (id) {
        case BT_SOUND_NEW_BLOCK:        notes = n_block; nnotes = 2; break;
        case BT_SOUND_PRICE_ALERT_UP:   notes = n_up;    nnotes = 3; break;
        case BT_SOUND_PRICE_ALERT_DOWN: notes = n_down;  nnotes = 3; break;
        case BT_SOUND_BITAXE_WARN:      notes = n_warn;  nnotes = 2; break;
        case BT_SOUND_TOUCH_CLICK:      notes = n_click; nnotes = 1; break;
        default: return 0;
    }

    for (size_t i = 0; i < count; i++) {
        float t_ms = ((float)i * 1000.0f) / (float)BT_AUDIO_SAMPLE_RATE;
        float acc = 0.0f;
        for (size_t k = 0; k < nnotes; k++) {
            const note_t *n = &notes[k];
            if (t_ms < n->start_ms || t_ms >= n->start_ms + n->dur_ms) continue;
            float local_ms = t_ms - n->start_ms;
            float local_s = local_ms / 1000.0f;
            float norm = local_ms / n->dur_ms;
            float attack_norm = (n->dur_ms < 20.0f) ? 0.15f : 0.06f;
            float env = (norm < attack_norm)
                ? 0.5f * (1.0f - cosf((float)M_PI * (norm / attack_norm)))
                : expf(-3.8f * (norm - attack_norm));
            if (norm > 0.90f) {
                env *= (1.0f - norm) / 0.10f;
            }
            float w = sinf(2.0f * (float)M_PI * n->freq_hz * local_s);
            if (n->harmonic2 > 0.0f) {
                w += n->harmonic2 * sinf(4.0f * (float)M_PI * n->freq_hz * local_s);
            }
            acc += w * env * n->gain;
        }
        acc *= vol;
        if (acc > 0.95f || acc < -0.95f) acc = tanhf(acc);
        int32_t s = (int32_t)lrintf(acc * 28000.0f);
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        out_pcm[i] = (int16_t)s;
    }

    return count;
}
