/*
 * Colibri: the Spaces list, a Space's channels, a channel's messages, and
 * sending a message. The runners run on the worker; the begin_ calls on the
 * frame loop.
 *
 * Every request goes through Wolfram's XRPC client, the one the agent owns,
 * so the agent's own refresh-and-retry covers it. AppView calls go through
 * wf_xrpc_*_via, which sends the `atproto-proxy` header to Colibri's AppView
 * for that one request and restores the client afterwards, because the same
 * client also talks to the PDS itself (com.atproto.space.createRecord). This is the same split Colibri's own client makes
 * (packages/app/src/data/remote/transport.ts: appView* vs pds*).
 */

#include "atproto/session_internal.h"

#ifdef MURMUR_HAS_WOLFRAM

/* How many messages one fetch asks for. The window holds MURMUR_MESSAGES_MAX;
 * the lexicon allows up to 100. */
#define MESSAGE_PAGE "50"

typedef enum { ROUTE_PDS = 0, ROUTE_APPVIEW } route;

/* One request on the agent's client. `params` for a query, `body` for a
 * procedure. On WF_ERR_HTTP the response is kept so the caller can read the
 * XRPC error name; the caller frees `resp` in every case. */
static wf_status
call(route where, const char *nsid, const wf_xrpc_param *params, size_t count,
     const char *body, wf_response *resp)
{
   memset(resp, 0, sizeof(*resp));
   wf_xrpc_client *client = wf_agent_get_xrpc_client(g_session.wf);
   if (!client) {
      return WF_ERR_STATE;
   }
   /* Wolfram sets the route for this one call and restores the client's own
    * proxy afterwards, on every path, so a PDS call cannot inherit it. */
   const char *via = where == ROUTE_APPVIEW ? MURMUR_COLIBRI_APPVIEW : NULL;
   const wf_status st = body ? wf_xrpc_procedure_via(client, via, nsid, body, resp)
                             : wf_xrpc_query_params_via(client, via, nsid, params, count, resp);
   if (st != WF_OK) {
      MURMUR_LOGW("colibri: %s failed (%d, HTTP %ld)", nsid, (int) st, resp->status);
   }
   return st;
}

/* The XRPC error name of a failed response, or "" -- for deciding, never for
 * the screen. */
static void
error_name(const wf_response *resp, char *out, size_t cap)
{
   out[0] = '\0';
   char *name = NULL;
   if (wf_xrpc_error(resp, &name, NULL) == WF_OK && name) {
      snprintf(out, cap, "%s", name);
   }
   free(name);
}

/* The XRPC error message of a failed response, or "" -- for deciding only. */
static void
error_message(const wf_response *resp, char *out, size_t cap)
{
   out[0] = '\0';
   char *message = NULL;
   if (wf_xrpc_error(resp, NULL, &message) == WF_OK && message) {
      snprintf(out, cap, "%s", message);
   }
   free(message);
}

/* Fail with a message: Colibri's own wording when it sent some, otherwise
 * the shared classification. */
static void
fail(murmur_job_result *r, wf_status st, const wf_response *resp, murmur_job_kind kind)
{
   murmur_session_describe_failure(r, st, kind);
   char *message = NULL;
   if (resp && wf_xrpc_error(resp, NULL, &message) == WF_OK && message && message[0]) {
      char hint[MURMUR_MESSAGE_MAX];
      snprintf(hint, sizeof hint, "%s", r->message);
      murmur_session_set_message(r, "Colibri said: %.100s\n%s", message, hint);
   }
   free(message);
}

static bool
signed_in(murmur_job_result *r)
{
   if (!g_session.wf) {
      murmur_session_set_message(r, "Sign in first.");
      return false;
   }
   return true;
}

static void
publish_after(void)
{
   /* A request can rotate the tokens (the agent refreshes inside it). */
   murmur_session_publish();
}

/* --- Spaces --- */

