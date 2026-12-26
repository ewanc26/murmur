#include "atproto/session_internal.h"
#include "atproto/atproto.h"
#include "util/userdata.h"
#include "cache/oauth_store.h"
#include "util/threadprio.h"

/* Bundled by `make cacert` into romfs/. Without it curl cannot verify any
 * certificate on this platform — see tools/fetch_cacert.sh. */
#define CA_BUNDLE_FILE "cacert.pem"

#define DEFAULT_SERVICE "https://bsky.social"

murmur_session_core g_session;

/* --- pure helpers --- */

const char *
murmur_session_default_service(void)
{
   return DEFAULT_SERVICE;
}

/*
 * The host the app-password sign-in starts from. The PDS itself is discovered
 * from the handle, so this only needs to be somewhere to start: an empty field
 * means the default rather than a client with no host.
 */
const char *
murmur_session_entry_service(const char *typed)
{
   return (typed && typed[0]) ? typed : murmur_session_default_service();
}

static bool
is_space(char c)
{
   return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool
murmur_session_normalise_service(const char *input, char *out, size_t out_size)
{
   if (!out || out_size == 0) {
      return false;
   }
   out[0] = '\0';

   const char *begin = input ? input : "";
   while (*begin && is_space(*begin)) {
      begin++;
   }

   const char *end = begin + strlen(begin);
   /* Trailing slashes matter: Wolfram builds "<base>/xrpc/<nsid>", so a stray
    * one would produce a double slash that some PDS routers reject. */
   while (end > begin && (is_space(end[-1]) || end[-1] == '/')) {
      end--;
   }

   size_t len = (size_t) (end - begin);
   if (len == 0) {
      if (strlen(DEFAULT_SERVICE) >= out_size) {
         return false;
      }
      snprintf(out, out_size, "%s", DEFAULT_SERVICE);
      return true;
   }

   /* A scheme only counts if it comes before the first path separator, so
    * "example.com/pds://x" is treated as a bare host, not as a URL. */
   bool has_scheme = false;
   for (size_t i = 0; i + 2 < len; i++) {
      if (begin[i] == '/') {
         break;
      }
      if (begin[i] == ':' && begin[i + 1] == '/' && begin[i + 2] == '/') {
         has_scheme = true;
         break;
      }
   }

   const char *prefix = has_scheme ? "" : "https://";
   if (strlen(prefix) + len >= out_size) {
      return false;
   }

   snprintf(out, out_size, "%s%.*s", prefix, (int) len, begin);
   return true;
}

/* --- state accessors --- */

murmur_auth_state
murmur_session_state(void)
{
   if (!g_session.lock) {
      return MURMUR_AUTH_SIGNED_OUT;
   }
   SDL_LockMutex(g_session.lock);
   murmur_auth_state state = g_session.state;
   SDL_UnlockMutex(g_session.lock);
   return state;
}

bool
murmur_session_busy(void)
{
   if (!g_session.lock) {
      return false;
   }
   SDL_LockMutex(g_session.lock);
   bool busy = g_session.busy;
   SDL_UnlockMutex(g_session.lock);
   return busy;
}

/*
 * These hand back pointers into state the worker also writes, which is only
 * safe because the worker publishes them as whole strings under the lock (see
 * publish_session) and never edits them in place. A caller can therefore read a
 * frame-old value, but never a half-written one.
 */
const char *
murmur_session_handle(void)
{
   return g_session.handle;
}

const char *
murmur_session_did(void)
{
   return g_session.did;
}

const char *
murmur_session_pair_url(void)
{
   return g_session.pair_url;
}

const char *
murmur_session_pair_code(void)
{
   return g_session.pair_code;
}

const char *
murmur_session_service(void)
{
   return g_session.service[0] ? g_session.service : DEFAULT_SERVICE;
}

bool
murmur_session_available(void)
{
   return g_session.initialised && g_session.blocker == NULL;
}

const char *
murmur_session_blocker(void)
{
   return g_session.blocker;
}

const char *
murmur_session_ca_path(void)
{
   return g_session.have_ca ? g_session.ca_path : NULL;
}

bool
murmur_session_threaded(void)
{
   return g_session.thread != NULL;
}

bool
murmur_session_has_saved(void)
{
   return murmur_session_store_exists() ||
          (murmur_oauth_port_get() && murmur_oauth_store_exists());
}

/* --- the jobs themselves --- */

void
murmur_session_say_signed_in(murmur_job_result *r, bool saved, bool erased,
                             bool revoked)
{
   const char *unrevoked = revoked ? "" : " Earlier session not revoked: see account settings.";
   if (!saved) {
      /* Worth saying out loud rather than silently making the user retype
       * next boot. */
      murmur_session_set_message(r, "Signed in, but not saved to the SD card: sign in "
                                    "again next time.%s%s%s",
                                 erased ? "" : " ", erased ? "" : MURMUR_NOT_ERASED, unrevoked);
   } else if (!erased) {
      murmur_session_set_message(r, "Signed in. %s%s", MURMUR_NOT_ERASED, unrevoked);
   } else if (!revoked) {
      murmur_session_set_message(r, "Signed in. Your earlier session was not revoked: remove "
                                    "it in your account settings.");
   }
}

void
murmur_session_set_message(murmur_job_result *r, const char *fmt, ...)
{
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(r->message, sizeof(r->message), fmt, ap);
   va_end(ap);
}

#ifdef MURMUR_HAS_WOLFRAM

/*
 * What kind of failure it was is Wolfram's call (wf_failure_classify, shared with
 * the other clients); the wording is Murmur's. Each message names the most
 * likely cause and what to try. run_login additionally prepends the server's
 * message via wf_agent_last_error.
 */
void
murmur_session_describe_failure(murmur_job_result *r, wf_status status, murmur_job_kind kind)
{
   if (status == WF_ERR_ALLOC) {
      murmur_session_set_message(r, "Out of memory.");
      return;
   }
   switch (wf_failure_classify(status, 0, NULL)) {
      case WF_FAIL_NETWORK:
      case WF_FAIL_TLS:
         murmur_session_set_message(r, "Could not reach the server. Check the console's "
                        "internet connection, and that a TLS trust store was "
                        "bundled with this build.");
         break;

      case WF_FAIL_TIMEOUT:
         murmur_session_set_message(r, "The server did not answer in time. Try again.");
         break;

      case WF_FAIL_BAD_CREDENTIALS:
      case WF_FAIL_OTHER:
         if (status != WF_ERR_AUTH && status != WF_ERR_HTTP) {
            /* No friendlier wording available: log the code so a hardware run
             * can be matched against wf_status in wolfram/xrpc.h. */
            murmur_session_set_message(r, "The request failed (wolfram status %d).", (int) status);
         } else if (kind == MURMUR_JOB_LOGIN) {
            murmur_session_set_message(r, "The server rejected those details. Check the handle "
                           "and app password — an account password will not work "
                           "if two-factor is on.");
         } else if (kind == MURMUR_JOB_SEND) {
            murmur_session_set_message(r, "Colibri did not take that message. You may not be "
                           "allowed to post in this channel; try again.");
         } else {
            murmur_session_set_message(r, "Colibri refused that request. The session may have "
                           "expired - try again, then sign in again if it keeps "
                           "happening.");
         }
         break;

      case WF_FAIL_RATE_LIMIT:
         murmur_session_set_message(r, "The server is rate limiting this console. Wait a few "
                        "minutes and try again.");
         break;

      case WF_FAIL_SERVER:
         murmur_session_set_message(r, "The server had a problem. Try again in a few minutes.");
         break;

      case WF_FAIL_BAD_RESPONSE:
         murmur_session_set_message(r, "The server sent a reply Murmur could not read.");
         break;

      case WF_FAIL_NONE:
      case WF_FAIL_NOT_READY:
      default:
         murmur_session_set_message(r, "The request failed (wolfram status %d).", (int) status);
         break;
   }
}

/*
 * Mirror the live session into the on-card store and the UI snapshot.
 *
 * Reads the credentials back out of the agent rather than being handed them,
 * because the agent refreshes tokens transparently mid-request: whatever it
 * holds now is newer than anything the caller could pass in. Called after every
 * job, so a refresh that happened during a timeline fetch is persisted too.
 */
bool
murmur_session_publish(void)
{
   /* An OAuth session is kept by cache/oauth_store.c, and only by it. */
   if (g_session.oauth_active) {
      return true;
   }

   wf_session_data data;
   memset(&data, 0, sizeof(data));
   if (wf_agent_get_session_data(g_session.wf, &data) != WF_OK) {
      return false;
   }

   murmur_stored_session stored;
   memset(&stored, 0, sizeof(stored));

   /* wf_agent_login re-points the client at the account's real PDS, discovered
    * from didDoc#atproto_pds — frequently not the host the user typed. Persist
    * where the tokens are actually valid, not the entry point. */
   char fallback[MURMUR_SERVICE_MAX];
   SDL_LockMutex(g_session.lock);
   snprintf(fallback, sizeof(fallback), "%s", g_session.service);
   SDL_UnlockMutex(g_session.lock);

   const char *service = (data.pds_url && data.pds_url[0]) ? data.pds_url : fallback;
   /*
    * Refuse to persist anything that would not fit rather than truncating it.
    * A silently clipped refresh JWT is the worst of both: it saves, then fails
    * to resume on every subsequent boot, and the failure path wipes the store —
    * so the user retypes their app password forever with nothing on the
    * diagnostics screen explaining why. Bluesky's tokens are far under these
    * limits; a self-hosted PDS with more claims is what this guards.
    */
   const struct { const char *value; size_t limit; const char *name; } FIELDS[] = {
      { service,                                    sizeof(stored.service),     "PDS URL" },
      { data.handle ? data.handle : "",             sizeof(stored.handle),      "handle" },
      { data.did ? data.did : "",                   sizeof(stored.did),         "DID" },
      { data.access_jwt ? data.access_jwt : "",     sizeof(stored.access_jwt),  "access token" },
      { data.refresh_jwt ? data.refresh_jwt : "",   sizeof(stored.refresh_jwt), "refresh token" },
   };
   for (size_t i = 0; i < sizeof(FIELDS) / sizeof(FIELDS[0]); i++) {
      if (strlen(FIELDS[i].value) >= FIELDS[i].limit) {
         MURMUR_LOGE("session: %s is %u bytes, over the %u the store holds — "
                     "refusing to save a truncated credential",
                     FIELDS[i].name, (unsigned) strlen(FIELDS[i].value),
                     (unsigned) FIELDS[i].limit - 1);
         wf_agent_session_data_free(&data);
         memset(&stored, 0, sizeof(stored));
         return false;
      }
   }

   snprintf(stored.service, sizeof(stored.service), "%s", service);
   snprintf(stored.handle, sizeof(stored.handle), "%s", data.handle ? data.handle : "");
   snprintf(stored.did, sizeof(stored.did), "%s", data.did ? data.did : "");
   snprintf(stored.access_jwt, sizeof(stored.access_jwt), "%s",
            data.access_jwt ? data.access_jwt : "");
   snprintf(stored.refresh_jwt, sizeof(stored.refresh_jwt), "%s",
            data.refresh_jwt ? data.refresh_jwt : "");

   wf_agent_session_data_free(&data);

   bool saved = murmur_session_store_save(&stored);

   SDL_LockMutex(g_session.lock);
   snprintf(g_session.service, sizeof(g_session.service), "%s", stored.service);
   snprintf(g_session.handle, sizeof(g_session.handle), "%s", stored.handle);
   snprintf(g_session.did, sizeof(g_session.did), "%s", stored.did);
   SDL_UnlockMutex(g_session.lock);

   memset(&stored, 0, sizeof(stored));
   return saved;
}


#endif /* MURMUR_HAS_WOLFRAM */

/*
 * Runs off the frame loop. `state` carries the auth state in and out rather
 * than being poked directly, so the only writer of the shared copy is the
 * caller, under the lock.
 */
static murmur_job_result
run_job_kind(murmur_job_kind kind, const murmur_job_input *in, murmur_auth_state *state)
{
   murmur_job_result r;
   memset(&r, 0, sizeof(r));
   r.kind = kind;

   /* Signing in with OAuth, resuming it and revoking it need only the backend. */
   if (kind == MURMUR_JOB_OAUTH_CONSOLE) {
      murmur_session_run_console_oauth(in, &r, state);
      return r;
   }
   if (kind == MURMUR_JOB_RESUME && murmur_session_resume_oauth(&r, state)) {
      return r;
   }
   if (kind == MURMUR_JOB_LOGOUT) {
      bool erased = true;
      const bool revoked = murmur_session_forget_oauth(&erased);
      if (!revoked) {
         murmur_session_set_message(&r, "Signed out. The server did not confirm: "
                                        "remove Murmur in account settings.%s%s",
                                    erased ? "" : " ", erased ? "" : MURMUR_NOT_ERASED);
      } else if (!erased) {
         murmur_session_set_message(&r, "Signed out here. %s", MURMUR_NOT_ERASED);
      }
   }

#ifdef MURMUR_HAS_WOLFRAM
   switch (kind) {
      case MURMUR_JOB_LOGIN:  murmur_session_run_login(in, &r, state);  break;
      case MURMUR_JOB_OAUTH:  murmur_session_run_oauth(in, &r, state);  break;
      case MURMUR_JOB_RESUME: murmur_session_run_resume(&r, state);     break;
      case MURMUR_JOB_LOGOUT: murmur_session_run_logout(&r, state);     break;
      case MURMUR_JOB_SPACES:   murmur_session_run_spaces(in, &r, state);   break;
      case MURMUR_JOB_CHANNELS: murmur_session_run_channels(in, &r, state); break;
      case MURMUR_JOB_MESSAGES: murmur_session_run_messages(in, &r, state); break;
      case MURMUR_JOB_SEND:     murmur_session_run_send(in, &r, state);     break;
      case MURMUR_JOB_OAUTH_CONSOLE: /* handled above */
      case MURMUR_JOB_NONE:
      default:                                           break;
   }
#else
   (void) in;
   if (kind == MURMUR_JOB_LOGOUT) {
      murmur_session_clear_password_store(&r);
      g_session.oauth_active = false;
      *state = MURMUR_AUTH_SIGNED_OUT;
      r.ok = true;
      return r;
   }
   murmur_session_set_message(&r, "This build has no ATProto SDK. Build Wolfram for Wii U "
                   "alongside Murmur — see the README.");
#endif

   return r;
}

/* Only a sign-in that is being kept replaces an older one still waiting. */
static murmur_job_result
run_job(murmur_job_kind kind, const murmur_job_input *in, murmur_auth_state *state)
{
   murmur_job_result r = run_job_kind(kind, in, state);
   if (r.ok && *state == MURMUR_AUTH_SIGNED_IN && murmur_session_has_saved() &&
       (kind == MURMUR_JOB_LOGIN ||
        kind == MURMUR_JOB_OAUTH ||
        kind == MURMUR_JOB_RESUME ||
        kind == MURMUR_JOB_OAUTH_CONSOLE)) {
      murmur_userdata_supersede_legacy();
      if (murmur_userdata_legacy_may_return() && !r.message[0]) {
         murmur_session_set_message(&r, "An older sign-in on the card may come back.");
      }
   }
   return r;
}

/* --- worker --- */

static int
worker_main(void *unused)
{
   (void) unused;
   murmur_thread_make_background();

   SDL_LockMutex(g_session.lock);
   for (;;) {
      while (!g_session.stop && g_session.pending == MURMUR_JOB_NONE) {
         uint32_t wait_ms = 0;
         if (!murmur_readqueue_wait(&g_session.reads, SDL_GetTicks(), &wait_ms)) {
            SDL_CondWait(g_session.wake, g_session.lock);
         } else if (wait_ms > 0) {
            SDL_CondWaitTimeout(g_session.wake, g_session.lock, wait_ms);
         } else {
            break; /* a read cursor is due */
         }
      }
      if (g_session.stop) {
         break;
      }

      if (g_session.pending == MURMUR_JOB_NONE) {
         murmur_read_item read;
         if (!murmur_readqueue_take(&g_session.reads, SDL_GetTicks(), &read)) {
            continue;
         }
         /* Only for the account that saw it, and only while signed in. */
         if (g_session.state != MURMUR_AUTH_SIGNED_IN ||
             strcmp(g_session.read_account, g_session.did) != 0) {
            murmur_readqueue_reset(&g_session.reads);
            continue;
         }
#ifdef MURMUR_HAS_WOLFRAM
         g_session.read_in_flight = true;
         SDL_UnlockMutex(g_session.lock);
         const bool written = murmur_session_run_read(read.channel, read.cursor);
         SDL_LockMutex(g_session.lock);
         g_session.read_in_flight = false;
         if (!written) {
            murmur_readqueue_failed(&g_session.reads, &read, SDL_GetTicks());
         }
#endif
         continue;
      }

      const murmur_job_kind kind = g_session.pending;
      murmur_job_input in = g_session.input;
      murmur_auth_state state = g_session.resting_state;
      g_session.pending = MURMUR_JOB_NONE;
      memset(&g_session.input, 0, sizeof(g_session.input));
      SDL_UnlockMutex(g_session.lock);

      /* The lock is deliberately not held across the network call: the UI
       * thread polls state every frame and must not block behind curl. */
      const uint32_t job_t0 = SDL_GetTicks();
      murmur_job_result result = run_job(kind, &in, &state);
      MURMUR_LOGI("session: job %d took %u ms (%s)", (int) kind,
                  (unsigned) (SDL_GetTicks() - job_t0), result.ok ? "ok" : "failed");
      memset(&in, 0, sizeof(in));

      SDL_LockMutex(g_session.lock);
      g_session.result = result;
      g_session.have_result = true;
      g_session.busy = false;
      g_session.state = state;
   }
   SDL_UnlockMutex(g_session.lock);

   MURMUR_LOGI("session: worker thread exiting");
   return 0;
}

/* --- lifecycle --- */

static void
resolve_ca_bundle(void)
{
   if (!murmur_content_path(g_session.ca_path, sizeof(g_session.ca_path), CA_BUNDLE_FILE)) {
      MURMUR_LOGE("session: no content root, so no TLS trust store");
      g_session.ca_path[0] = '\0';
      return;
   }

   FILE *f = fopen(g_session.ca_path, "rb");
   if (!f) {
      MURMUR_LOGE("session: %s is missing — run `make cacert` and rebuild. "
                  "Without it every HTTPS request will fail verification, "
                  "because the Wii U has no system certificate store.",
                  g_session.ca_path);
      return;
   }
   fclose(f);

   g_session.have_ca = true;
   MURMUR_LOGI("session: TLS trust store at %s", g_session.ca_path);
}

bool
murmur_session_init(void)
{
   memset(&g_session, 0, sizeof(g_session));

   resolve_ca_bundle();

   g_session.lock = SDL_CreateMutex();
   g_session.wake = SDL_CreateCond();
   if (!g_session.lock || !g_session.wake) {
      MURMUR_LOGE("session: could not create synchronisation primitives: %s",
                  SDL_GetError());
      /* murmur_session_shutdown() bails on an uninitialised module, so whatever
       * did get created has to be released here. */
      if (g_session.wake) {
         SDL_DestroyCond(g_session.wake);
         g_session.wake = NULL;
      }
      if (g_session.lock) {
         SDL_DestroyMutex(g_session.lock);
         g_session.lock = NULL;
      }
      g_session.blocker = "threading unavailable";
      return false;
   }

   g_session.thread = SDL_CreateThread(worker_main, "murmur-net", NULL);
   if (!g_session.thread) {
      /*
       * Not fatal. Requests fall back to running on the calling thread, which
       * works but freezes the frame during a request. Reported on the
       * diagnostics screen so a hardware run can tell this apart from a hang.
       */
      MURMUR_LOGE("session: SDL_CreateThread failed (%s) — network calls will "
                  "block the frame loop", SDL_GetError());
   }

   g_session.initialised = true;

   /*
    * Fail closed on anything that would leave a request weakly protected.
    * Order is deliberate — the first blocker found is the one reported, and
    * these run most-fundamental first.
    *
    * The entropy check is the one worth spelling out. Without a provisioned
    * seed, libcurl's mbedTLS falls back to devkitPro's tick-derived poll for
    * every client random and ephemeral key. Murmur could still complete a
    * handshake in that state, and it would look completely normal to the
    * person using it, which is exactly why it must not.
    */
#ifndef MURMUR_HAS_WOLFRAM
   g_session.blocker = "Wolfram not built in";
#else
   if (!g_session.have_ca) {
      g_session.blocker = "no TLS trust store";
   } else if (!murmur_rng_ready()) {
      g_session.blocker = murmur_atproto_seed_failed() ? "seed setup failed"
                                                             : "no entropy seed";
   } else if (!wf_xrpc_tls_rng_supported()) {
      /* Wolfram compiles the hook for Wii U and checks libcurl's backend at
       * runtime, so this means curl is not the mbedTLS build it was linked
       * against — in which case the handshake RNG cannot be replaced. */
      g_session.blocker = "TLS RNG hook unavailable";
   }
#endif

   snprintf(g_session.service, sizeof(g_session.service), "%s", DEFAULT_SERVICE);
   murmur_session_configure_oauth();

   MURMUR_LOGI("session: up (threaded=%d, ca=%d, blocker=%s)",
               (int) (g_session.thread != NULL), (int) g_session.have_ca,
               g_session.blocker ? g_session.blocker : "none");
   return g_session.blocker == NULL;
}

void
murmur_session_shutdown(void)
{
   if (!g_session.initialised) {
      return;
   }

   if (g_session.thread) {
      SDL_LockMutex(g_session.lock);
      g_session.stop = true;
      SDL_CondSignal(g_session.wake);
      const bool in_flight = g_session.busy || g_session.read_in_flight;
      SDL_UnlockMutex(g_session.lock);

      if (in_flight) {
         /* curl has no cancellation here, so this waits out whatever is on the
          * wire. Logged because it is the one place shutdown can visibly take
          * seconds. */
         MURMUR_LOGI("session: waiting for an in-flight request before exit");
      }

      SDL_WaitThread(g_session.thread, NULL);
      g_session.thread = NULL;
   }

#ifdef MURMUR_HAS_WOLFRAM
   murmur_session_teardown_agent();
#endif

   if (g_session.wake) {
      SDL_DestroyCond(g_session.wake);
      g_session.wake = NULL;
   }
   if (g_session.lock) {
      SDL_DestroyMutex(g_session.lock);
      g_session.lock = NULL;
   }

   memset(&g_session, 0, sizeof(g_session));
}

/* --- request submission --- */

bool
murmur_session_submit(murmur_job_kind kind, const murmur_job_input *in)
{
   if (!g_session.initialised) {
      return false;
   }

   SDL_LockMutex(g_session.lock);
   if (g_session.busy) {
      SDL_UnlockMutex(g_session.lock);
      MURMUR_LOGW("session: a request is already in flight");
      return false;
   }

   g_session.busy = true;
   g_session.resting_state = g_session.state;
   g_session.state = MURMUR_AUTH_WORKING;

   if (g_session.thread) {
      g_session.pending = kind;
      g_session.input = *in;
      SDL_CondSignal(g_session.wake);
      SDL_UnlockMutex(g_session.lock);
      return true;
   }

   /* No worker thread: run it here. The frame loop stalls for the duration,
    * which is bad but strictly better than silently doing nothing. */
   murmur_auth_state state = g_session.resting_state;
   SDL_UnlockMutex(g_session.lock);

   murmur_job_input local = *in;
   murmur_job_result result = run_job(kind, &local, &state);
   memset(&local, 0, sizeof(local));

   SDL_LockMutex(g_session.lock);
   g_session.result = result;
   g_session.have_result = true;
   g_session.busy = false;
   g_session.state = state;
   SDL_UnlockMutex(g_session.lock);
   return true;
}


void
murmur_session_lock(void)
{
   if (g_session.lock) {
      SDL_LockMutex(g_session.lock);
   }
}

void
murmur_session_unlock(void)
{
   if (g_session.lock) {
      SDL_UnlockMutex(g_session.lock);
   }
}

bool
murmur_session_poll(murmur_job_result *out)
{
   if (!g_session.initialised || !g_session.lock) {
      return false;
   }

   SDL_LockMutex(g_session.lock);
   bool have = g_session.have_result;
   if (have) {
      if (out) {
         *out = g_session.result;
      }
      g_session.have_result = false;
      memset(&g_session.result, 0, sizeof(g_session.result));
   }
   SDL_UnlockMutex(g_session.lock);
   return have;
}
