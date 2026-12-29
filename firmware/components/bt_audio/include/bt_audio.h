#ifndef BT_AUDIO_H
#define BT_AUDIO_H

#include "bt_types.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize non-blocking FreeRTOS audio engine (ES8311 + speaker amp). */
bool bt_audio_init(void);

/** Enqueue a sound event (filtered through bt_sound_route settings & nightmode). */
void bt_audio_play(bt_sound_id_t id);

/** Force-play a sound bypassing nightmode/event toggles (used by Settings "Test" button). */
void bt_audio_test(bt_sound_id_t id);

/** Deinitialize audio engine. */
void bt_audio_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* BT_AUDIO_H */