void
murmur_session_run_spaces(const murmur_job_input *in, murmur_job_result *r,
                          murmur_auth_state *state)
{
   (void) in;
   (void) state;
   if (!signed_in(r)) {
      return;
   }

   wf_response resp;
   const wf_status st = call(ROUTE_APPVIEW, MURMUR_NSID_LIST_COMMUNITIES, NULL, 0, NULL, &resp);
   publish_after();
   if (st != WF_OK) {
      fail(r, st, &resp, MURMUR_JOB_SPACES);
      wf_response_free(&resp);
      return;
   }

   murmur_space_list *list = malloc(sizeof(*list));
   if (!list) {
      wf_response_free(&resp);
      murmur_session_set_message(r, "Out of memory.");
      return;
   }
   const bool parsed = murmur_colibri_parse_spaces(resp.body, resp.body_len, list);
   wf_response_free(&resp);
   if (!parsed) {
      free(list);
      murmur_session_set_message(r, "Colibri sent a Spaces list Murmur could not read.");
      return;
   }

   SDL_LockMutex(g_session.lock);
   g_session.spaces = *list;
   char account[MURMUR_DID_MAX];
   snprintf(account, sizeof account, "%s", g_session.did);
   SDL_UnlockMutex(g_session.lock);

   murmur_colibri_cache_save_spaces(account, list);
   MURMUR_LOGI("colibri: %d Space(s)", list->count);
   free(list);
   r->ok = true;
}

/* --- Channels --- */

/* Carry the last-known unread markers of `community` onto a fresh list: from the
 * list in memory while it is still that Space's, else from its cache, because
 * another Space can be opened while this job runs. With neither, no markers. */
static void
keep_last_markers(const char *community, murmur_channel_list *list)
{
   char account[MURMUR_DID_MAX];
   SDL_LockMutex(g_session.lock);
   const bool shown = strcmp(g_session.channels.community, community) == 0;
   if (shown) {
      murmur_colibri_keep_unread(list, &g_session.channels);
   }
   snprintf(account, sizeof account, "%s", g_session.did);
   SDL_UnlockMutex(g_session.lock);
   if (shown) {
      return;
   }

   murmur_channel_list *last = malloc(sizeof(*last));
   if (last && murmur_colibri_cache_load_channels(account, community, last)) {
      murmur_colibri_keep_unread(list, last);
   }
   free(last);
}

void
murmur_session_run_channels(const murmur_job_input *in, murmur_job_result *r,
                            murmur_auth_state *state)
{
   (void) state;
   if (!signed_in(r)) {
      return;
   }

   const wf_xrpc_param params[] = { { "community", in->target } };
   wf_response resp;
   const wf_status st = call(ROUTE_APPVIEW, MURMUR_NSID_LIST_CHANNELS, params, 1, NULL, &resp);
   publish_after();
   if (st != WF_OK) {
      fail(r, st, &resp, MURMUR_JOB_CHANNELS);
      wf_response_free(&resp);
      return;
   }

   murmur_channel_list *list = malloc(sizeof(*list));
   if (!list) {
      wf_response_free(&resp);
      murmur_session_set_message(r, "Out of memory.");
      return;
   }
   const bool parsed = murmur_colibri_parse_channels(resp.body, resp.body_len, in->target, list);
   wf_response_free(&resp);
   if (!parsed) {
      free(list);
      murmur_session_set_message(r, "Colibri sent a channel list Murmur could not read.");
      return;
   }

   /* Categories are a second call, as in Colibri's client. They only change
    * the order and the headings, so a failure here keeps the flat list rather
    * than failing the Space: it is logged, never shown as an error. */
   const wf_status cst =
      call(ROUTE_APPVIEW, MURMUR_NSID_LIST_CATEGORIES, params, 1, NULL, &resp);
   publish_after();
   if (cst != WF_OK) {
      MURMUR_LOGW("colibri: categories unavailable (status %d), channels left flat", (int) cst);
   } else if (!murmur_colibri_apply_categories(resp.body, resp.body_len, list)) {
      MURMUR_LOGW("colibri: categories response unreadable, channels left flat");
   }
   wf_response_free(&resp);

   /* Unread state is a third read, also best effort: without it the list
    * keeps its last-known markers, and that is never shown as an error.
    * Cursors are written separately, once messages have been seen on the TV. */
   keep_last_markers(in->target, list);
   const wf_xrpc_param unread_params[] = {
      { "community", in->target },
      { "limit", "64" },
   };
   const wf_status ust =
      call(ROUTE_APPVIEW, MURMUR_NSID_LIST_UNREAD, unread_params, 2, NULL, &resp);
   publish_after();
   if (ust != WF_OK) {
      MURMUR_LOGW("colibri: unread state unavailable (status %d), markers kept", (int) ust);
   } else if (!murmur_colibri_apply_unread(resp.body, resp.body_len, list)) {
      MURMUR_LOGW("colibri: unread response unreadable, markers kept");
   }
   wf_response_free(&resp);

   char account[MURMUR_DID_MAX];
   SDL_LockMutex(g_session.lock);
   /* Only replace what is on screen if it is still this Space. */
   if (strcmp(g_session.channels.community, in->target) == 0) {
      g_session.channels = *list;
   }
   snprintf(account, sizeof account, "%s", g_session.did);
   SDL_UnlockMutex(g_session.lock);

   murmur_colibri_cache_save_channels(account, list);
   free(list);
   r->ok = true;
}

