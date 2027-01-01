/*
 * Sending a message when the answer is lost. See `make pairing`.
 *
 * The two Wolfram calls below stand in front of the library's own and play a
 * server that holds the records written to it. Nothing goes over the network.
 */
#include "atproto/session.h"
#include "atproto/session_internal.h"

#include <cjson/cJSON.h>
#include <wolfram/agent.h>
#include <wolfram/xrpc.h>

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void murmur_test_set_root(const char *path);

#define CHANNEL "at://did:plc:owner/space/social.colibri.beta.community/abc"
#define OTHER "at://did:plc:owner/space/social.colibri.beta.community/def"
#define ACCOUNT "did:plc:me"

static struct { char rkey[32], text[64]; } records[16];
static int stored;
/* What happens to writes and reads. */
static bool lose_answer, unreachable;
/* The link goes as soon as a write has landed. */
static bool drop_after_write;
/* The channel does not list the newest record yet. */
static bool slow_index;

static wf_status
reply(wf_response *out, wf_status st, long http, const char *body)
{
   memset(out, 0, sizeof(*out));
   out->status = http;
   out->body = body ? strdup(body) : NULL;
   out->body_len = body ? strlen(body) : 0;
   return st;
}

static const char *
field(const cJSON *o, const char *name)
{
   const char *s = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, name));
   return s ? s : "";
}

wf_status
wf_xrpc_procedure_via(wf_xrpc_client *client, const char *proxy_did, const char *nsid,
                      const char *json_body, wf_response *out)
{
   (void) client;
   (void) proxy_did;
   (void) nsid;
   if (unreachable) {
      return reply(out, WF_ERR_NETWORK, 0, NULL);
   }
   cJSON *root = cJSON_Parse(json_body);
   /* The PDS takes a record; the AppView takes a list of writes. */
   const cJSON *write = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(root, "writes"), 0);
   const char *rkey = field(write ? write : root, "rkey");
   const char *text =
      field(cJSON_GetObjectItemCaseSensitive(write ? write : root, write ? "value" : "record"),
            "text");
   for (int i = 0; i < stored; i++) {
      if (strcmp(records[i].rkey, rkey) == 0) {
         cJSON_Delete(root);
         return reply(out, WF_ERR_HTTP, 400,
                      "{\"error\":\"InvalidRequest\","
                      "\"message\":\"Something with that ID already exists.\"}");
      }
   }
   if (stored < 16) {
      snprintf(records[stored].rkey, sizeof records[0].rkey, "%s", rkey);
      snprintf(records[stored].text, sizeof records[0].text, "%s", text);
      stored++;
   }
   cJSON_Delete(root);
   if (drop_after_write) {
      unreachable = true;
   }
   return lose_answer ? reply(out, WF_ERR_TIMEOUT, 0, NULL) : reply(out, WF_OK, 200, "{}");
}

wf_status
wf_xrpc_query_params_via(wf_xrpc_client *client, const char *proxy_did, const char *nsid,
                         const wf_xrpc_param *params, size_t count, wf_response *out)
{
   (void) client;
   (void) proxy_did;
   (void) params;
   (void) count;
   if (unreachable) {
      return reply(out, WF_ERR_NETWORK, 0, NULL);
   }
   if (!strstr(nsid, "listMessages")) {
      return reply(out, WF_OK, 200, "{}");
   }
   static char body[8192];
   size_t n = (size_t) snprintf(body, sizeof body, "{\"messages\":[");
   for (int i = stored - 1 - (slow_index ? 1 : 0); i >= 0; i--) {
      n += (size_t) snprintf(body + n, sizeof body - n,
         "{\"uri\":\"at://" ACCOUNT "/x/%s\",\"rkey\":\"%s\",\"text\":\"%s\","
         "\"createdAt\":\"2026-01-01T00:00:00Z\",\"author\":{\"did\":\"" ACCOUNT "\"}}%s",
         records[i].rkey, records[i].rkey, records[i].text, i ? "," : "");
   }
   snprintf(body + n, sizeof body - n, "]}");
   return reply(out, WF_OK, 200, body);
}

