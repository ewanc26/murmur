/* Signing in, resuming and signing out: the runners that build and tear down the Wolfram agent, and the calls that start them. */

#include "atproto/session_internal.h"

#ifdef MURMUR_HAS_WOLFRAM

void
murmur_session_teardown_agent(void)
{
   if (g_session.wf) {
      wf_agent_free(g_session.wf);
      g_session.wf = NULL;
   }
   g_session.oauth_active = false;
   /* Where the space repos live is the account's: ask again for the next. */
   g_session.host_mode = WF_COLIBRI_HOST_UNKNOWN;
   g_session.host_mode_known = false;
}

/*
 * Create the agent and apply the settings every job needs.
 *
 * wf_agent rather than wf_session: the agent installs its own transparent
 * refresh-and-retry, re-points itself at the account's real PDS after login,
 * and owns the XRPC client every Colibri call is proxied through. It only became usable here
 * once Wolfram grew wf_agent_set_ca_bundle and wf_agent_set_tls_rng, since
 * neither is reachable through an opaque agent and neither has a working
 * default on this console.
 */
static wf_agent *
new_wf_agent(const char *service)
{
   wf_agent *agent = wf_agent_new(service);
   if (!agent) {
      return NULL;
   }

   if (g_session.have_ca && wf_agent_set_ca_bundle(agent, g_session.ca_path) != WF_OK) {
      MURMUR_LOGE("session: could not set the CA bundle");
      wf_agent_free(agent);
      return NULL;
   }

   /*
    * Hand libcurl's mbedTLS backend the application's DRBG for the handshake.
    * Without this it draws client randoms and ephemeral key-agreement material
    * from devkitPro's mbedtls_hardware_poll, which is the console's tick
    * counter — see util/rng.h. murmur_session_init() has already refused to
    * come up if this could not work, so a failure here is a real surprise.
    */
   wf_status rng = wf_agent_set_tls_rng(agent, murmur_rng_mbedtls, NULL);
#ifdef MURMUR_E2E_HOST
   /* Host end-to-end only (tests/Makefile `e2e`): plain HTTP to a localhost
    * mock, and a host curl has no mbedTLS hook to install. Never defined in a
    * Wii U build. */
   rng = WF_OK;
#endif
   if (rng != WF_OK) {
      MURMUR_LOGE("session: could not install the TLS RNG (%d) — refusing to "
                  "hand the handshake to a tick-seeded generator", (int) rng);
      wf_agent_free(agent);
      return NULL;
   }


   return agent;
}

/* An unreadable sign-in that cannot be moved aside would later be resumed over
 * a new one, so the new one is given up. */
static bool
refused(murmur_job_result *r, murmur_auth_state *state, murmur_oauth_kept kept)
{
   if (kept != MURMUR_OAUTH_KEEP_STUCK) {
      return false;
   }
   const bool revoked = wf_agent_logout(g_session.wf) == WF_OK;
   murmur_session_teardown_agent();
   *state = MURMUR_AUTH_SIGNED_OUT;
   SDL_LockMutex(g_session.lock);
   g_session.handle[0] = '\0';
   g_session.did[0] = '\0';
   SDL_UnlockMutex(g_session.lock);
   murmur_session_say_oauth_kept(r, kept);
   if (!revoked) {
      MURMUR_LOGW("session: could not revoke the refused sign-in");
      murmur_session_set_message(r, "Not signed in: an unreadable QR-code sign-in is in "
                                    "the way. Press Sign in again to erase it. Check account "
                                    "settings too.");
   }
   return true;
}