/* --- Messages --- */

static bool
holds(const murmur_message_list *list, const char *author, const char *rkey)
{
   for (int i = 0; i < list->count; i++) {
      if (strcmp(list->items[i].rkey, rkey) == 0 &&
          strcmp(list->items[i].author_did, author) == 0) {
         return true;
      }
   }
   return false;
}

/* Fetch the newest page of `channel` into the shared window and the cache.
 * Shared by the messages job and the reads around a send. With `rkey`, also
 * says whether this account's record of that key is on the page. */
static bool
fetch_messages(const char *channel, murmur_job_result *r, const char *rkey, bool *found)
{
   const wf_xrpc_param params[] = { { "channel", channel }, { "limit", MESSAGE_PAGE } };
   wf_response resp;
   const wf_status st = call(ROUTE_APPVIEW, MURMUR_NSID_LIST_MESSAGES, params, 2, NULL, &resp);
   publish_after();
   if (st != WF_OK) {
      fail(r, st, &resp, MURMUR_JOB_MESSAGES);
      wf_response_free(&resp);
      return false;
   }

   murmur_message_list *list = malloc(sizeof(*list));
   if (!list) {
      wf_response_free(&resp);
      murmur_session_set_message(r, "Out of memory.");
      return false;
   }
   const bool parsed = murmur_colibri_parse_messages(resp.body, resp.body_len, channel,
                                                     murmur_time_now(), list);
   wf_response_free(&resp);
   if (!parsed) {
      free(list);
      murmur_session_set_message(r, "Colibri sent messages Murmur could not read.");
      return false;
   }

   char account[MURMUR_DID_MAX];
   SDL_LockMutex(g_session.lock);
   if (murmur_message_list_same_channel(&g_session.messages, channel)) {
      g_session.messages = *list;
   }
   snprintf(account, sizeof account, "%s", g_session.did);
   SDL_UnlockMutex(g_session.lock);

   if (rkey) {
      *found = holds(list, account, rkey);
   }
   murmur_colibri_cache_save_messages(account, list);
   free(list);
   return true;
}

void
murmur_session_run_messages(const murmur_job_input *in, murmur_job_result *r,
                            murmur_auth_state *state)
{
   (void) state;
   if (signed_in(r) && fetch_messages(in->target, r, NULL, NULL)) {
      r->ok = true;
   }
}

/* --- Sending --- */

/* How long a saved record key may be written again. Colibri places a message by
 * when it arrived only while its key is under 15 minutes old; after that it
 * goes back to where the key says, above whatever was said since. */
#define UNSENT_REUSE_SECONDS (5 * 60)

static bool
unsent_is_fresh(void)
{
   int64_t then = 0;
   return wf_time_parse_rfc3339(g_session.unsent.created_at, &then) == WF_OK &&
          murmur_time_now() - then < UNSENT_REUSE_SECONDS;
}

/* Ask the AppView where this account's space repos live. A failure leaves
 * the mode UNKNOWN, which routes to the PDS, as Colibri's client does. */
