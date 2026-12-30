/* Console OAuth (docs/oauth.md): the sign-in job and what it shows, the relay call, resuming and revoking. */

#include "atproto/session_internal.h"

#include "atproto/oauth_flow.h"
#include "cache/oauth_store.h"
#include "util/userdata.h"

static void
wipe(void *p, size_t n)
{
   volatile unsigned char *q = (volatile unsigned char *) p;
   while (n--) *q++ = 0;
}

/* The user asked to sign out. Anything left behind is said, after whatever
 * the message already says. */
static void
say_left(murmur_job_result *r, murmur_sign_out_result signed_out)
{
   const char *left = NULL;
   switch (signed_out) {
      case MURMUR_SIGN_OUT_LEGACY_HELD:
         left = "An older sign-in was left on the card, unchecked.";
         break;
      case MURMUR_SIGN_OUT_KEPT:
         left = "A sign-in that could not be read is still on the card: see the README.";
         break;
      case MURMUR_SIGN_OUT_LEGACY_UNSAFE:
         left = "An older sign-in on the card may come back.";
         break;
      case MURMUR_SIGN_OUT_FAILED:
         left = MURMUR_NOT_ERASED;
         break;
      case MURMUR_SIGN_OUT_DONE:
      default:
         return;
   }
   if (strstr(r->message, left)) {
      return; /* said already, for the OAuth session */
   }
   char said[sizeof(r->message)];
   snprintf(said, sizeof(said), "%s", r->message[0] ? r->message : "Signed out.");
   /* The pointer to the README once is enough, and twice does not fit. */
   static const char POINTER[] = ": see the README.";
   const char *pointer = strstr(left, POINTER);
   if (pointer && strstr(said, "see the README")) {
      murmur_session_set_message(r, "%s %.*s.", said, (int) (pointer - left), left);
   } else {
      murmur_session_set_message(r, "%s %s", said, left);
   }
}

void
murmur_session_clear_password_store(murmur_job_result *r)
{
   if (g_session.oauth_active) {
      murmur_stored_session saved;
      const bool other = murmur_session_store_load(&saved) &&
                         strcmp(saved.did, g_session.did) != 0;
      wipe(&saved, sizeof(saved));
      if (other) {
         say_left(r, murmur_session_store_sign_out_older());
         return;
      }
   }
   say_left(r, murmur_session_store_sign_out());
}

/* --- what the screen shows and sends --- */

void
murmur_session_configure_oauth(void)
{
   const murmur_oauth_port *port = murmur_oauth_port_get();
   if (!port) {
      return; /* no backend, so no OAuth session to look for */
   }
   g_session.user = murmur_user_persistent_id();
   g_session.oauth_ready =
      port->configure(g_session.have_ca ? g_session.ca_path : NULL,
                              murmur_rng_mbedtls, NULL) == MURMUR_OAUTH_OK;
}

/* Whether there is a backend to use, for a user account we can name. */
static const murmur_oauth_port *
usable_port(void)
{
   /* Without a folder the sign-in would fail at the last step, on saving. */
   return g_session.oauth_ready && g_session.user != 0 &&
          murmur_userdata_status() == MURMUR_USERDATA_READY
             ? murmur_oauth_port_get() : NULL;
}

bool
murmur_session_console_oauth_available(void)
{
   if (!g_session.initialised || !g_session.thread || !usable_port()) {
      /* Without a worker the frame loop would stall until the request expired. */
      return false;
   }
#ifdef MURMUR_HAS_WOLFRAM
   return g_session.blocker == NULL;
#else
   return true; /* only the host tests install a backend without Wolfram */
#endif
}

bool
murmur_session_begin_console_oauth(const char *handle)
{
   if (!handle || !handle[0] || !murmur_session_console_oauth_available() ||
       murmur_session_busy()) {
      return false;
   }
   murmur_job_input in;
   memset(&in, 0, sizeof(in));
   if ((size_t) snprintf(in.identifier, sizeof(in.identifier), "%s", handle) >=
       sizeof(in.identifier)) {
      return false;
   }
   SDL_LockMutex(g_session.lock);
   g_session.oauth_cancel = false;
   g_session.oauth_typed[0] = '\0';
   SDL_UnlockMutex(g_session.lock);
   return murmur_session_submit(MURMUR_JOB_OAUTH_CONSOLE, &in);
}

const char *
murmur_session_oauth_url(void)
{
   return g_session.oauth_url;
}

const char *
murmur_session_oauth_match(void)
{
   return g_session.oauth_match;
}

const char *
murmur_session_oauth_note(void)
{
   return g_session.oauth_note;
}

