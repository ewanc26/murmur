#pragma once

/*
 * UI sound effects. SDL2_mixer is not in the Wii U toolchain, so the sounds are
 * synthesised once at start-up into small PCM buffers and mixed in a plain SDL
 * audio callback. Everything here is a harmless no-op until murmur_sound_init()
 * succeeds, so the host tests and a console with no usable audio stay silent
 * rather than failing.
 */

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
   MURMUR_SFX_MOVE = 0,
   MURMUR_SFX_SELECT,
   MURMUR_SFX_BACK,
   MURMUR_SFX_LIKE,
   MURMUR_SFX_REPOST,
   MURMUR_SFX_SENT,
   MURMUR_SFX_NOTICE,
   MURMUR_SFX_COUNT,
} murmur_sfx;

bool murmur_sound_init(void);
void murmur_sound_shutdown(void);
void murmur_sound_play(murmur_sfx sfx);

#ifdef __cplusplus
}
#endif
