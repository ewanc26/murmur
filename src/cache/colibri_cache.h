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
 * The whole cache has a size budget (MURMUR_COLIBRI_CACHE_BUDGET_BYTES).
 * After each save, the least recently written cache files are deleted until
 * the total fits. Eviction matches this module's file names exactly, so it
 * can never touch the sign-in files, users/ or the entropy seed, which live
 * in the same directory.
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

/*
 * Total budget for every cache file together: 4 MiB.
 *
 * Derived from the bounded shapes in atproto/colibri.h, not measured: no
 * real-card figure exists yet (#51 asks for one, and that measurement is
 * still owed; revisit this number when it lands). The bounds are 48 Spaces,
 * 64 channels per Space and 60 messages per channel, with fixed field caps,
 * so one file's worst case is about 39 KiB for the Spaces list, about
 * 58 KiB for a channel list, and about 200 KiB for a message window before
 * media; media at every cap would pass the 512 KiB per-file read limit, so
 * a save over that limit is refused rather than written unreadable. Typical
 * files are far smaller: a channel list is a few KiB and a 60-message
 * window around 20 KiB. 4 MiB is eight files at the per-file limit, or the
 * Spaces list, every Space's channel list and roughly 180 typical message
 * windows. Ordinary use should never reach it; it exists so that visiting
 * channels for months, or another account's leftovers, cannot grow the
 * cache without limit.
 */
#define MURMUR_COLIBRI_CACHE_BUDGET_BYTES (4u * 1024u * 1024u)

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

/*
 * Delete least recently written cache files until their total is at most
 * `budget_bytes`, and return how many were deleted. Only files matching
 * this module's exact names count or can be deleted; the sign-in files,
 * users/ and the entropy seed are never touched. The save functions call
 * this with MURMUR_COLIBRI_CACHE_BUDGET_BYTES after each write; it is
 * exposed with a parameter for the tests.
 */
int murmur_colibri_cache_enforce_budget(uint64_t budget_bytes);

/* FNV-1a, 32-bit, for file names. Exposed for the tests. */
uint32_t murmur_colibri_cache_hash(const char *key);

#ifdef __cplusplus
}
#endif