void
murmur_session_oauth_submit_code(const char *typed)
{
   if (!g_session.lock || !typed) {
      return;
   }
   SDL_LockMutex(g_session.lock);
   snprintf(g_session.oauth_typed, sizeof(g_session.oauth_typed), "%s", typed);
   g_session.oauth_note[0] = '\0';
   SDL_UnlockMutex(g_session.lock);
}

void
murmur_session_oauth_cancel(void)
{
   if (!g_session.lock) {
      return;
   }
   SDL_LockMutex(g_session.lock);
   g_session.oauth_cancel = true;
   SDL_UnlockMutex(g_session.lock);
}

/* --- the flow's hooks, on the worker --- */

typedef struct {
#ifdef MURMUR_HAS_WOLFRAM
   wf_xrpc_client *relay;
#else
   int unused;
#endif
} flow_context;

static uint32_t
hook_now(void *userdata)
{
   (void) userdata;
   return SDL_GetTicks();
}

static void
hook_sleep(uint32_t ms, void *userdata)
{
   (void) userdata;
   SDL_Delay(ms);
}

static bool
hook_cancelled(void *userdata)
{
   (void) userdata;
   SDL_LockMutex(g_session.lock);
   const bool stop = g_session.stop || g_session.oauth_cancel;
   SDL_UnlockMutex(g_session.lock);
   return stop;
}

static bool
hook_take_manual(char *out, size_t out_size, void *userdata)
{
   (void) userdata;
   SDL_LockMutex(g_session.lock);
   const bool have = g_session.oauth_typed[0] != '\0';
   if (have) {
      snprintf(out, out_size, "%s", g_session.oauth_typed);
      wipe(g_session.oauth_typed, sizeof(g_session.oauth_typed));
   }
   SDL_UnlockMutex(g_session.lock);
   return have;
}

static void
hook_show(const murmur_oauth_request *request, const char *match, void *userdata)
{
   (void) userdata;
   SDL_LockMutex(g_session.lock);
   snprintf(g_session.oauth_url, sizeof(g_session.oauth_url), "%s", request->url);
   snprintf(g_session.oauth_match, sizeof(g_session.oauth_match), "%s", match);
   g_session.oauth_note[0] = '\0';
   SDL_UnlockMutex(g_session.lock);
}

static void
hook_note(const char *message, void *userdata)
{
   (void) userdata;
   SDL_LockMutex(g_session.lock);
   snprintf(g_session.oauth_note, sizeof(g_session.oauth_note), "%s", message);
   SDL_UnlockMutex(g_session.lock);
}

/* `takeCallback` at croft.click. Nothing here is logged: the body holds the
 * session id and the reply holds the code. */
static murmur_relay_status
hook_poll(const char *state, murmur_relay_answer *out, void *userdata)
{
   memset(out, 0, sizeof(*out));
#ifdef MURMUR_HAS_WOLFRAM
   flow_context *ctx = userdata;
   char body[MURMUR_OAUTH_STATE_MAX + 32];
   if (!ctx->relay || !murmur_relay_body(state, body, sizeof(body))) {
      return MURMUR_RELAY_UNREACHABLE;
   }
   wf_response resp;
   memset(&resp, 0, sizeof(resp));
   const wf_status st =
      wf_xrpc_procedure(ctx->relay, MURMUR_NSID_RELAY_TAKE, body, &resp);
   murmur_relay_status result = MURMUR_RELAY_UNREACHABLE;
   if (resp.status == 429) {
      result = MURMUR_RELAY_RATE_LIMITED;
   } else if (st == WF_OK) {
      result = murmur_relay_parse(resp.body, resp.body_len, out);
   }
   if (resp.body) {
      wipe(resp.body, resp.body_len);
   }
   wf_response_free(&resp);
   return result;
#else
   (void) state;
   (void) userdata;
   return MURMUR_RELAY_UNREACHABLE;
#endif
}

/* --- agent --- */

/* The backend calls this before using rotated tokens. */
static bool
persist(const murmur_oauth_record *record, void *userdata)
{
   (void) userdata;
   return murmur_oauth_store_save(record);
}

