#pragma once

/*
 * What the session's files share and nothing else may use: the job a request
 * carries in, the one state block behind the lock, and the few helpers the
 * job runners call back into. The public interface is atproto/session.h.
 *
 * session.c owns the worker thread, the lock, init and the queue;
 * session_auth.c signs in and out; session_colibri.c reads Spaces, channels
 * and messages and sends. Each holds the runner (off the frame loop, Wolfram
 * only) and the begin_ call (on it) for its jobs.
 */

#include "cache/oauth_store.h"
#include "atproto/readqueue.h"
#include "atproto/session.h"
#include "atproto/oauth_code.h"
#include "atproto/oauth_port.h"
#include "atproto/colibri.h"
#include "cache/colibri_cache.h"
#include "cache/session_store.h"
#include "util/clock.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/rng.h"
#include "util/user.h"

#ifdef MURMUR_HAS_WOLFRAM
#include <wolfram/agent.h>
#include <wolfram/failure.h>
#include <wolfram/oauth_pairing.h>
#include <wolfram/session.h>
#include <wolfram/tid.h>
#include <wolfram/time.h>
#include <wolfram/xrpc.h>
#endif

#include <SDL.h>
#include <cJSON.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* What a job carries in. Copied out of the request under the lock so the
 * worker never reads a buffer the main thread might be rewriting. */
typedef struct {
    char service[MURMUR_SERVICE_MAX];
    char identifier[MURMUR_IDENTIFIER_MAX];
    char password[MURMUR_PASSWORD_MAX];

    /* Colibri jobs: the Space DID (channels) or channel space-ref
     * (messages, send), and the text being sent. */
    char target[MURMUR_SPACE_REF_MAX];
    char text[MURMUR_MESSAGE_TEXT_MAX];
} murmur_job_input;

typedef struct {
    bool initialised;

    /* Set once at init and read-only afterwards, so no locking. */
    char ca_path[MURMUR_PATH_MAX];
    bool have_ca;
    const char *blocker;

    SDL_mutex *lock;
    SDL_cond *wake;
    SDL_Thread *thread;
    bool stop;

    murmur_job_kind pending;
    murmur_job_input input;

    bool busy;
    bool have_result;
    murmur_job_result result;

    /* Published by the worker, read by the UI. Guarded by `lock`. */
    murmur_auth_state state;
    /* What `state` was before the in-flight request set it to WORKING. A job
     * that fails leaves it alone, so a failed refresh does not sign the user
     * out and a failed sign-in does not claim they are signed in. */
    murmur_auth_state resting_state;
    char handle[MURMUR_HANDLE_MAX];
    char did[MURMUR_DID_MAX];
    char service[MURMUR_SERVICE_MAX];
    char pair_url[MURMUR_OAUTH_URL_MAX];
    char pair_code[MURMUR_OAUTH_CODE_MAX];

    /* Console OAuth. The user is read once at start; the flags and strings
     * are guarded by `lock`, and `oauth_active` is the worker's. */
    uint32_t user;    /* 0 when it could not be read: no OAuth then */
    bool oauth_ready; /* a backend is installed and took the TLS settings */
    bool oauth_active; /* the agent is an OAuth one: never write session.dat */
    bool oauth_cancel;
    char oauth_url[MURMUR_OAUTH_AUTH_URL_MAX];
    char oauth_match[MURMUR_OAUTH_MATCH_SIZE];
    char oauth_note[MURMUR_MESSAGE_MAX];
    char oauth_typed[MURMUR_OAUTH_MANUAL_MAX];

    /* Colibri, published by the worker and drawn by the screens. Guarded by
     * `lock`. Each is one window: opening another Space or channel replaces
     * it (from the cache first, then the network). */
    murmur_space_list spaces;
    murmur_channel_list channels;
    murmur_message_list messages;

    /* Read cursors waiting to be written, and whose they are, guarded by
     * `lock`. Not jobs: they never make the session busy, and a job waiting
     * goes first. */
    murmur_readqueue reads;
    char read_account[MURMUR_DID_MAX];
    bool read_in_flight;

    /* Worker-only: where the account's space repos live, from
     * polyfill.getStatus. Asked once per sign-in, again on a host mismatch. */
    wf_colibri_host_mode host_mode;
    bool host_mode_known;

    /* Worker-only: the last message that was not confirmed as sent. Sending
     * the same words to the same channel again reuses its record key, so a
     * write whose answer was lost cannot become two messages. */
    struct {
        char account[MURMUR_DID_MAX];
        char channel[MURMUR_SPACE_REF_MAX];
        char text[MURMUR_MESSAGE_TEXT_MAX];
        char rkey[32];
        char created_at[40];
    } unsent;

#ifdef MURMUR_HAS_WOLFRAM
    /* Owned by the worker while a job runs; only touched off-thread when idle. */
    wf_agent *wf;
#endif
} murmur_session_core;

extern murmur_session_core g_session;

/* session_oauth.c. None of these needs Wolfram, so the host tests run them. */
void murmur_session_run_console_oauth(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state);
/* True when there was an OAuth session to resume, whatever came of it. */
bool murmur_session_resume_oauth(murmur_job_result *r, murmur_auth_state *state);
/* Removes this user's OAuth session. Returns false unless revocation is
 * confirmed or there was none; *erased is false if a session file may remain. */
bool murmur_session_forget_oauth(bool *erased);
/* The same, before a new sign-in: one that cannot be read is kept instead. */
bool murmur_session_replace_oauth(murmur_oauth_kept *kept, bool *erased);
void murmur_session_say_oauth_kept(murmur_job_result *r, murmur_oauth_kept kept);
/* What a password sign-in has to add about saving and the session it replaced. */
void murmur_session_say_signed_in(murmur_job_result *r, bool saved, bool erased,
                                  bool revoked);
#define MURMUR_NOT_ERASED \
   "A sign-in could not be erased and may return: see the README."
/* Give the backend the TLS settings; called once, from init. */
void murmur_session_configure_oauth(void);
/* Sign-out's half for the app-password store: from an OAuth session, another
 * account's saved password session is left alone. */
void murmur_session_clear_password_store(murmur_job_result *r);

/* Core, for the runners. */
void murmur_session_set_message(murmur_job_result *r, const char *fmt, ...)
   __attribute__((format(printf, 2, 3)));
bool murmur_session_submit(murmur_job_kind kind, const murmur_job_input *in);

#ifdef MURMUR_HAS_WOLFRAM
void murmur_session_describe_failure(murmur_job_result *r, wf_status status, murmur_job_kind kind);
bool murmur_session_publish(void);

/* session_auth.c */
void murmur_session_run_login(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state);
void murmur_session_run_oauth(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state);
void murmur_session_run_resume(murmur_job_result *r, murmur_auth_state *state);
void murmur_session_run_logout(murmur_job_result *r, murmur_auth_state *state);
void murmur_session_teardown_agent(void);

/* session_colibri.c */
void murmur_session_run_spaces(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state);
void murmur_session_run_channels(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state);
void murmur_session_run_messages(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state);
void murmur_session_run_send(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state);
bool murmur_session_run_read(const char *channel, const char *cursor);
#endif