void
murmur_session_run_login(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state)
{
   murmur_session_teardown_agent();

   const char *entry = murmur_session_entry_service(in->service);
   SDL_LockMutex(g_session.lock);
   snprintf(g_session.service, sizeof(g_session.service), "%s", entry);
   SDL_UnlockMutex(g_session.lock);
   g_session.wf = new_wf_agent(entry);
   if (!g_session.wf) {
      murmur_session_set_message(r, "Could not create the client.");
      return;
   }

   /* The account's PDS is discovered from its handle, so the user never has to
    * name the host it lives on (wf_agent_login_discovered). */
   MURMUR_LOGI("session: discovering the PDS for %s", in->identifier);
   char *pds = NULL;
   wf_status status = wf_agent_login_discovered(g_session.wf, in->identifier, in->password, &pds);
   if (status == WF_OK && pds) {
      MURMUR_LOGI("session: signed in at %s", pds);
      SDL_LockMutex(g_session.lock);
      snprintf(g_session.service, sizeof(g_session.service), "%s", pds);
      SDL_UnlockMutex(g_session.lock);
   }
   if (status != WF_OK) {
      /* Wolfram does not report the discovered PDS on a failed login, so name
       * the entry service it started from; "signed in at" names the PDS on
       * success. Hosts are not secrets; the password is never logged. */
      MURMUR_LOGW("session: login failed (%d), entry service %s", (int) status, entry);
   }
   free(pds);
   if (status != WF_OK) {
      murmur_session_describe_failure(r, status, MURMUR_JOB_LOGIN);
      /* The PDS's own wording ("Invalid identifier or password", "A sign in
       * code has been sent to your email") says more than our guess does. */
      const char *why = wf_agent_last_error(g_session.wf);
      if (why && *why) {
         char hint[MURMUR_MESSAGE_MAX];
         snprintf(hint, sizeof hint, "%s", r->message);
         murmur_session_set_message(r, "Server said: %.160s\n%s", why, hint);
      }
      murmur_session_teardown_agent();
      return;
   }

   /* Or the next start would resume it instead. */
   bool erased = true;
   murmur_oauth_kept kept;
   const bool revoked = murmur_session_replace_oauth(&kept, &erased);
   if (refused(r, state, kept)) {
      return;
   }
   const bool saved = murmur_session_publish();
   murmur_session_say_signed_in(r, saved, erased, revoked);
   if (saved && erased) {
      murmur_session_say_oauth_kept(r, kept);
   }

   *state = MURMUR_AUTH_SIGNED_IN;
   r->ok = true;
   MURMUR_LOGI("session: signed in as %s (%s)", g_session.handle, g_session.did);
}

/* Hooks for Wolfram's pairing driver. They run on this worker thread. */
static void
pair_on_code(const wf_oauth_pair_begin *begin, void *userdata)
{
   (void) userdata;
   SDL_LockMutex(g_session.lock);
   snprintf(g_session.pair_url, sizeof(g_session.pair_url), "%s", begin->pair_url);
   snprintf(g_session.pair_code, sizeof(g_session.pair_code), "%s", begin->pair_code);
   SDL_UnlockMutex(g_session.lock);
}

static int
pair_cancel(void *userdata)
{
   (void) userdata;
   /* Quitting mid-pairing stops polling instead of waiting out the window. */
   SDL_LockMutex(g_session.lock);
   const bool stop = g_session.stop;
   SDL_UnlockMutex(g_session.lock);
   return stop ? 1 : 0;
}

static void
pair_sleep(unsigned ms, void *userdata)
{
   (void) userdata;
   SDL_Delay(ms);
}

/*
 * Browser sign-in through a hosted Wolfram OAuth node. The begin/poll contract,
 * its parsing and the polling loop are Wolfram's (wolfram/oauth_pairing.h);
 * Murmur keeps only what is its own: showing the pairing URL and code, and
 * turning the node's bearer into a session. The token is never logged.
 */