/* Build the agent for `record` and publish who is signed in. */
static murmur_oauth_status
open_session(const murmur_oauth_port *port, const murmur_oauth_record *record)
{
   struct wf_agent *agent = NULL;
   const murmur_oauth_status st = port->open_agent(record, persist, NULL, &agent);
   if (st != MURMUR_OAUTH_OK) {
      return st;
   }
#ifdef MURMUR_HAS_WOLFRAM
   murmur_session_teardown_agent();
   /* The same handshake settings every other agent gets (new_wf_agent). */
   if (!agent ||
       (g_session.have_ca && wf_agent_set_ca_bundle(agent, g_session.ca_path) != WF_OK) ||
       wf_agent_set_tls_rng(agent, murmur_rng_mbedtls, NULL) != WF_OK) {
      wf_agent_free(agent);
      return MURMUR_OAUTH_FAILED;
   }
   g_session.wf = agent;
#endif
   g_session.oauth_active = true;

   SDL_LockMutex(g_session.lock);
   snprintf(g_session.handle, sizeof(g_session.handle), "%s", record->handle);
   snprintf(g_session.did, sizeof(g_session.did), "%s", record->did);
   SDL_UnlockMutex(g_session.lock);
   return MURMUR_OAUTH_OK;
}

/* --- jobs --- */

void
murmur_session_run_console_oauth(const murmur_job_input *in, murmur_job_result *r,
                                 murmur_auth_state *state)
{
   const murmur_oauth_port *port = murmur_oauth_port_get();
   flow_context ctx;
   memset(&ctx, 0, sizeof(ctx));
#ifdef MURMUR_HAS_WOLFRAM
   ctx.relay = wf_xrpc_client_new(MURMUR_RELAY_SERVICE);
   if (ctx.relay) {
      /* Cancel and quitting wait for the call in hand, so it has a limit. */
      wf_xrpc_client_set_total_timeout_ms(ctx.relay, 8000);
      if (g_session.have_ca) {
         wf_xrpc_client_set_ca_bundle(ctx.relay, g_session.ca_path);
      }
      if (wf_xrpc_client_set_tls_rng(ctx.relay, murmur_rng_mbedtls, NULL) != WF_OK) {
         wf_xrpc_client_free(ctx.relay);
         ctx.relay = NULL; /* the typed code still works */
      }
   }
#endif

   const murmur_oauth_hooks hooks = {
      hook_now,  hook_sleep, hook_cancelled, hook_take_manual,
      hook_show, hook_note,  hook_poll,      &ctx,
   };
   murmur_oauth_record *record = calloc(1, sizeof(*record));
   murmur_oauth_grant grant;
   murmur_oauth_status st = MURMUR_OAUTH_FAILED;
   if (record) {
      st = murmur_oauth_flow_run(port, in->identifier, &hooks, record, &grant,
                                 r->message, sizeof(r->message));
   } else {
      murmur_session_set_message(r, "Out of memory.");
   }

   SDL_LockMutex(g_session.lock);
   wipe(g_session.oauth_url, sizeof(g_session.oauth_url));
   wipe(g_session.oauth_typed, sizeof(g_session.oauth_typed));
   g_session.oauth_match[0] = '\0';
   g_session.oauth_note[0] = '\0';
   SDL_UnlockMutex(g_session.lock);
#ifdef MURMUR_HAS_WOLFRAM
   wf_xrpc_client_free(ctx.relay);
#endif

   if (st == MURMUR_OAUTH_OK) {
      /* An earlier session this user still has would be overwritten and left
       * live on the server: revoke it first. */
      bool erased = true;
      murmur_oauth_kept kept;
      const bool revoked = murmur_session_replace_oauth(&kept, &erased);
      if (kept == MURMUR_OAUTH_KEEP_STUCK) {
         port->revoke(record);
         murmur_session_say_oauth_kept(r, kept);
      } else if (!murmur_oauth_store_save(record)) {
         /* Without a saved token the first refresh would fail part way. */
         port->revoke(record);
         murmur_session_set_message(r, "The session could not be saved to the SD card.%s%s",
                                    erased ? "" : " ", erased ? "" : MURMUR_NOT_ERASED);
      } else if (murmur_userdata_supersede_legacy(), /* the record is kept */
                 open_session(port, record) != MURMUR_OAUTH_OK) {
         murmur_session_set_message(r, "Signed in, but the session could not be started. "
                                       "Restart Murmur to try again.");
      } else {
         /* The same account's app password has no more work to do. Another
          * account's is left alone. */
         murmur_stored_session legacy;
         if (murmur_session_store_load(&legacy) && strcmp(legacy.did, record->did) == 0) {
            murmur_session_store_clear();
         }
         wipe(&legacy, sizeof(legacy));
         r->ok = true;
         *state = MURMUR_AUTH_SIGNED_IN;
         if (kept != MURMUR_OAUTH_KEEP_NONE) {
            murmur_session_say_oauth_kept(r, kept);
         } else if (!revoked) {
            murmur_session_set_message(r, "Signed in. Your earlier session was not revoked: "
                                          "remove it in your account settings.");
         } else if (!grant.send_appview && !grant.send_pds) {
            murmur_session_set_message(r, "Signed in. Sending was not granted, so this "
                                          "session can only read.");
         }
         MURMUR_LOGI("session: signed in with OAuth");
      }
   }
   if (record) {
      wipe(record, sizeof(*record));
      free(record);
   }
}