static void
refresh_host_mode(void)
{
   wf_response resp;
   const wf_status st = call(ROUTE_APPVIEW, MURMUR_NSID_POLYFILL_STATUS, NULL, 0, NULL, &resp);
   g_session.host_mode = (st == WF_OK)
                            ? wf_colibri_parse_host_mode(resp.body, resp.body_len)
                            : WF_COLIBRI_HOST_UNKNOWN;
   g_session.host_mode_known = (st == WF_OK);
   wf_response_free(&resp);
   MURMUR_LOGI("colibri: space repos hosted by %s (mode %d)",
               wf_colibri_write_via_pds(g_session.host_mode) ? "the PDS" : "the AppView",
               (int) g_session.host_mode);
}

static wf_status
send_once(bool via_pds, const char *channel, const char *rkey, const char *text,
          const char *created_at, wf_response *resp)
{
   char *body = murmur_colibri_send_body(via_pds, channel, g_session.did, rkey, text, created_at);
   if (!body) {
      memset(resp, 0, sizeof(*resp));
      return WF_ERR_INVALID_ARG;
   }
   const wf_status st = via_pds
      ? call(ROUTE_PDS, MURMUR_NSID_SPACE_CREATE, NULL, 0, body, resp)
      : call(ROUTE_APPVIEW, MURMUR_NSID_POLYFILL_WRITES, NULL, 0, body, resp);
   cJSON_free(body);
   return st;
}

void
murmur_session_run_send(const murmur_job_input *in, murmur_job_result *r,
                        murmur_auth_state *state)
{
   (void) state;
   if (!signed_in(r)) {
      return;
   }
   if (!murmur_colibri_text_valid(in->text)) {
      murmur_session_set_message(r, "Write something first.");
      return;
   }

   /* The record key is minted once per message, so a retry, on the other
    * host or by pressing Y again, writes the same record, not a second copy. */
   char account[MURMUR_DID_MAX];
   SDL_LockMutex(g_session.lock);
   snprintf(account, sizeof account, "%s", g_session.did);
   SDL_UnlockMutex(g_session.lock);
   bool again = strcmp(g_session.unsent.account, account) == 0 &&
                strcmp(g_session.unsent.channel, in->target) == 0 &&
                strcmp(g_session.unsent.text, in->text) == 0;
   if (again && !unsent_is_fresh()) {
      /* Too old to write again: see whether it arrived before minting anew.
       * Without an answer nothing is written, and the key is kept. */
      bool landed = false;
      if (!fetch_messages(in->target, r, g_session.unsent.rkey, &landed)) {
         return;
      }
      if (landed) {
         g_session.unsent.text[0] = '\0';
         r->ok = true;
         return;
      }
      again = false;
   }
   if (!again) {
      char tid[WF_TID_LEN + 2];
      char stamp[MURMUR_STAMP_MAX];
      if (wf_tid_now(tid) != WF_OK ||
          wf_time_format_rfc3339(murmur_time_now(), stamp, sizeof stamp) != WF_OK) {
         murmur_session_set_message(r, "The console's clock could not be read.");
         return;
      }
      snprintf(g_session.unsent.account, sizeof g_session.unsent.account, "%s", account);
      snprintf(g_session.unsent.channel, sizeof g_session.unsent.channel, "%s", in->target);
      snprintf(g_session.unsent.text, sizeof g_session.unsent.text, "%s", in->text);
      snprintf(g_session.unsent.rkey, sizeof g_session.unsent.rkey, "%s", tid);
      snprintf(g_session.unsent.created_at, sizeof g_session.unsent.created_at, "%s", stamp);
   }
   const char *rkey = g_session.unsent.rkey;
   const char *created_at = g_session.unsent.created_at;

   if (!g_session.host_mode_known) {
      refresh_host_mode();
   }
   bool via_pds = wf_colibri_write_via_pds(g_session.host_mode);

   wf_response resp;
   wf_status st = send_once(via_pds, in->target, rkey, in->text, created_at, &resp);

   /* Wrong host: the mode changed under us (a migration finished, or the
    * cached mode was stale). Colibri's client re-reads the mode and tries
    * once more; so does Murmur, on the other host if the mode does not say. */
   if (st == WF_ERR_HTTP) {
      char name[64];
      char message[256];
      error_name(&resp, name, sizeof name);
      error_message(&resp, message, sizeof message);
      /* A stock PDS answers a Spaces write it does not serve as an
       * InvalidRequest whose message names com.atproto.space.*; that is the
       * same wrong-host case as the named errors (Colibri's isSpaceMethodUnserved). */
      if (murmur_colibri_send_retry(name, message, resp.status)) {
         if (wf_colibri_space_unserved(name, message)) {
            MURMUR_LOGW("colibri: Spaces writes unserved, retrying on the other host");
         } else {
            MURMUR_LOGW("colibri: send went to the wrong host (%s, HTTP %ld), retrying",
                        name[0] ? name : "no error name", resp.status);
         }
         wf_response_free(&resp);
         refresh_host_mode();
         bool next = wf_colibri_write_via_pds(g_session.host_mode);
         if (next == via_pds) {
            next = !via_pds;
         }
         via_pds = next;
         st = send_once(via_pds, in->target, rkey, in->text, created_at, &resp);
      }
   }
   publish_after();

   if (st != WF_OK) {
      /* The answer may have been lost, or this key refused because an earlier
       * try landed. The channel says which. */
      bool landed = false;
      murmur_job_result check;
      memset(&check, 0, sizeof check);
      if (fetch_messages(in->target, &check, rkey, &landed) && landed) {
         MURMUR_LOGI("colibri: the send had arrived");
         g_session.unsent.text[0] = '\0';
         r->ok = true;
      } else {
         fail(r, st, &resp, MURMUR_JOB_SEND);
      }
      wf_response_free(&resp);
      return;
   }
   wf_response_free(&resp);
   g_session.unsent.text[0] = '\0';
   MURMUR_LOGI("colibri: message sent via %s", via_pds ? "the PDS" : "the AppView");

   /* The send succeeded whatever the refresh does; a failed refresh only
    * means the new message appears on the next one. */
   r->ok = true;
   murmur_job_result refresh;
   memset(&refresh, 0, sizeof refresh);
   if (!fetch_messages(in->target, &refresh, NULL, NULL)) {
      murmur_session_set_message(r, "Sent. Press + to refresh.");
   }
}