static int failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static bool
send(const char *channel, const char *text)
{
   murmur_job_result r;
   if (!murmur_session_begin_send(channel, text)) {
      return false;
   }
   for (int i = 0; i < 500; i++) {
      if (murmur_session_poll(&r)) {
         return r.ok;
      }
      SDL_Delay(10);
   }
   return false;
}

static void
backdate(void)
{
   snprintf(g_session.unsent.created_at, sizeof g_session.unsent.created_at, "%s",
            "2000-01-01T00:00:00Z");
}

int
main(int argc, char **argv)
{
   murmur_test_set_root(argc > 1 ? argv[1] : ".");
   (void) murmur_session_init();
   g_session.wf = wf_agent_new("http://127.0.0.1:1");
   CHECK(g_session.wf != NULL);
   snprintf(g_session.did, sizeof g_session.did, "%s", ACCOUNT);

   /* The server took it but the answer was lost: it is sent. */
   lose_answer = true;
   CHECK(send(CHANNEL, "one"));
   CHECK(stored == 1);

   /* Lost, and the channel cannot be re-read either: Y writes it once. */
   unreachable = false;
   lose_answer = true;
   stored = 0;
   g_session.host_mode_known = true;
   /* The write lands, then the link drops before anything is read back. */
   drop_after_write = true;
   CHECK(!send(CHANNEL, "two"));
   CHECK(stored == 1);
   drop_after_write = false;
   unreachable = false;
   lose_answer = false;
   CHECK(send(CHANNEL, "two"));
   CHECK(stored == 1);

   /* Once sent, the same words again are a new message. */
   CHECK(send(CHANNEL, "two"));
   CHECK(stored == 2);

   /* A write that never arrived is simply sent by the next try. */
   unreachable = true;
   CHECK(!send(CHANNEL, "three"));
   unreachable = false;
   CHECK(send(CHANNEL, "three"));
   CHECK(stored == 3);

   /* Edited words, or another channel, are a different message. */
   drop_after_write = true;
   lose_answer = true;
   CHECK(!send(CHANNEL, "four"));
   drop_after_write = false;
   unreachable = false;
   lose_answer = false;
   CHECK(send(CHANNEL, "four, edited"));
   CHECK(stored == 5);
   CHECK(send(OTHER, "four"));
   CHECK(stored == 6);

   /* Not listed yet when read back: the next try finds it. */
   slow_index = true;
   lose_answer = true;
   CHECK(!send(CHANNEL, "five"));
   slow_index = false;
   lose_answer = false;
   CHECK(send(CHANNEL, "five"));
   CHECK(stored == 7);

   /* The AppView's write shape, as for an account it hosts. */
   g_session.host_mode = WF_COLIBRI_HOST_POLYFILL;
   lose_answer = true;
   drop_after_write = true;
   CHECK(!send(CHANNEL, "six"));
   drop_after_write = false;
   unreachable = false;
   lose_answer = false;
   CHECK(send(CHANNEL, "six"));
   CHECK(stored == 8);

   /* Long after the try: an old key is looked for, never written again. */
   lose_answer = true;
   drop_after_write = true;
   CHECK(!send(CHANNEL, "seven"));
   drop_after_write = false;
   unreachable = false;
   lose_answer = false;
   backdate();
   CHECK(send(CHANNEL, "seven"));
   CHECK(stored == 9);

   unreachable = true;
   CHECK(!send(CHANNEL, "eight"));
   backdate();
   CHECK(!send(CHANNEL, "eight"));
   unreachable = false;
   char old_key[32];
   snprintf(old_key, sizeof old_key, "%s", g_session.unsent.rkey);
   SDL_Delay(2);
   CHECK(send(CHANNEL, "eight"));
   CHECK(stored == 10);
   CHECK(strcmp(records[9].rkey, old_key) != 0);

   murmur_session_shutdown();
   printf("%d checks, %d failures\n", checks, failures);
   return failures != 0;
}