void
murmur_session_run_oauth(const murmur_job_input *in, murmur_job_result *r, murmur_auth_state *state)
{
   if (strcmp(in->service, murmur_session_default_service()) == 0) {
      murmur_session_set_message(r, "Enter the OAuth node URL in Server / OAuth node.");
      return;
   }

   wf_xrpc_client *client = wf_xrpc_client_new(in->service);
   if (!client) {
      murmur_session_set_message(r, "Could not create the OAuth-node client.");
      return;
   }
   if (g_session.have_ca) {
      wf_xrpc_client_set_ca_bundle(client, g_session.ca_path);
   }
   wf_status hook = wf_xrpc_client_set_tls_rng(client, murmur_rng_mbedtls, NULL);
#ifdef MURMUR_E2E_HOST
   /* A host curl has no mbedTLS hook to install. */
   if (hook == WF_ERR_UNSUPPORTED) {
      hook = WF_OK;
   }
#endif
   if (hook != WF_OK) {
      MURMUR_LOGE("session: could not set up the OAuth-node client (%d)", (int) hook);
      wf_xrpc_client_free(client);
      murmur_session_set_message(r, "Could not set up the OAuth-node client.");
      return;
   }

   wf_oauth_pair_hooks hooks;
   memset(&hooks, 0, sizeof(hooks));
   hooks.on_code = pair_on_code;
   hooks.cancel = pair_cancel;
   hooks.sleep_ms = pair_sleep;

   wf_oauth_pair_poll poll;
   memset(&poll, 0, sizeof(poll));
   const wf_status st = wf_oauth_pair_run(client, in->identifier, &hooks, &poll);
   wf_xrpc_client_free(client);

   SDL_LockMutex(g_session.lock);
   g_session.pair_url[0] = '\0';
   g_session.pair_code[0] = '\0';
   SDL_UnlockMutex(g_session.lock);

   switch (st) {
      case WF_OK:
         break;
      case WF_ERR_AUTH:
         if (poll.message[0]) {
            murmur_session_set_message(r, "%s", poll.message);
         } else {
            murmur_session_set_message(r, "OAuth sign-in failed.");
         }
         wf_oauth_pair_poll_wipe(&poll);
         return;
      case WF_ERR_TIMEOUT:
         murmur_session_set_message(r, "The web sign-in request expired. Start it again.");
         return;
      case WF_ERR_STATE:
         murmur_session_set_message(r, "Sign-in was cancelled.");
         return;
      case WF_ERR_PARSE:
         murmur_session_set_message(r, "The OAuth node sent a response Murmur could not use.");
         return;
      default:
         murmur_session_set_message(r, "Could not reach the OAuth node. Check Server / OAuth node "
                                       "and the network connection, or use an app password instead.");
         return;
   }

   /*
    * Wolfram builds the agent for the pairing (CA bundle, TLS RNG, bearer),
    * so it never reaches a session without the handshake settings. The host
    * end-to-end build has no mbedTLS hook to install, so it skips the RNG.
    */
   murmur_session_teardown_agent();
   wf_tls_rng_fn rng = murmur_rng_mbedtls;
#ifdef MURMUR_E2E_HOST
   rng = NULL;
#endif
   g_session.wf = wf_agent_new_from_pairing(&poll, g_session.have_ca ? g_session.ca_path : NULL, rng, NULL);
   if (!g_session.wf) {
      MURMUR_LOGW("session: could not build the agent for the node's session");
      wf_oauth_pair_poll_wipe(&poll);
      murmur_session_set_message(r, "The OAuth node returned an unusable session.");
      return;
   }
   bool erased = true;
   murmur_oauth_kept kept;
   const bool revoked = murmur_session_replace_oauth(&kept, &erased);
   if (refused(r, state, kept)) {
      wf_oauth_pair_poll_wipe(&poll);
      return;
   }
   const bool saved = murmur_session_publish();
   *state = MURMUR_AUTH_SIGNED_IN;
   r->ok = true;
   murmur_session_say_signed_in(r, saved, erased, revoked);
   if (saved && erased) {
      murmur_session_say_oauth_kept(r, kept);
   }
   wf_oauth_pair_poll_wipe(&poll);
}

void
murmur_session_run_resume(murmur_job_result *r, murmur_auth_state *state)
{
   murmur_stored_session stored;
   if (!murmur_session_store_load(&stored)) {
      /*
       * Present but undecodable is unrecoverable by construction — a missing
       * or replaced device.key, or a corrupt file. Clearing it stops
       * murmur_session_has_saved() firing a doomed resume on every boot with a
       * message that says nothing is stored.
       */
      if (murmur_session_store_exists()) {
         MURMUR_LOGW("session: stored credentials could not be decoded, clearing");
         murmur_session_store_clear();
         murmur_session_set_message(r, "The saved session could not be read, and was not "
                                       "erased. Sign in again.");
      } else {
         murmur_session_set_message(r, "No saved session was found.");
      }
      return;
   }

   murmur_session_teardown_agent();

   char service[MURMUR_SERVICE_MAX];
   snprintf(service, sizeof(service), "%s",
            stored.service[0] ? stored.service : murmur_session_default_service());

   SDL_LockMutex(g_session.lock);
   snprintf(g_session.service, sizeof(g_session.service), "%s", service);
   SDL_UnlockMutex(g_session.lock);

   g_session.wf = new_wf_agent(service);
   if (!g_session.wf) {
      memset(&stored, 0, sizeof(stored));
      murmur_session_set_message(r, "Could not create the client.");
      return;
   }

   /* Wolfram deep-copies this, so the stack copy can be wiped straight after. */
   wf_status status;
   if (stored.refresh_jwt[0] == '\0') {
      MURMUR_LOGI("session: resuming OAuth-node session for %s at %s",
                  stored.handle, service);
      status = wf_agent_set_bearer(g_session.wf, stored.access_jwt,
                                   stored.handle, stored.did);
   } else {
      wf_session_data data;
      memset(&data, 0, sizeof(data));
      data.access_jwt = stored.access_jwt;
      data.refresh_jwt = stored.refresh_jwt;
      data.handle = stored.handle;
      data.did = stored.did;
      data.email_confirmed = -1;
      data.email_auth_factor = -1;
      data.active = -1;
      MURMUR_LOGI("session: resuming %s at %s", stored.handle, service);
      status = wf_agent_resume(g_session.wf, &data);
   }
   memset(&stored, 0, sizeof(stored));

   if (status != WF_OK) {
      MURMUR_LOGW("session: resume failed (%d)", (int) status);
      murmur_session_describe_failure(r, status, MURMUR_JOB_RESUME);
      murmur_session_teardown_agent();
      /* A refresh JWT the server has rejected is never coming back, so do not
       * leave it on the card to fail again on the next boot. Transport failures
       * are different — those are worth retrying with the same credentials. */
      if (status == WF_ERR_HTTP || status == WF_ERR_AUTH) {
         murmur_session_store_clear();
      }
      return;
   }

   /* Resuming refreshes as part of resuming, so the tokens in hand are already
    * newer than the ones just read off the card. */
   murmur_session_publish();

   *state = MURMUR_AUTH_SIGNED_IN;
   r->ok = true;
   MURMUR_LOGI("session: resumed as %s", g_session.handle);
}