/* --- Read cursors --- */

/* putReadCursors only. Colibri's own client also keeps a
 * social.colibri.beta.channel.read record in the account's personal space;
 * Murmur does not write that (#14). */
bool
murmur_session_run_read(const char *channel, const char *cursor)
{
   char *body = g_session.wf ? murmur_colibri_read_body(channel, cursor) : NULL;
   if (!body) {
      return true; /* nothing a retry would change */
   }
   wf_response resp;
   const wf_status st =
      call(ROUTE_APPVIEW, MURMUR_NSID_PUT_READ_CURSORS, NULL, 0, body, &resp);
   cJSON_free(body);
   publish_after();
   if (st != WF_OK) {
      MURMUR_LOGW("colibri: read cursor not written (status %d)", (int) st);
      wf_response_free(&resp);
      return false;
   }

   murmur_channel_list *copy = malloc(sizeof(*copy));
   char account[MURMUR_DID_MAX];
   bool changed = false;
   SDL_LockMutex(g_session.lock);
   if (copy && murmur_colibri_apply_read(resp.body, resp.body_len, channel, &g_session.channels)) {
      *copy = g_session.channels;
      changed = true;
   }
   snprintf(account, sizeof account, "%s", g_session.did);
   SDL_UnlockMutex(g_session.lock);
   wf_response_free(&resp);
   if (changed) {
      murmur_colibri_cache_save_channels(account, copy);
   } else {
      MURMUR_LOGW("colibri: read cursor written, marker left as it was");
   }
   free(copy);
   return true;
}

#endif /* MURMUR_HAS_WOLFRAM */

/* --- the frame-loop side --- */

const murmur_space_list *
murmur_session_spaces(void)
{
   return &g_session.spaces;
}

const murmur_channel_list *
murmur_session_channels(void)
{
   return &g_session.channels;
}

const murmur_message_list *
murmur_session_messages(void)
{
   return &g_session.messages;
}

/* What the cache files are keyed on. Read on the UI thread, where the worker
 * only ever replaces the string whole under the lock. */
static void
account_did(char *out, size_t cap)
{
   SDL_LockMutex(g_session.lock);
   snprintf(out, cap, "%s", g_session.did);
   SDL_UnlockMutex(g_session.lock);
}