bool
murmur_session_resume_oauth(murmur_job_result *r, murmur_auth_state *state)
{
   const murmur_oauth_port *port = usable_port();
   if (!port || !murmur_oauth_store_present()) {
      return false;
   }
   murmur_oauth_record *record = calloc(1, sizeof(*record));
   if (!record) {
      murmur_session_set_message(r, "Out of memory.");
   } else if (!murmur_oauth_store_load(record)) {
      /* It may be one bad read of the card, so keep it. It must not hide an app
       * password that can be read: leave that to the password resume. */
      MURMUR_LOGW("session: the saved OAuth session could not be read, and was kept");
      murmur_stored_session other;
      const bool password = murmur_session_store_load(&other);
      wipe(&other, sizeof(other));
      if (password) {
         murmur_session_set_message(r, "Used your other saved sign-in: one could not be "
                                       "read, and is still on the card.");
         free(record);
         return false;
      }
      murmur_session_set_message(r, "The saved session could not be read. Restart Murmur, "
                                    "or sign in again.");
   } else {
      switch (open_session(port, record)) {
         case MURMUR_OAUTH_OK:
            r->ok = true;
            *state = MURMUR_AUTH_SIGNED_IN;
            break;
         case MURMUR_OAUTH_REJECTED:
            /* Only the server refusing the grant ends a session. */
            murmur_oauth_store_clear();
            murmur_session_set_message(r, "Your sign-in has expired. Sign in again.");
            break;
         default:
            murmur_session_set_message(r, "Could not reach your server. Your sign-in is "
                                          "kept; try again later.");
            break;
      }
   }
   if (record) {
      wipe(record, sizeof(*record));
      free(record);
   }
   return true;
}

bool
murmur_session_replace_oauth(murmur_oauth_kept *kept, bool *erased)
{
   *kept = murmur_oauth_store_keep_unreadable();
   if (*kept == MURMUR_OAUTH_KEEP_NONE) {
      return murmur_session_forget_oauth(erased);
   }
   *erased = true;
   return false; /* it could not be read, so it could not be revoked */
}

void
murmur_session_say_oauth_kept(murmur_job_result *r, murmur_oauth_kept kept)
{
   if (kept == MURMUR_OAUTH_KEEP_MOVED) {
      murmur_session_set_message(r, "Signed in. An unreadable sign-in is kept on the card, "
                                    "not revoked: see account settings.");
   } else if (kept == MURMUR_OAUTH_KEEP_STUCK) {
      r->can_discard = true;
      murmur_session_set_message(r, "Not signed in: an unreadable QR-code sign-in is in "
                                    "the way. Press Sign in again to erase it.");
   }
}

bool
murmur_session_forget_oauth(bool *erased)
{
   const bool found = murmur_oauth_store_exists();
   bool revoked = true;
   if (found) {
      revoked = false;
      const murmur_oauth_port *port = usable_port();
      murmur_oauth_record *record = calloc(1, sizeof(*record));
      if (port && record && murmur_oauth_store_load(record)) {
         revoked = port->revoke(record) == MURMUR_OAUTH_OK;
      }
      if (record) {
         wipe(record, sizeof(*record));
         free(record);
      }
   }
   /* Whatever the server said, the card forgets. Tried even when nothing
    * opened, since a file that will not open is still there. */
   const bool cleared = murmur_oauth_store_clear();
   if (erased) {
      *erased = cleared;
   }
   if (!found && !cleared && murmur_oauth_store_present()) {
      revoked = false; /* a session file is there, and the server was not told */
   }
   /* A key that would not erase is reported through `erased` alone: it signs
    * nobody in, so it does not make the revocation unconfirmed. */
   return revoked;
}

murmur_oauth_discard
murmur_session_discard_oauth(void)
{
   /* The worker reads and writes these files while it has a job. */
   if (murmur_session_busy()) {
      return MURMUR_OAUTH_DISCARD_REFUSED;
   }
   const murmur_oauth_discard done = murmur_oauth_store_discard_unreadable();
   if (done == MURMUR_OAUTH_DISCARD_ERASED) {
      MURMUR_LOGI("session: erased an unreadable OAuth session, as asked");
   }
   return done;
}
