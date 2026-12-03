#pragma once

/*
 * Spaces, channels and recent messages, kept on the SD card between runs.
 *
 * The point is a fast first frame: opening Murmur shows the Spaces list from
 * the card at once and refreshes it in the background, rather than staring
 * at "Loading..." while a cold PDS and the AppView wake up. A channel shows
 * its last-seen messages the same way.
 *
 * One small JSON file per thing, in the app's data directory:
 *
 *   colibri-spaces.json        the Spaces list
 *   colibri-ch-<hash>.json     one Space's channels
 *   colibri-msg-<hash>.json    one channel's last window of messages
 *
 * <hash> is FNV-1a of the Space DID or channel space-ref, because a space-ref
 * contains characters FAT32 will not take. Each file records the account DID
 * and its own key, and a load that does not match both is a miss, so a hash
 * collision or another account's leftovers can never be shown. Sign-out
 * deletes every file this module wrote.
 *
 * The cache is a convenience. Every failure is a miss or a logged warning,
 * never an error the person sees: the network copy is the truth.
 */

#include "atproto/colibri.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped when the file shape changes; an older file is a miss. */
#define MURMUR_COLIBRI_CACHE_VERSION 2 /* 2: media without its links */

bool murmur_colibri_cache_save_spaces(const char *account, const murmur_space_list *list);
bool murmur_colibri_cache_load_spaces(const char *account, murmur_space_list *out);

bool murmur_colibri_cache_save_channels(const char *account, const murmur_channel_list *list);
bool murmur_colibri_cache_load_channels(const char *account, const char *community,
                                        murmur_channel_list *out);

/* Messages keep their RFC 3339 stamps; ages are recomputed at `now` on load. */
bool murmur_colibri_cache_save_messages(const char *account, const murmur_message_list *list);
bool murmur_colibri_cache_load_messages(const char *account, const char *channel, int64_t now,
                                        murmur_message_list *out);

/* Remove every cache file. Called on sign-out. */
void murmur_colibri_cache_clear(void);

/* FNV-1a, 32-bit, for file names. Exposed for the tests. */
uint32_t murmur_colibri_cache_hash(const char *key);

#ifdef __cplusplus
}
#endif