static bool
begin_target(murmur_job_kind kind, const char *target, const char *text)
{
   murmur_job_input in;
   memset(&in, 0, sizeof in);
   if (target) {
      if (strlen(target) >= sizeof in.target) {
         return false;
      }
      snprintf(in.target, sizeof in.target, "%s", target);
   }
   if (text) {
      snprintf(in.text, sizeof in.text, "%s", text);
   }
   const bool ok = murmur_session_submit(kind, &in);
   memset(&in, 0, sizeof in);
   return ok;
}

bool
murmur_session_begin_spaces(void)
{
   if (!g_session.initialised) {
      return false;
   }
   char account[MURMUR_DID_MAX];
   account_did(account, sizeof account);

   SDL_LockMutex(g_session.lock);
   if (g_session.spaces.count == 0 && account[0]) {
      murmur_colibri_cache_load_spaces(account, &g_session.spaces);
   }
   SDL_UnlockMutex(g_session.lock);
   return begin_target(MURMUR_JOB_SPACES, NULL, NULL);
}

bool
murmur_session_begin_channels(const char *community_did)
{
   if (!g_session.initialised || !community_did || !community_did[0] ||
       strlen(community_did) >= MURMUR_ACTOR_DID_MAX) {
      return false;
   }
   char account[MURMUR_DID_MAX];
   account_did(account, sizeof account);

   SDL_LockMutex(g_session.lock);
   if (strcmp(g_session.channels.community, community_did) != 0) {
      if (!murmur_colibri_cache_load_channels(account, community_did, &g_session.channels)) {
         murmur_channel_list_reset(&g_session.channels);
         snprintf(g_session.channels.community, sizeof g_session.channels.community, "%s",
                  community_did);
      }
   }
   SDL_UnlockMutex(g_session.lock);
   return begin_target(MURMUR_JOB_CHANNELS, community_did, NULL);
}

bool
murmur_session_begin_messages(const char *channel)
{
   char canon[MURMUR_SPACE_REF_MAX];
   if (!g_session.initialised || !channel ||
       !wf_colibri_canonical_space(channel, canon, sizeof canon) || !canon[0]) {
      return false;
   }
   char account[MURMUR_DID_MAX];
   account_did(account, sizeof account);

   SDL_LockMutex(g_session.lock);
   if (!murmur_message_list_same_channel(&g_session.messages, canon)) {
      if (!murmur_colibri_cache_load_messages(account, canon, murmur_time_now(),
                                              &g_session.messages)) {
         murmur_message_list_reset(&g_session.messages);
         snprintf(g_session.messages.channel, sizeof g_session.messages.channel, "%s", canon);
      }
   }
   SDL_UnlockMutex(g_session.lock);
   return begin_target(MURMUR_JOB_MESSAGES, canon, NULL);
}

bool
murmur_session_begin_send(const char *channel, const char *text)
{
   char canon[MURMUR_SPACE_REF_MAX];
   if (!g_session.initialised || !murmur_colibri_text_valid(text) || !channel ||
       !wf_colibri_canonical_space(channel, canon, sizeof canon) || !canon[0]) {
      return false;
   }
   return begin_target(MURMUR_JOB_SEND, canon, text);
}

bool
murmur_session_queue_read(const char *channel, const char *cursor)
{
   char canon[MURMUR_SPACE_REF_MAX];
   /* Without a worker the write would stall the frame, so there is none. */
   if (!g_session.initialised || !g_session.thread || !channel || !cursor || !cursor[0] ||
       strlen(cursor) >= MURMUR_RKEY_MAX ||
       !wf_colibri_canonical_space(channel, canon, sizeof canon) || !canon[0]) {
      return false;
   }
   SDL_LockMutex(g_session.lock);
   bool ok = false;
   if (g_session.did[0]) {
      if (strcmp(g_session.read_account, g_session.did) != 0) {
         murmur_readqueue_reset(&g_session.reads);
         snprintf(g_session.read_account, sizeof g_session.read_account, "%s", g_session.did);
      }
      ok = murmur_readqueue_put(&g_session.reads, canon, cursor);
      if (ok) {
         SDL_CondSignal(g_session.wake);
      }
   }
   SDL_UnlockMutex(g_session.lock);
   return ok;
}
