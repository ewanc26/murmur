#pragma once

/*
 * Per-user storage: which directory on the card belongs to the Wii U user who
 * is running Murmur.
 *
 * One console has several users and one SD card, so anything personal (the
 * app-password sign-in and its device key) lives under users/<n>/ in the data
 * directory. The entropy seed and the log are the installation's and stay
 * beside it, as does the channel cache, which is keyed by account. The OAuth
 * store keeps its files in the same folder (cache/oauth_store.h). The seed in
 * particular must never be copied per user, because two generators started from
 * one seed produce the same output.
 *
 * The directory number is Murmur's own. The console's user ID is written only
 * into the small owner file inside that directory, so no path, log line or
 * screen ever carries it.
 *
 * When the user cannot be identified there is no per-user directory at all:
 * murmur_user_path() fails, so nothing personal is read or written. A shared
 * fallback directory would hand one unidentified person's sign-in to the next.
 *
 * Files left by an older build in the data directory itself are moved to the
 * first user who runs a build with this in it, once. A sign-in whose owner
 * cannot be verified is not moved; see below.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A console holds 12 users; the rest is room for deleted and recreated ones. */
#define MURMUR_USERDATA_MAX_PROFILES 32

typedef enum {
   MURMUR_USERDATA_UNSET = 0, /* murmur_userdata_init() has not run */
   MURMUR_USERDATA_READY,
   MURMUR_USERDATA_NO_USER,    /* the console did not say who is playing */
   MURMUR_USERDATA_NO_STORAGE, /* no directory could be made or claimed */
} murmur_userdata_state;

/*
 * Choose this user's directory, creating it if needed, and adopt any files an
 * older build left behind. `user_id` is the console's persistent ID for the
 * current user, or 0 if it could not be read. Call once, before anything reads
 * a per-user file and before any other thread starts.
 */
murmur_userdata_state murmur_userdata_init(uint32_t user_id);

murmur_userdata_state murmur_userdata_status(void);

/* The directory number in use, or -1. Safe to show and to log. */
int murmur_userdata_profile(void);

/* murmur_data_path() for a file that belongs to the current user. */
bool murmur_user_path(char *out, size_t out_size, const char *rel);

/*
 * The older sign-in still in the data directory is wiped only when the claim,
 * read at that moment, names this user. If the claim cannot be read or written
 * the sign-in is left where it is, marked so it is not adopted automatically,
 * and only removing the marks by hand brings it back. The claim also records
 * what the session files held: one written since is never adopted or wiped.
 */
typedef enum {
   MURMUR_LEGACY_LEAVE = 0, /* none there, or it is someone else's */
   MURMUR_LEGACY_OWNED,     /* proven this user's: signing out wipes it */
   MURMUR_LEGACY_HELD,      /* owner unverified: left, and marked */
   MURMUR_LEGACY_UNSAFE,    /* owner unverified, and it could not be marked */
} murmur_legacy_signin;

/* For an explicit sign-out only: it marks an unverified sign-in. */
murmur_legacy_signin murmur_userdata_legacy_sign_out(void);

/* The older sign-in has been taken over or wiped, for good. */
void murmur_userdata_close_legacy_signin(void);

/* This user now has a sign-in of their own, so an older one still waiting must
 * not come back by itself if theirs is later cleared. */
void murmur_userdata_supersede_legacy(void);

/* An older sign-in is on the card and was not given to this user because it
 * could not be verified. Cheap: worked out at start-up and after sign-out. */
bool murmur_userdata_legacy_held(void);
void murmur_userdata_refresh_held(void);

/* An older sign-in this user has replaced could not be marked as such, so it
 * may be adopted again if theirs is later cleared. */
bool murmur_userdata_legacy_may_return(void);

/* This user's device.key may be the only one that opens an older session still
 * in the data directory, so clearing this user's sign-in must keep it. A key in
 * the data directory does not show otherwise: it may be somebody else's. */
bool murmur_userdata_key_seals_legacy(void);

/* Move these files from this user's folder into a new numbered folder inside
 * it, for material that cannot be shown to be safe to erase, with a copy of
 * `copy_only` (or NULL), which stays. Files that are not there are skipped.
 * False, with nothing erased, if they could not all be kept. */
bool murmur_userdata_keep_aside(const char *const *names, size_t count,
                               const char *copy_only);

/* This user's folder holds a session that was kept aside like that. */
bool murmur_userdata_has_kept(void);

/* Test seam: make the marks fail to write. */
void murmur_userdata_set_marks_fail_for_test(bool fail);

/* Test seam: replace rename() during adoption. NULL restores it. */
void murmur_userdata_set_rename_for_test(int (*fn)(const char *, const char *));

#ifdef __cplusplus
}
#endif
