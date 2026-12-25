#pragma once

/*
 * PDS session: sign in, resume, sign out, and the Colibri reads and writes
 * that need one.
 *
 * This is Cobalt's session layer cut down to what Murmur does. It sits behind
 * atproto/ and drives Wolfram rather than speaking XRPC itself.
 *
 * Everything here is asynchronous, and that is not a stylistic choice.
 * Wolfram's transport is blocking libcurl: a sign-in against a cold PDS can
 * take several seconds including DNS, the TLS handshake and the server's own
 * password hashing. Doing that on the frame loop would stop the app pumping
 * SDL events, and since SDL owns ProcUI on this platform (AGENTS.md §13), a
 * stalled event pump is a stalled ProcUI message queue -- the console would
 * sit on a frozen frame and refuse to go back to the Wii U Menu. So calls are
 * handed to a worker thread and the UI polls for the result while drawing.
 *
 * Usage from a screen:
 *
 *     if (murmur_session_begin_login(service, id, password)) {
 *        // draw a "signing in" state; keep calling murmur_session_poll()
 *     }
 *
 *     murmur_job_result result;
 *     if (murmur_session_poll(&result)) {
 *        // exactly one completion, once
 *     }
 */

#include "atproto/colibri.h"
#include "cache/session_store.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MURMUR_IDENTIFIER_MAX 256
#define MURMUR_PASSWORD_MAX   128
#define MURMUR_OAUTH_URL_MAX   512
#define MURMUR_OAUTH_CODE_MAX   64
#define MURMUR_MESSAGE_MAX    192

typedef enum {
   MURMUR_AUTH_SIGNED_OUT = 0,
   MURMUR_AUTH_WORKING,      /* a request is in flight */
   MURMUR_AUTH_SIGNED_IN,
} murmur_auth_state;

typedef enum {
   MURMUR_JOB_NONE = 0,
   MURMUR_JOB_LOGIN,
   MURMUR_JOB_OAUTH,
   MURMUR_JOB_RESUME,
   MURMUR_JOB_LOGOUT,
   MURMUR_JOB_SPACES,
   MURMUR_JOB_CHANNELS,
   MURMUR_JOB_MESSAGES,
   MURMUR_JOB_SEND,
   MURMUR_JOB_OAUTH_CONSOLE,
} murmur_job_kind;

typedef struct {
   murmur_job_kind kind;
   bool ok;
   /* Written for the user, not for a log: says what happened and what to do
    * about it. Empty on success. */
   char message[MURMUR_MESSAGE_MAX];
   /* The sign-in was refused over an unreadable QR-code sign-in that the user
    * may choose to erase: murmur_session_discard_oauth(). */
   bool can_discard;
} murmur_job_result;

/* Erase this Wii U user's unreadable QR-code sign-in files and nothing else,
 * only when the user has confirmed it. REFUSED erases nothing: it can be read,
 * a job is running, or it could not be checked. FAILED left a file behind. */
typedef enum {
   MURMUR_OAUTH_DISCARD_ERASED,
   MURMUR_OAUTH_DISCARD_REFUSED,
   MURMUR_OAUTH_DISCARD_FAILED,
} murmur_oauth_discard;
murmur_oauth_discard murmur_session_discard_oauth(void);

/*
 * Brings up the session layer: locates the bundled CA bundle and starts the
 * worker thread. Returns false if sign-in cannot work at all (no Wolfram, no
 * trust store, no entropy seed) -- the app still runs, and
 * murmur_session_blocker() says why.
 */
bool murmur_session_init(void);
void murmur_session_shutdown(void);

/* --- capability reporting, for the diagnostics screen --- */

bool murmur_session_available(void);
const char *murmur_session_blocker(void);
const char *murmur_session_ca_path(void);
bool murmur_session_threaded(void);

/* --- state --- */

murmur_auth_state murmur_session_state(void);
bool murmur_session_busy(void);

/* Empty strings rather than NULL when signed out, so callers can print them. */
const char *murmur_session_handle(void);
const char *murmur_session_did(void);
const char *murmur_session_service(void);
const char *murmur_session_pair_url(void);
const char *murmur_session_pair_code(void);

bool murmur_session_has_saved(void);

/* --- sign-in --- */

bool murmur_session_begin_login(const char *service, const char *identifier,
                                const char *password);
/* OAuth pairing through a hosted Wolfram OAuth node; `oauth_node` is the
 * node's URL, not the user's PDS. */
bool murmur_session_begin_oauth(const char *oauth_node, const char *handle);
bool murmur_session_begin_resume(void);
bool murmur_session_begin_logout(void);

/* --- console OAuth (session_oauth.c, docs/oauth.md) --- */

/* False unless this build has an OAuth backend (atproto/oauth_port.h). */
bool murmur_session_console_oauth_available(void);
bool murmur_session_begin_console_oauth(const char *handle);
/* The URL to show while a sign-in waits, its match code and anything to tell
 * the person meanwhile. Empty otherwise. */
const char *murmur_session_oauth_url(void);
const char *murmur_session_oauth_match(void);
const char *murmur_session_oauth_note(void);
void murmur_session_oauth_submit_code(const char *typed);
void murmur_session_oauth_cancel(void);

/* --- Colibri (session_colibri.c) --- */

/*
 * Each begin_ call first fills the shared list from the SD-card cache, when
 * the list on screen is not already that one, so the screen has something to
 * show at once; the fetch then replaces it. Returns false when a request is
 * already in flight (the cached copy is still loaded).
 */
bool murmur_session_begin_spaces(void);
bool murmur_session_begin_channels(const char *community_did);
bool murmur_session_begin_messages(const char *channel);
/* Send `text` to `channel`. On success the channel's messages are fetched
 * again in the same job, so the sent message appears as the AppView has it. */
bool murmur_session_begin_send(const char *channel, const char *text);
/* Tell Colibri `channel` has been read up to the placement `cursor`. Runs
 * quietly on the worker: no busy state, no result, failures only logged. False
 * when it could not be queued, so the caller may offer it again. */
bool murmur_session_queue_read(const char *channel, const char *cursor);

/*
 * The lists as last fetched or loaded. Never NULL. These are the worker's own
 * buffers: hold the session lock across every read, including the whole of a
 * draw.
 */
const murmur_space_list *murmur_session_spaces(void);
const murmur_channel_list *murmur_session_channels(void);
const murmur_message_list *murmur_session_messages(void);

/*
 * Guard for the shared lists above. The lock is never held across network
 * I/O, so a screen blocks on it for the length of a memcpy at worst. It is
 * reentrant (SDL mutexes are). Bracket the whole of update-and-draw.
 */
void murmur_session_lock(void);
void murmur_session_unlock(void);

/* True exactly once per completed request, handing back its outcome. Call it
 * every frame; it never blocks on the network. */
bool murmur_session_poll(murmur_job_result *out);

/* --- pure helpers (unit tested on the host, see tests/) --- */

/*
 * Turn what someone typed on a games console keyboard into a service URL:
 * trims surrounding whitespace, adds the https:// scheme when it is missing,
 * drops a trailing slash, and substitutes the default PDS for empty input.
 * Returns false (leaving `out` empty) if the result would not fit.
 */
bool murmur_session_normalise_service(const char *input, char *out, size_t out_size);

const char *murmur_session_default_service(void);
const char *murmur_session_entry_service(const char *typed);

#ifdef __cplusplus
}
#endif
