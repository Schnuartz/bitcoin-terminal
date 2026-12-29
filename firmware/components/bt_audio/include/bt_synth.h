#ifndef BT_SYNTH_H
#define BT_SYNTH_H

#include "bt_types.h"
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_AUDIO_SAMPLE_RATE 16000
#define BT_SYNTH_MAX_SAMPLES 16000 /* up to 1.0 s mono 16-bit */

/**
 * Synthesize a warm, smooth 16-bit mono PCM chime into `out_pcm`.
 * Applies soft sine + subtle second harmonic + smooth attack/release envelope.
 * Volume scales 0..100 cleanly with clipping protection.
 * Returns number of samples written.
 */
size_t bt_synth_render(bt_sound_id_t id, uint8_t volume_pct, int16_t *out_pcm, size_t max_samples);

/**
 * Return nominal sample count for a given sound ID (useful for sizing buffers & tests).
 */
size_t bt_synth_duration_samples(bt_sound_id_t id);

#ifdef __cplusplus
}
#endif

#endif /* BT_SYNTH_H */
