#pragma once

/*
 * The OAuth session on the SD card: one file and one key for each Wii U user
 * account, sealed the way the app-password session is (cache/session_store.h,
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

bool murmur_oauth_store_save(uint32_t user, const murmur_oauth_record *record);
/* False, with `out` zeroed, when there is nothing readable for `user`. */
bool murmur_oauth_store_load(uint32_t user, murmur_oauth_record *out);
bool murmur_oauth_store_exists(uint32_t user);
/* Overwrite and remove everything held for `user`, and nobody else. */
bool murmur_oauth_store_clear(uint32_t user);

#ifdef __cplusplus
}
#endif
