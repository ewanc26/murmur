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
#include "atproto/session.h"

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
/* Also true of a file that is there but will not open. */
bool murmur_oauth_store_present(void);
/* Overwrite and remove. False if any of the three files, the key included,
 * may still be on the card. */
bool murmur_oauth_store_clear(void);
/* Before a new sign-in: move a session that cannot be read, and its key, into a
 * kept folder (util/userdata.h). STUCK leaves it where it is, so nothing may be
 * saved over it. */
typedef enum {
   MURMUR_OAUTH_KEEP_NONE, /* nothing unreadable */
   MURMUR_OAUTH_KEEP_MOVED,
   MURMUR_OAUTH_KEEP_STUCK,
} murmur_oauth_kept;
murmur_oauth_kept murmur_oauth_store_keep_unreadable(void);
/* Erase one that cannot be read, key last. FAILED if any of the three is left;
 * the key stays while a session file does. REFUSED erases nothing. */
murmur_oauth_discard murmur_oauth_store_discard_unreadable(void);

#ifdef __cplusplus
}
#endif