void
murmur_session_run_logout(murmur_job_result *r, murmur_auth_state *state)
{
   if (g_session.wf && !g_session.oauth_active) {
      /* Best effort. Wolfram clears the local session either way, and a user
       * who asked to sign out must end up signed out even if the PDS is
       * unreachable — so a failure here is logged, not surfaced. */
      wf_status status = wf_agent_logout(g_session.wf);
      if (status != WF_OK) {
         MURMUR_LOGW("session: deleteSession failed (%d) — clearing locally anyway",
                     (int) status);
      }
   }
   murmur_session_clear_password_store(r); /* reads oauth_active: before teardown */
   murmur_session_teardown_agent();
   murmur_colibri_cache_clear();

   SDL_LockMutex(g_session.lock);
   g_session.handle[0] = '\0';
   g_session.did[0] = '\0';
   /* The lists belong to the account that just signed out, and so does the
    * cache on the card. */
   murmur_space_list_reset(&g_session.spaces);
   murmur_channel_list_reset(&g_session.channels);
   murmur_message_list_reset(&g_session.messages);
   SDL_UnlockMutex(g_session.lock);

   *state = MURMUR_AUTH_SIGNED_OUT;
   r->ok = true;
   MURMUR_LOGI("session: signed out");
}

#endif /* MURMUR_HAS_WOLFRAM */

bool
murmur_session_begin_login(const char *service, const char *identifier,
                           const char *password)
{
   if (!identifier || !identifier[0] || !password || !password[0]) {
      return false;
   }

   murmur_job_input in;
   memset(&in, 0, sizeof(in));

   if (!murmur_session_normalise_service(service, in.service, sizeof(in.service))) {
      MURMUR_LOGW("session: service URL too long");
      return false;
   }
   snprintf(in.identifier, sizeof(in.identifier), "%s", identifier);
   snprintf(in.password, sizeof(in.password), "%s", password);

   bool ok = murmur_session_submit(MURMUR_JOB_LOGIN, &in);
   memset(&in, 0, sizeof(in));
   return ok;
}

bool
murmur_session_begin_oauth(const char *oauth_node, const char *handle)
{
   bool available = murmur_session_available();
#ifdef MURMUR_E2E_HOST
   /* Host end-to-end only: the host has no trust store or console entropy, and
    * talks plain HTTP to a localhost mock node. Never defined in a Wii U build. */
   available = g_session.initialised;
#endif
   if (!oauth_node || !oauth_node[0] || !handle || !handle[0] ||
       murmur_session_busy() || !available) {
      return false;
   }

   char service[MURMUR_SERVICE_MAX];
   if (!murmur_session_normalise_service(oauth_node, service, sizeof(service))) {
      return false;
   }

   SDL_LockMutex(g_session.lock);
   if (g_session.busy) {
      SDL_UnlockMutex(g_session.lock);
      return false;
   }
   memset(&g_session.input, 0, sizeof(g_session.input));
   snprintf(g_session.input.service, sizeof(g_session.input.service), "%s", service);
   snprintf(g_session.input.identifier, sizeof(g_session.input.identifier), "%s", handle);
   g_session.pending = MURMUR_JOB_OAUTH;
   g_session.busy = true;
   g_session.have_result = false;
   g_session.resting_state = g_session.state;
   g_session.state = MURMUR_AUTH_WORKING;
   g_session.pair_url[0] = '\0';
   g_session.pair_code[0] = '\0';
   SDL_CondSignal(g_session.wake);
   SDL_UnlockMutex(g_session.lock);
   return true;
}

bool
murmur_session_begin_resume(void)
{
   murmur_job_input in;
   memset(&in, 0, sizeof(in));
   return murmur_session_submit(MURMUR_JOB_RESUME, &in);
}

bool
murmur_session_begin_logout(void)
{
   murmur_job_input in;
   memset(&in, 0, sizeof(in));
   return murmur_session_submit(MURMUR_JOB_LOGOUT, &in);
}
