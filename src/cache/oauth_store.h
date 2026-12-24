#pragma once

/*
 * The OAuth session on the SD card: one file and one key in each Wii U user's
 * own folder (util/userdata.h), sealed the way the app-password session is (cache/session_store.h,
 * whose caveats apply here word for word).
 *
 * A rotated refresh token must never be lost, so a save writes a complete
 * temporary file before it touches the old one, and a load finishes a save
 * that a power cut interrupted.
 */

#include "atproto/oauth_port.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool murmur_oauth_store_save(const murmur_oauth_record *record);
/* All of these act on the current Wii U user's folder and nobody else's.
 * False, with `out` zeroed, when there is nothing readable. */
bool murmur_oauth_store_load(murmur_oauth_record *out);
bool murmur_oauth_store_exists(void);
/* Overwrite and remove. False if a session file may still be on the card. */
bool murmur_oauth_store_clear(void);

#ifdef __cplusplus
}
#endif
