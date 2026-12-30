/*
 * Console OAuth: everything on Murmur's side of atproto/oauth_port.h, against a
 * fake backend and a fake clock. No authorisation server or relay is involved,
 * so nothing here says that signing in works.
 */

#include "test_oauth.h"

#include "app/signin.h"
#include "atproto/oauth_code.h"
#include "atproto/oauth_flow.h"
#include "atproto/session.h"
#include "cache/oauth_store.h"
#include "util/userdata.h"
#include "cache/session_store.h"
#include "util/rng.h"

#include <SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void murmur_test_set_root(const char *path);
void murmur_test_set_user(uint32_t user);
bool murmur_session_resume_oauth(murmur_job_result *r, murmur_auth_state *state);
int murmur_test_user_reads(void);
void murmur_session_say_signed_in(murmur_job_result *r, bool saved, bool erased,
                                  bool revoked);

static int *s_checks;
static int *s_failures;

#define CHECK(cond)                                                            \
   do {                                                                        \
      (*s_checks)++;                                                           \
      if (!(cond)) {                                                           \
         (*s_failures)++;                                                      \
         fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
      }                                                                        \
   } while (0)

/* The vectors docs/oauth.md publishes for every client. */
#define STATE  "c29tZS1yYW5kb20tc3RhdGUtdmFsdWUtZm9yLXRlc3Rz"
#define CODE   "cod-0123456789abcdef"
#define ISSUER "https://pds.example.com"
#define MATCH  "D21F-0EDF"
#define MANUAL CODE ".47943552"

/* --- strings --- */

static void
test_strings(void)
{
   printf("- oauth handles, match code and typed code\n");

   char out[MURMUR_OAUTH_HANDLE_MAX];
   CHECK(murmur_oauth_normalise_handle("  @Alice.Example.COM ", out, sizeof(out)));
   CHECK(strcmp(out, "alice.example.com") == 0);
   const char *const bad[] = { "",          "did:plc:abc123",  "a@example.com",
                               "https://x.y", "nodot",         "a..b",
                               ".a.b",      "a.b.",            "a b.example" };
   for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
      CHECK(!murmur_oauth_normalise_handle(bad[i], out, sizeof(out)));
   }
   CHECK(!murmur_oauth_normalise_handle("alice.example.com", out, 8));

   char match[MURMUR_OAUTH_MATCH_SIZE];
   murmur_oauth_match_code(STATE, match);
   CHECK(strcmp(match, MATCH) == 0);

   char code[MURMUR_OAUTH_AUTHCODE_MAX];
   CHECK(murmur_oauth_manual_code(MANUAL, STATE, ISSUER, code, sizeof(code)));
   CHECK(strcmp(code, CODE) == 0);
   CHECK(murmur_oauth_manual_code(" cod-01234567 89abcdef . 47943552 ", STATE, ISSUER,
                                  code, sizeof(code)));
   CHECK(!murmur_oauth_manual_code(CODE ".47943553", STATE, ISSUER, code, sizeof(code)));
   CHECK(code[0] == '\0');
   CHECK(!murmur_oauth_manual_code("cod-1123456789abcdef.47943552", STATE, ISSUER,
                                   code, sizeof(code)));
   CHECK(!murmur_oauth_manual_code(MANUAL, "another-state", ISSUER, code, sizeof(code)));
   CHECK(!murmur_oauth_manual_code(MANUAL, STATE, "https://evil.example", code,
                                   sizeof(code)));
   CHECK(!murmur_oauth_manual_code(CODE, STATE, ISSUER, code, sizeof(code)));
   CHECK(!murmur_oauth_manual_code(MANUAL, STATE, ISSUER, code, 4));
}

/* --- scope --- */

#define AUD "?aud=did:web:api.colibri.social%23colibri_appview"
#define READS                                                                  \
   "atproto rpc:social.colibri.beta.actor.listCommunities" AUD                 \
   " rpc:social.colibri.beta.community.listChannels" AUD                       \
   " rpc:social.colibri.beta.channel.listMessages" AUD
#define SPACE "space:social.colibri.beta.channel.text"

static void
test_scope(void)
{
   printf("- oauth granted scope\n");

   murmur_oauth_grant g = murmur_oauth_check_scope(MURMUR_OAUTH_SCOPE);
   CHECK(g.sign_in && g.categories && g.unread && g.mark_read);
   CHECK(g.send_appview && g.send_pds);
   CHECK(strstr(MURMUR_OAUTH_SCOPE, "transition:") == NULL);
   CHECK(strstr(MURMUR_OAUTH_SCOPE, "include:") == NULL);
   CHECK(strstr(MURMUR_OAUTH_SCOPE, "blob:") == NULL);

   g = murmur_oauth_check_scope(READS);
   CHECK(g.sign_in);
   CHECK(!g.categories && !g.unread && !g.mark_read && !g.send_appview && !g.send_pds);

   /* lxm= form, parameters swapped, several methods in one, aud unencoded. */
   g = murmur_oauth_check_scope(
      "rpc?aud=did:web:api.colibri.social#colibri_appview"
      "&lxm=social.colibri.beta.actor.listCommunities"
      "&lxm=social.colibri.beta.community.listChannels"
      "&lxm=social.colibri.beta.channel.listMessages atproto");
   CHECK(g.sign_in);
   g = murmur_oauth_check_scope(
      "atproto rpc:social.colibri.beta.actor.listCommunities?aud=*"
      " rpc:social.colibri.beta.community.listChannels?aud=*"
      " rpc:social.colibri.beta.channel.listMessages?aud=*");
   CHECK(g.sign_in);

   CHECK(!murmur_oauth_check_scope("").sign_in);
   CHECK(!murmur_oauth_check_scope(NULL).sign_in);
   CHECK(!murmur_oauth_check_scope("atproto transition:generic").sign_in);
   /* Another service, no audience, or no atproto. */
   CHECK(!murmur_oauth_check_scope(
             "atproto rpc:social.colibri.beta.actor.listCommunities?aud=did:web:x%23y"
             " rpc:social.colibri.beta.community.listChannels" AUD
             " rpc:social.colibri.beta.channel.listMessages" AUD)
             .sign_in);
   CHECK(!murmur_oauth_check_scope(
             "atproto rpc:social.colibri.beta.actor.listCommunities"
             " rpc:social.colibri.beta.community.listChannels" AUD
             " rpc:social.colibri.beta.channel.listMessages" AUD)
             .sign_in);
   CHECK(!murmur_oauth_check_scope(&(READS)[8]).sign_in);

   CHECK(murmur_oauth_check_scope(SPACE "?authority=*").send_pds);
   CHECK(murmur_oauth_check_scope(
            "space?authority=*&spaceType=social.colibri.beta.channel.text")
            .send_pds);
   CHECK(!murmur_oauth_check_scope(SPACE "?collection=social.colibri.beta.message").send_pds);
   CHECK(!murmur_oauth_check_scope(SPACE "?authority=*&skey=general").send_pds);
   CHECK(!murmur_oauth_check_scope(SPACE "?authority=*&action=read").send_pds);
   CHECK(!murmur_oauth_check_scope(SPACE "?authority=*&collection=other.thing").send_pds);
   CHECK(!murmur_oauth_check_scope("space:social.colibri.beta.channel.voice?authority=*")
             .send_pds);

   /* An AppView write is only used once the status call says to. */
   CHECK(!murmur_oauth_check_scope("rpc:social.colibri.beta.polyfill.applyWrites" AUD)
             .send_appview);
}

/* --- relay messages --- */

static murmur_relay_status
parse(const char *json, murmur_relay_answer *a)
{
   return murmur_relay_parse(json, strlen(json), a);
}

static void
test_relay(void)
{
   printf("- oauth relay messages\n");

   char body[64];
   CHECK(murmur_relay_body("abc", body, sizeof(body)));
   CHECK(strcmp(body, "{\"state\":\"abc\"}") == 0);
   CHECK(!murmur_relay_body(STATE, body, 16));

   murmur_relay_answer a;
   CHECK(parse("{\"status\":\"pending\"}", &a) == MURMUR_RELAY_PENDING);
   CHECK(parse("{\"status\":\"consumed\"}", &a) == MURMUR_RELAY_CONSUMED);
   CHECK(parse("{\"status\":\"complete\",\"code\":\"c\",\"iss\":\"" ISSUER "\"}", &a) ==
         MURMUR_RELAY_COMPLETE);
   CHECK(strcmp(a.code, "c") == 0 && strcmp(a.iss, ISSUER) == 0);
   CHECK(parse("{\"status\":\"complete\",\"error\":\"access_denied\"}", &a) ==
         MURMUR_RELAY_COMPLETE);
   CHECK(strcmp(a.error, "access_denied") == 0);
   CHECK(parse("{\"status\":\"complete\"}", &a) == MURMUR_RELAY_UNREACHABLE);
   CHECK(parse("{\"status\":\"complete\",\"code\":7}", &a) == MURMUR_RELAY_UNREACHABLE);
   CHECK(parse("<html>", &a) == MURMUR_RELAY_UNREACHABLE);
   CHECK(a.code[0] == '\0');
}

/* --- the store --- */

static void
file_path(char *out, size_t size, const char *root, const char *name)
{
   snprintf(out, size, "%s/%s", root, name);
}

static size_t
slurp(const char *path, unsigned char *out, size_t size)
{
   FILE *f = fopen(path, "rb");
   if (!f) {
      return 0;
   }
   const size_t n = fread(out, 1, size, f);
   fclose(f);
   return n;
}

static void
spit(const char *path, const unsigned char *data, size_t n)
{
   FILE *f = fopen(path, "wb");
   if (f) {
      fwrite(data, 1, n, f);
      fclose(f);
   }
}

static murmur_oauth_record
record_for(const char *session)
{
   murmur_oauth_record r;
   memset(&r, 0, sizeof(r));
   snprintf(r.did, sizeof(r.did), "did:plc:tester");
   snprintf(r.handle, sizeof(r.handle), "tester.example.com");
   snprintf(r.issuer, sizeof(r.issuer), ISSUER);
   snprintf(r.scope, sizeof(r.scope), "%s", MURMUR_OAUTH_SCOPE);
   snprintf(r.session, sizeof(r.session), "%s", session);
   return r;
}

static void
test_store(const char *root)
{
   printf("- oauth store\n");

   static unsigned char old_file[20000], new_file[20000];
   char dat[512], tmp[512], key[512];
   (void) root;
   CHECK(murmur_userdata_init(2) == MURMUR_USERDATA_READY);
   CHECK(murmur_oauth_store_clear());
   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);
   CHECK(murmur_oauth_store_clear());
   CHECK(murmur_user_path(dat, sizeof(dat), "oauth.dat"));
   CHECK(murmur_user_path(tmp, sizeof(tmp), "oauth.tmp"));
   CHECK(murmur_user_path(key, sizeof(key), "oauth.key"));
   CHECK(strstr(dat, "00000001") == NULL);

   murmur_oauth_record out;
   CHECK(!murmur_oauth_store_exists());
   CHECK(!murmur_oauth_store_load(&out));
   CHECK(slurp(key, old_file, sizeof(old_file)) == 0); /* a load makes no key */

   const murmur_oauth_record a = record_for("refresh-AAAA");
   const murmur_oauth_record b = record_for("refresh-BBBB");
   CHECK(murmur_oauth_store_save(&a));
   CHECK(murmur_oauth_store_exists());
   CHECK(murmur_oauth_store_load(&out));
   CHECK(memcmp(&out, &a, sizeof(a)) == 0);

   const size_t old_size = slurp(dat, old_file, sizeof(old_file));
   CHECK(old_size > 0);
   bool plain = false;
   for (size_t i = 0; i + 12 <= old_size; i++) {
      plain |= memcmp(old_file + i, "refresh-AAAA", 12) == 0;
   }
   CHECK(!plain);

   /* Each Wii U user has their own. */
   CHECK(murmur_userdata_init(2) == MURMUR_USERDATA_READY);
   CHECK(!murmur_oauth_store_load(&out));
   CHECK(murmur_oauth_store_save(&b));
   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);
   CHECK(murmur_oauth_store_load(&out) && strcmp(out.session, "refresh-AAAA") == 0);
   CHECK(murmur_userdata_init(2) == MURMUR_USERDATA_READY);
   CHECK(murmur_oauth_store_clear());
   CHECK(!murmur_oauth_store_exists());

   /* With no user identified nothing is read or written, and clearing has
    * nothing to fail at. */
   CHECK(murmur_userdata_init(0) == MURMUR_USERDATA_NO_USER);
   CHECK(!murmur_oauth_store_save(&a));
   CHECK(!murmur_oauth_store_load(&out));
   CHECK(!murmur_oauth_store_exists());
   CHECK(murmur_oauth_store_clear());

   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);
   CHECK(murmur_oauth_store_load(&out));

   /* Power cut after the temporary file was written, before the old one went:
    * the temporary file is the newer token. */
   CHECK(murmur_oauth_store_save(&b));
   const size_t new_size = slurp(dat, new_file, sizeof(new_file));
   spit(dat, old_file, old_size);
   spit(tmp, new_file, new_size);
   CHECK(murmur_oauth_store_load(&out) && strcmp(out.session, "refresh-BBBB") == 0);
   CHECK(slurp(tmp, old_file + old_size, 1) == 0);

   /* Cut between removing the old file and renaming. */
   remove(dat);
   spit(tmp, new_file, new_size);
   CHECK(murmur_oauth_store_exists());
   CHECK(murmur_oauth_store_load(&out) && strcmp(out.session, "refresh-BBBB") == 0);

   /* Cut while writing the temporary file: the old one still holds. */
   spit(tmp, new_file, new_size / 2);
   CHECK(murmur_oauth_store_load(&out) && strcmp(out.session, "refresh-BBBB") == 0);

   /* A save over either leftover still works. */
   remove(dat);
   spit(tmp, new_file, new_size);
   CHECK(murmur_oauth_store_save(&a));
   CHECK(murmur_oauth_store_load(&out) && strcmp(out.session, "refresh-AAAA") == 0);

   /* Damage reads as nothing, and leaves nothing behind in `out`. */
   const size_t n = slurp(dat, new_file, sizeof(new_file));
   spit(dat, new_file, n - 3);
   remove(tmp);
   CHECK(!murmur_oauth_store_load(&out));
   CHECK(out.session[0] == '\0' && out.did[0] == '\0');

   /* A field with no room for its terminator is refused, not clipped. */
   static murmur_oauth_record full;
   full = a;
   memset(full.session, 'x', sizeof(full.session));
   CHECK(!murmur_oauth_store_save(&full));

   CHECK(murmur_oauth_store_clear());
   CHECK(slurp(dat, old_file, 1) == 0 && slurp(key, old_file, 1) == 0);
}

/* --- a fake backend --- */

static struct {
   int begins, completes, revokes, opens;
   murmur_oauth_status begin, complete, revoke, open;
   const char *granted;
   unsigned expires_in;
   char code[MURMUR_OAUTH_AUTHCODE_MAX];
   bool rotate;
} fake;

static void
fake_reset(void)
{
   memset(&fake, 0, sizeof(fake));
   fake.granted = MURMUR_OAUTH_SCOPE;
}

static murmur_oauth_status
fake_begin(const char *handle, const char *client_id, const char *redirect_uri,
           const char *scope, murmur_oauth_request *out, char *message, size_t size)
{
   (void) handle;
   (void) message;
   (void) size;
   fake.begins++;
   if (strcmp(client_id, MURMUR_OAUTH_CLIENT_ID) != 0 ||
       strcmp(redirect_uri, MURMUR_OAUTH_REDIRECT_URI) != 0 ||
       strcmp(scope, MURMUR_OAUTH_SCOPE) != 0) {
      return MURMUR_OAUTH_FAILED;
   }
   snprintf(out->url, sizeof(out->url), ISSUER "/oauth/authorize?request_uri=req-1");
   snprintf(out->state, sizeof(out->state), STATE);
   snprintf(out->issuer, sizeof(out->issuer), ISSUER);
   out->expires_in = fake.expires_in;
   return fake.begin;
}

static murmur_oauth_status
fake_complete(const murmur_oauth_request *request, const char *code, const char *iss,
              murmur_oauth_record *out, char *message, size_t size)
{
   (void) request;
   (void) iss;
   (void) message;
   (void) size;
   fake.completes++;
   snprintf(fake.code, sizeof(fake.code), "%s", code);
   *out = record_for("refresh-1");
   snprintf(out->scope, sizeof(out->scope), "%s", fake.granted);
   return fake.complete;
}

static murmur_oauth_status
fake_revoke(const murmur_oauth_record *record)
{
   (void) record;
   fake.revokes++;
   return fake.revoke;
}

static murmur_oauth_status
fake_open(const murmur_oauth_record *record, murmur_oauth_persist_fn persist,
          void *userdata, struct wf_agent **out)
{
   fake.opens++;
   *out = NULL;
   if (fake.rotate) {
      murmur_oauth_record next = *record;
      snprintf(next.session, sizeof(next.session), "refresh-2");
      if (!persist(&next, userdata)) {
         return MURMUR_OAUTH_FAILED;
      }
   }
   return fake.open;
}

static int s_configured;

static murmur_oauth_status
fake_configure(const char *ca_path, murmur_oauth_rng_fn rng, void *userdata)
{
   (void) ca_path;
   (void) userdata;
   s_configured += rng != NULL;
   return MURMUR_OAUTH_OK;
}

static const murmur_oauth_port FAKE = { fake_configure, fake_begin, fake_complete,
                                        fake_revoke, fake_open };

/* --- the flow, against a fake clock --- */

static struct {
   uint32_t now;
   uint32_t cancel_at, manual_at, manual_again_at;
   const char *manual, *manual_again;
   murmur_relay_status answers[8];
   int answer_count, polls, notes, shown;
   uint32_t poll_times[8];
   const char *iss, *error;
} sim;

static void
sim_reset(uint32_t start)
{
   memset(&sim, 0, sizeof(sim));
   sim.now = start;
   sim.iss = ISSUER;
}

static uint32_t sim_now(void *u) { (void) u; return sim.now; }
static void sim_sleep(uint32_t ms, void *u) { (void) u; sim.now += ms; }
static bool sim_cancelled(void *u) { (void) u; return sim.cancel_at && sim.now >= sim.cancel_at; }

static bool
sim_manual(char *out, size_t size, void *u)
{
   (void) u;
   if (sim.manual && sim.now >= sim.manual_at) {
      snprintf(out, size, "%s", sim.manual);
      sim.manual = NULL;
      return true;
   }
   if (!sim.manual && sim.manual_again && sim.now >= sim.manual_again_at) {
      snprintf(out, size, "%s", sim.manual_again);
      sim.manual_again = NULL;
      return true;
   }
   return false;
}

static void
sim_show(const murmur_oauth_request *request, const char *match, void *u)
{
   (void) request;
   (void) u;
   sim.shown += strcmp(match, MATCH) == 0;
}

static void sim_note(const char *m, void *u) { (void) m; (void) u; sim.notes++; }

static murmur_relay_status
sim_poll(const char *state, murmur_relay_answer *out, void *u)
{
   (void) state;
   (void) u;
   memset(out, 0, sizeof(*out));
   const int i = sim.polls++;
   if (i < 8) {
      sim.poll_times[i] = sim.now;
   }
   const murmur_relay_status st =
      i < sim.answer_count ? sim.answers[i] : MURMUR_RELAY_PENDING;
   if (st == MURMUR_RELAY_COMPLETE) {
      snprintf(out->iss, sizeof(out->iss), "%s", sim.iss);
      if (sim.error) {
         snprintf(out->error, sizeof(out->error), "%s", sim.error);
      } else {
         snprintf(out->code, sizeof(out->code), "%s", CODE);
      }
   }
   return st;
}

static const murmur_oauth_hooks HOOKS = {
   sim_now, sim_sleep, sim_cancelled, sim_manual, sim_show, sim_note, sim_poll, NULL,
};

static murmur_oauth_record s_record;
static char s_message[MURMUR_MESSAGE_MAX];

static murmur_oauth_status
run(const char *handle)
{
   murmur_oauth_grant grant;
   return murmur_oauth_flow_run(&FAKE, handle, &HOOKS, &s_record, &grant, s_message,
                                sizeof(s_message));
}

static void
test_flow(void)
{
   printf("- oauth sign-in flow\n");

   /* Through the relay. */
   fake_reset();
   sim_reset(1000);
   sim.answers[1] = MURMUR_RELAY_COMPLETE;
   sim.answer_count = 2;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_OK);
   CHECK(sim.shown == 1 && sim.polls == 2);
   CHECK(sim.poll_times[0] == 1000 + MURMUR_OAUTH_POLL_MS);
   CHECK(strcmp(fake.code, CODE) == 0);
   CHECK(strcmp(s_record.did, "did:plc:tester") == 0);

   /* Typed: a wrong one is reported and the wait goes on. */
   fake_reset();
   sim_reset(0);
   sim.manual = CODE ".00000000";
   sim.manual_at = 500;
   sim.manual_again = MANUAL;
   sim.manual_again_at = 900;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_OK);
   CHECK(sim.notes == 1 && sim.polls == 0 && strcmp(fake.code, CODE) == 0);

   fake_reset();
   sim_reset(0);
   sim.cancel_at = 700;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_FAILED);
   CHECK(fake.completes == 0 && s_message[0] != '\0');

   /* The window is the request's when shorter, across a clock wrap. */
   fake_reset();
   fake.expires_in = 10;
   sim_reset(UINT32_MAX - 2000);
   const uint32_t start = sim.now;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_FAILED);
   CHECK(sim.now - start >= 10000 && sim.now - start < 10500);
   CHECK(sim.polls == 3);

   fake_reset();
   sim_reset(0);
   CHECK(run("tester.example.com") == MURMUR_OAUTH_FAILED);
   CHECK(sim.now >= MURMUR_OAUTH_WAIT_MAX_MS &&
         sim.now < MURMUR_OAUTH_WAIT_MAX_MS + 500);

   /* Rate limiting doubles the wait. */
   fake_reset();
   sim_reset(0);
   sim.answers[0] = sim.answers[1] = MURMUR_RELAY_RATE_LIMITED;
   sim.answers[2] = MURMUR_RELAY_UNREACHABLE;
   sim.answers[3] = MURMUR_RELAY_COMPLETE;
   sim.answer_count = 4;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_OK);
   CHECK(sim.poll_times[1] - sim.poll_times[0] == 6000);
   CHECK(sim.poll_times[2] - sim.poll_times[1] == 12000);
   CHECK(sim.poll_times[3] - sim.poll_times[2] == 12000);

   /* A lost reply is reported, and the typed code still finishes. */
   fake_reset();
   sim_reset(0);
   sim.answers[0] = MURMUR_RELAY_CONSUMED;
   sim.answer_count = 1;
   sim.manual = MANUAL;
   sim.manual_at = 5000;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_OK);
   CHECK(sim.notes == 1);

   /* A reply from another server never reaches the token endpoint. */
   fake_reset();
   sim_reset(0);
   sim.iss = "https://evil.example";
   sim.answers[0] = MURMUR_RELAY_COMPLETE;
   sim.answer_count = 1;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_FAILED);
   CHECK(fake.completes == 0 && s_record.session[0] == '\0');

   fake_reset();
   sim_reset(0);
   sim.error = "access_denied";
   sim.answers[0] = MURMUR_RELAY_COMPLETE;
   sim.answer_count = 1;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_REJECTED);
   CHECK(fake.completes == 0);

   fake_reset();
   sim_reset(0);
   CHECK(run("did:plc:abc") == MURMUR_OAUTH_FAILED);
   CHECK(fake.begins == 0);

   fake_reset();
   fake.begin = MURMUR_OAUTH_UNREACHABLE;
   sim_reset(0);
   CHECK(run("tester.example.com") == MURMUR_OAUTH_UNREACHABLE);
   CHECK(sim.shown == 0 && s_message[0] != '\0');

   fake_reset();
   fake.complete = MURMUR_OAUTH_REJECTED;
   sim_reset(0);
   sim.manual = MANUAL;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_REJECTED);
   CHECK(s_record.session[0] == '\0' && fake.revokes == 0);

   /* Granted too little: the session is revoked, not kept. */
   fake_reset();
   fake.granted = "atproto";
   sim_reset(0);
   sim.manual = MANUAL;
   CHECK(run("tester.example.com") == MURMUR_OAUTH_REJECTED);
   CHECK(fake.revokes == 1 && s_record.session[0] == '\0');

   murmur_oauth_grant grant;
   CHECK(murmur_oauth_flow_run(NULL, "tester.example.com", &HOOKS, &s_record, &grant,
                               s_message, sizeof(s_message)) == MURMUR_OAUTH_FAILED);
}

/* --- through the session's worker and the screen --- */

static bool
finished(murmur_job_result *out)
{
   for (int i = 0; i < 500; i++) {
      if (murmur_session_poll(out)) {
         return true;
      }
      SDL_Delay(10);
   }
   return false;
}

static bool
waiting(void)
{
   for (int i = 0; i < 500; i++) {
      murmur_session_lock();
      const bool shown = murmur_session_oauth_url()[0] != '\0';
      murmur_session_unlock();
      if (shown) {
         return true;
      }
      SDL_Delay(10);
   }
   return false;
}

static murmur_input
press(murmur_button button)
{
   murmur_input in;
   memset(&in, 0, sizeof(in));
   in.pressed[button] = true;
   return in;
}

static void
test_session(const char *root)
{
   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);
   printf("- oauth through the session and sign-in screen\n");

   static const unsigned char SEED[64] = { 7, 1, 9 };
   CHECK(murmur_rng_init(SEED, sizeof(SEED)));
   murmur_test_set_user(1);
   murmur_oauth_store_clear();
   murmur_session_store_clear();

   /* Without a backend there is no console OAuth at all. */
   const int reads = murmur_test_user_reads();
   murmur_session_init();
   CHECK(murmur_test_user_reads() == reads); /* no backend, no nn::act */
   CHECK(!murmur_session_console_oauth_available());
   CHECK(!murmur_session_begin_console_oauth("tester.example.com"));
   murmur_session_shutdown();

   murmur_oauth_port_set(&FAKE);
   fake_reset();
   murmur_session_init();
   CHECK(murmur_session_console_oauth_available());
   CHECK(s_configured == 1);

   /* B gives up, from the screen. */
   murmur_signin form;
   murmur_signin_init(&form);
   murmur_job_result result;
   CHECK(murmur_session_begin_console_oauth("tester.example.com"));
   CHECK(waiting());
   CHECK(strcmp(murmur_session_oauth_match(), MATCH) == 0);
   murmur_input back = press(MURMUR_BTN_BACK);
   CHECK(murmur_signin_update(&form, &back) == MURMUR_SIGNIN_STAY);
   CHECK(finished(&result) && !result.ok);
   CHECK(murmur_session_oauth_url()[0] == '\0');
   CHECK(!murmur_oauth_store_exists());

   /* A opens the keyboard; the code typed there signs in. An app-password
    * session for the same account is retired. */
   murmur_stored_session legacy;
   memset(&legacy, 0, sizeof(legacy));
   snprintf(legacy.did, sizeof(legacy.did), "did:plc:tester");
   CHECK(murmur_session_store_save(&legacy));
   CHECK(murmur_session_begin_console_oauth("tester.example.com"));
   CHECK(waiting());
   murmur_input confirm = press(MURMUR_BTN_CONFIRM);
   CHECK(murmur_signin_update(&form, &confirm) == MURMUR_SIGNIN_STAY);
   CHECK(form.entering_code);
   murmur_session_oauth_submit_code(MANUAL);
   CHECK(finished(&result) && result.ok && result.kind == MURMUR_JOB_OAUTH_CONSOLE);
   CHECK(murmur_session_state() == MURMUR_AUTH_SIGNED_IN);
   CHECK(strcmp(murmur_session_handle(), "tester.example.com") == 0);
   CHECK(murmur_oauth_store_exists());
   CHECK(!murmur_session_store_exists());
   murmur_input nothing;
   memset(&nothing, 0, sizeof(nothing));
   murmur_signin_update(&form, &nothing);
   CHECK(!form.entering_code && form.manual[0] == '\0');
   murmur_session_shutdown();

   /* The next start resumes it, and rotated tokens reach the card. */
   fake.rotate = true;
   murmur_session_init();
   CHECK(murmur_session_has_saved());
   CHECK(murmur_session_begin_resume());
   CHECK(finished(&result) && result.ok);
   murmur_oauth_record out;
   CHECK(murmur_oauth_store_load(&out) && strcmp(out.session, "refresh-2") == 0);

   CHECK(murmur_session_begin_logout());
   CHECK(finished(&result) && result.ok && result.message[0] == '\0');
   CHECK(fake.revokes == 1 && !murmur_oauth_store_exists());
   CHECK(murmur_session_state() == MURMUR_AUTH_SIGNED_OUT);

   /* An unreachable server keeps the session; a refusal ends it. */
   fake.rotate = false;
   out = record_for("refresh-1");
   CHECK(murmur_oauth_store_save(&out));
   fake.open = MURMUR_OAUTH_UNREACHABLE;
   CHECK(murmur_session_begin_resume());
   CHECK(finished(&result) && !result.ok && murmur_oauth_store_exists());
   fake.open = MURMUR_OAUTH_REJECTED;
   CHECK(murmur_session_begin_resume());
   CHECK(finished(&result) && !result.ok && !murmur_oauth_store_exists());

   /* Signing out clears the card even when revocation fails, and says so. */
   fake.revoke = MURMUR_OAUTH_UNREACHABLE;
   CHECK(murmur_oauth_store_save(&out));
   CHECK(murmur_session_begin_logout());
   CHECK(finished(&result) && result.message[0] != '\0');
   CHECK(!murmur_oauth_store_exists());

   char stuck[512];
   CHECK(murmur_user_path(stuck, sizeof(stuck), "oauth.dat"));
   for (int revocable = 0; revocable < 2; revocable++) {
      fake.revoke = revocable ? MURMUR_OAUTH_OK : MURMUR_OAUTH_UNREACHABLE;
      CHECK(murmur_oauth_store_save(&out));
      CHECK(chmod(stuck, 0400) == 0);
      CHECK(murmur_session_begin_logout());
      CHECK(finished(&result));
      CHECK(strstr(result.message, "could not be erased") != NULL);
      CHECK((strstr(result.message, "did not confirm") != NULL) == !revocable);
      CHECK(chmod(stuck, 0600) == 0);
      CHECK(murmur_oauth_store_clear());
   }

   /* Everything left behind at once still fits, down to the last sentence. */
   char folder[512], kept[512];
   CHECK(murmur_user_path(folder, sizeof(folder), "kept-0"));
   CHECK(murmur_user_path(kept, sizeof(kept), "kept-0/session.dat"));
   (void) mkdir(folder, 0777);
   for (int revocable = 0; revocable < 2; revocable++) {
      fake.revoke = revocable ? MURMUR_OAUTH_OK : MURMUR_OAUTH_UNREACHABLE;
      spit(kept, (const unsigned char *) "kept", 4);
      CHECK(murmur_oauth_store_save(&out));
      CHECK(chmod(stuck, 0400) == 0);
      CHECK(murmur_session_begin_logout());
      CHECK(finished(&result));
      CHECK(strstr(result.message, "could not be erased and may return: see the README."));
      CHECK(strstr(result.message, "could not be read is still on the card"));
      const size_t n = strlen(result.message);
      CHECK(n > 0 && result.message[n - 1] == '.');
      CHECK(chmod(stuck, 0600) == 0);
      CHECK(murmur_oauth_store_clear());
   }
   CHECK(remove(kept) == 0 && rmdir(folder) == 0);
   fake.revoke = MURMUR_OAUTH_UNREACHABLE;

   /* One that will not even open is not taken for gone. */
   CHECK(murmur_oauth_store_save(&out));
   CHECK(chmod(stuck, 0000) == 0);
   CHECK(!murmur_oauth_store_exists());
   CHECK(murmur_session_begin_logout());
   CHECK(finished(&result) && strstr(result.message, "could not be erased") != NULL);
   CHECK(strstr(result.message, "did not confirm") != NULL);
   CHECK(chmod(stuck, 0600) == 0);
   CHECK(murmur_oauth_store_clear());

   /* Both stores stuck: said once. */
   murmur_stored_session both;
   memset(&both, 0, sizeof(both));
   snprintf(both.did, sizeof(both.did), "did:plc:tester");
   CHECK(murmur_session_store_save(&both));
   CHECK(murmur_oauth_store_save(&out));
   char password[512];
   CHECK(murmur_user_path(password, sizeof(password), "session.dat"));
   CHECK(chmod(stuck, 0400) == 0 && chmod(password, 0400) == 0);
   CHECK(murmur_session_begin_logout());
   CHECK(finished(&result));
   const char *first = strstr(result.message, "could not be erased");
   CHECK(first && !strstr(first + 1, "could not be erased"));
   CHECK(chmod(stuck, 0600) == 0 && chmod(password, 0600) == 0);
   CHECK(murmur_oauth_store_clear());
   murmur_session_store_clear();
   fake.revoke = MURMUR_OAUTH_UNREACHABLE;

   /* A second sign-in revokes the session it replaces. */
   fake_reset();
   CHECK(murmur_oauth_store_save(&out));
   CHECK(murmur_session_begin_console_oauth("tester.example.com"));
   CHECK(waiting());
   murmur_session_oauth_submit_code(MANUAL);
   CHECK(finished(&result) && result.ok && fake.revokes == 1);

   /* Signing out of it leaves another account's app password on the card. */
   memset(&legacy, 0, sizeof(legacy));
   snprintf(legacy.did, sizeof(legacy.did), "did:plc:someoneelse");
   CHECK(murmur_session_store_save(&legacy));
   CHECK(murmur_session_begin_logout());
   CHECK(finished(&result) && result.ok);
   CHECK(!murmur_oauth_store_exists() && murmur_session_store_exists());
   /* Signing out of the password session then removes it. */
   CHECK(murmur_session_begin_logout());
   CHECK(finished(&result) && !murmur_session_store_exists());

   /* An older sign-in whose owner cannot be checked is left, and said. */
   char held[512];
   file_path(held, sizeof(held), root, "held-logout");
   char cmd[1100];
   snprintf(cmd, sizeof(cmd),
            "rm -rf '%s' && mkdir -p '%s/users' && "
            "printf garbage > '%s/users/legacy-claim' && "
            "printf older > '%s/session.dat'", held, held, held, held);
   CHECK(system(cmd) == 0);
   murmur_test_set_root(held);
   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_begin_logout());
   CHECK(finished(&result) && result.ok);
   CHECK(strstr(result.message, "Signed out. An older sign-in was left on the card") != NULL);
   char older[600];
   file_path(older, sizeof(older), held, "session.dat");
   CHECK(access(older, F_OK) == 0);

   /* Everything sign-out has to say, at once, arrives whole. */
   char oauth_dat[512];
   CHECK(murmur_user_path(oauth_dat, sizeof(oauth_dat), "oauth.dat"));
   for (int unmarked = 0; unmarked < 2; unmarked++) {
      if (unmarked) {
         char marks[1200];
         snprintf(marks, sizeof(marks), "rm -rf '%s/users/legacy-quarantine' "
                  "'%s/users/0/legacy-refused'", held, held);
         CHECK(system(marks) == 0);
         murmur_userdata_set_marks_fail_for_test(true);
      }
      fake.revoke = MURMUR_OAUTH_UNREACHABLE;
      CHECK(murmur_oauth_store_save(&out));
      CHECK(chmod(oauth_dat, 0400) == 0);
      CHECK(murmur_session_begin_logout());
      CHECK(finished(&result));
      CHECK(strstr(result.message, "did not confirm") != NULL);
      CHECK(strstr(result.message, "could not be erased") != NULL);
      CHECK(strstr(result.message, unmarked ? "may come back." : "card, unchecked.") != NULL);
      CHECK(chmod(oauth_dat, 0600) == 0);
      CHECK(murmur_oauth_store_clear());
   }
   murmur_userdata_set_marks_fail_for_test(false);
   fake.revoke = MURMUR_OAUTH_UNREACHABLE;

   /* A key that will not erase is reported, not silently left: the card is
    * not clean, and sign-out has to say so. */
   char oauth_key[512];
   CHECK(murmur_user_path(oauth_key, sizeof(oauth_key), "oauth.key"));
   CHECK(murmur_oauth_store_save(&out));
   CHECK(chmod(oauth_key, 0400) == 0);
   CHECK(!murmur_oauth_store_clear());
   CHECK(!murmur_oauth_store_exists());
   CHECK(access(oauth_key, F_OK) == 0);
   CHECK(chmod(oauth_key, 0600) == 0);
   CHECK(murmur_oauth_store_clear());
   CHECK(access(oauth_key, F_OK) != 0);

   /* A password sign-in says every part that applies. */
   for (int bits = 0; bits < 8; bits++) {
      const bool saved = bits & 1, erased = bits & 2, revoked = bits & 4;
      murmur_job_result said;
      memset(&said, 0, sizeof(said));
      murmur_session_say_signed_in(&said, saved, erased, revoked);
      CHECK((strstr(said.message, "not saved to the SD card") != NULL) == !saved);
      CHECK((strstr(said.message, "could not be erased") != NULL) == !erased);
      CHECK((said.message[0] == '\0') == (saved && erased && revoked));
      CHECK(strlen(said.message) < sizeof(said.message) - 1);
      CHECK((strstr(said.message, "not revoked") != NULL) == !revoked);
   }
   murmur_test_set_root(root);
   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);

   /* A file that cannot be read is kept for another try. */
   CHECK(murmur_oauth_store_save(&out));
   char dat[512];
   CHECK(murmur_user_path(dat, sizeof(dat), "oauth.dat"));
   spit(dat, (const unsigned char *) "damaged", 7);
   CHECK(murmur_session_begin_resume());
   CHECK(finished(&result) && !result.ok && murmur_oauth_store_exists());
   murmur_oauth_store_clear();

   /* One that cannot be read does not hide a saved app password, and stays. */
   const char *const broken[] = { "oauth.dat", "oauth.tmp" };
   for (int i = 0; i < 2; i++) {
      CHECK(murmur_oauth_store_save(&out));
      char path[512];
      CHECK(murmur_user_path(path, sizeof(path), broken[i]));
      if (i) {
         CHECK(remove(dat) == 0); /* a first save cut short */
      }
      spit(path, (const unsigned char *) "damaged", 7);

      murmur_job_result said;
      murmur_auth_state state = MURMUR_AUTH_SIGNED_OUT;
      memset(&said, 0, sizeof(said));
      murmur_session_store_clear();
      CHECK(murmur_session_resume_oauth(&said, &state)); /* nothing else to try */
      CHECK(strstr(said.message, "could not be read") != NULL);

      CHECK(murmur_session_store_save(&legacy));
      memset(&said, 0, sizeof(said));
      CHECK(!murmur_session_resume_oauth(&said, &state));
      CHECK(strstr(said.message, "could not be read") != NULL);
      CHECK(strstr(said.message, "other saved sign-in") != NULL);
      CHECK(!said.ok && state == MURMUR_AUTH_SIGNED_OUT);
      CHECK(murmur_oauth_store_exists() && murmur_session_store_exists());
      CHECK(murmur_oauth_store_clear());
      CHECK(murmur_session_store_clear());
   }

   /* A new sign-in keeps one that cannot be read, and its key, aside. */
   char kept_dat[512], kept_key[512], live_key[512];
   CHECK(murmur_user_path(kept_dat, sizeof(kept_dat), "kept-0/oauth.dat"));
   CHECK(murmur_user_path(kept_key, sizeof(kept_key), "kept-0/oauth.key"));
   CHECK(murmur_user_path(live_key, sizeof(live_key), "oauth.key"));
   for (int k = 0; k < 8; k++) {
      char name[16], old[512], command[600];
      snprintf(name, sizeof(name), "kept-%d", k);
      CHECK(murmur_user_path(old, sizeof(old), name));
      snprintf(command, sizeof(command), "rm -rf '%s'", old);
      CHECK(system(command) == 0);
   }
   for (int full = 0; full < 2; full++) {
      CHECK(murmur_oauth_store_save(&out));
      spit(dat, (const unsigned char *) "damaged", 7);
      char kept_dir[512];
      if (full) {
         for (int k = 0; k < 8; k++) {
            char name[16];
            snprintf(name, sizeof(name), "kept-%d", k);
            CHECK(murmur_user_path(kept_dir, sizeof(kept_dir), name));
            (void) mkdir(kept_dir, 0777);
         }
      }
      fake_reset();
      CHECK(murmur_session_begin_console_oauth("tester.example.com"));
      CHECK(waiting());
      murmur_session_oauth_submit_code(MANUAL);
      CHECK(finished(&result));
      FILE *f = fopen(full ? dat : kept_dat, "rb");
      char held[8] = { 0 };
      CHECK(f && fread(held, 1, 7, f) == 7 && strcmp(held, "damaged") == 0);
      if (f) {
         fclose(f);
      }
      CHECK(access(full ? live_key : kept_key, F_OK) == 0);
      CHECK(strstr(result.message, full ? "Not signed in" : "kept on the card") != NULL);
      CHECK(result.ok == !full);
      CHECK(strlen(result.message) < sizeof(result.message) - 1);
      CHECK(murmur_userdata_has_kept() == !full);
      CHECK(result.can_discard == (full != 0));
      if (full) {
         char password[512], device[512], earlier[512];
         CHECK(murmur_user_path(password, sizeof(password), "session.dat"));
         CHECK(murmur_user_path(device, sizeof(device), "device.key"));
         CHECK(murmur_user_path(earlier, sizeof(earlier), "kept-3/oauth.dat"));
         CHECK(murmur_session_store_save(&legacy));
         spit(earlier, (const unsigned char *) "earlier", 7);
         CHECK(murmur_userdata_init(2) == MURMUR_USERDATA_READY);
         CHECK(murmur_oauth_store_save(&out));
         CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);

         /* One that cannot be erased keeps its key, and nothing proceeds. */
         CHECK(chmod(dat, 0400) == 0);
         CHECK(murmur_session_discard_oauth() == MURMUR_OAUTH_DISCARD_FAILED);
         CHECK(access(dat, F_OK) == 0 && access(live_key, F_OK) == 0);
         CHECK(chmod(dat, 0600) == 0);
         spit(dat, (const unsigned char *) "damaged", 7);

         /* Nor is it done while the key will not go: half-erased, it is zeros. */
         CHECK(chmod(live_key, 0400) == 0);
         CHECK(murmur_session_discard_oauth() == MURMUR_OAUTH_DISCARD_FAILED);
         CHECK(access(live_key, F_OK) == 0);
         CHECK(chmod(live_key, 0600) == 0);
         spit(dat, (const unsigned char *) "damaged", 7);
         CHECK(murmur_session_discard_oauth() == MURMUR_OAUTH_DISCARD_ERASED);
         CHECK(!murmur_oauth_store_present() && access(live_key, F_OK) != 0);
         CHECK(access(password, F_OK) == 0 && access(device, F_OK) == 0);
         CHECK(access(earlier, F_OK) == 0);
         CHECK(murmur_userdata_init(2) == MURMUR_USERDATA_READY);
         CHECK(murmur_oauth_store_load(&out));
         CHECK(murmur_oauth_store_clear());
         CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);

         fake_reset();
         CHECK(murmur_session_begin_console_oauth("tester.example.com"));
         CHECK(waiting());
         murmur_session_oauth_submit_code(MANUAL);
         CHECK(finished(&result) && result.ok && !result.can_discard);
         /* One that can be read is never discarded. */
         CHECK(murmur_session_discard_oauth() == MURMUR_OAUTH_DISCARD_REFUSED);
         CHECK(murmur_oauth_store_present());
         CHECK(remove(earlier) == 0);
         murmur_session_store_clear();
      }

      /* Signing out erases what is live, and says what is still kept. */
      CHECK(murmur_session_begin_logout());
      CHECK(finished(&result));
      CHECK(!murmur_oauth_store_exists());
      CHECK(access(kept_dat, F_OK) == (full ? -1 : 0));
      if (!full) {
         CHECK(strstr(result.message, "still on the card") != NULL);
         CHECK(remove(kept_dat) == 0 && remove(kept_key) == 0);
      }
      for (int k = 0; k < 8; k++) {
         char name[16];
         snprintf(name, sizeof(name), "kept-%d", k);
         CHECK(murmur_user_path(kept_dir, sizeof(kept_dir), name));
         (void) rmdir(kept_dir);
      }
   }

   /* A key left as zeros by a cut-short erase is never sealed with while
    * nothing may depend on it. */
   char zeroed[512];
   CHECK(murmur_user_path(zeroed, sizeof(zeroed), "oauth.key"));
   static const unsigned char ZEROS[32];
   spit(zeroed, ZEROS, sizeof(ZEROS));
   CHECK(murmur_oauth_store_save(&out));
   unsigned char now_key[32] = { 0 };
   FILE *kf = fopen(zeroed, "rb");
   CHECK(kf && fread(now_key, 1, sizeof(now_key), kf) == sizeof(now_key) &&
         memcmp(now_key, ZEROS, sizeof(ZEROS)) != 0);
   if (kf) {
      fclose(kf);
   }
   CHECK(murmur_oauth_store_clear());

   /* A session already sealed under zeros, as an earlier build could write
    * it (made from record_for("refresh-AAAA") with made-up data). It still
    * reads, is not erasable as unreadable, and its key is left while it is
    * there: replacing it ahead of the file would lose the sign-in to a
    * failed save. */
   static const unsigned char SEALED[] = {
      0x4d, 0x55, 0x52, 0x4d, 0x55, 0x52, 0x4f, 0x41, 0x01, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
      0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x61, 0x0e, 0x02, 0x0f,
      0x65, 0x36, 0x33, 0x5b, 0xfd, 0xe4, 0xf1, 0x61, 0xf1, 0x67, 0xf7, 0x6d,
      0x38, 0x13, 0x6f, 0x1b, 0x4f, 0x23, 0x38, 0x30, 0x14, 0x86, 0x7f, 0x4f,
      0x49, 0xd8, 0xa1, 0x2f, 0x14, 0x52, 0x9e, 0xd5, 0xc1, 0x2a, 0x1b, 0x7b,
      0xad, 0x33, 0xcf, 0xcf, 0x42, 0xc1, 0x1e, 0xe5, 0xa7, 0xc7, 0x3b, 0xdd,
      0xf1, 0x43, 0xe8, 0x51, 0xbc, 0x7b, 0xa6, 0xab, 0x20, 0xe3, 0xf3, 0x88,
      0xf8, 0x96, 0x07, 0xc8, 0xa8, 0x4b, 0xa5, 0x8c, 0x8f, 0xfb, 0x7b, 0x78,
      0xb7, 0x8c, 0x5f, 0x5e, 0x33, 0x29, 0xbe, 0x3e, 0xf5, 0x11, 0xca, 0x6f,
   };
   spit(dat, SEALED, sizeof(SEALED));
   spit(zeroed, ZEROS, sizeof(ZEROS));
   CHECK(murmur_oauth_store_load(&out));
   CHECK(strcmp(out.session, "refresh-AAAA") == 0);
   CHECK(murmur_session_discard_oauth() == MURMUR_OAUTH_DISCARD_REFUSED);
   CHECK(access(dat, F_OK) == 0 && access(zeroed, F_OK) == 0);
   CHECK(murmur_oauth_store_save(&out));
   CHECK(murmur_oauth_store_load(&out));
   kf = fopen(zeroed, "rb");
   CHECK(kf && fread(now_key, 1, sizeof(now_key), kf) == sizeof(now_key) &&
         memcmp(now_key, ZEROS, sizeof(ZEROS)) == 0);
   if (kf) {
      fclose(kf);
   }
   CHECK(murmur_oauth_store_clear());

   /* The same when only an unfinished save is there. */
   char zero_tmp[512];
   CHECK(murmur_user_path(zero_tmp, sizeof(zero_tmp), "oauth.tmp"));
   spit(zero_tmp, SEALED, sizeof(SEALED));
   spit(zeroed, ZEROS, sizeof(ZEROS));
   CHECK(murmur_oauth_store_save(&out));
   kf = fopen(zeroed, "rb");
   CHECK(kf && fread(now_key, 1, sizeof(now_key), kf) == sizeof(now_key) &&
         memcmp(now_key, ZEROS, sizeof(ZEROS)) == 0);
   if (kf) {
      fclose(kf);
   }
   CHECK(murmur_oauth_store_clear());

   /* Good files are not erased, even a save still in its temporary file. */
   CHECK(murmur_oauth_store_save(&out));
   char spare[512];
   CHECK(murmur_user_path(spare, sizeof(spare), "oauth.tmp"));
   CHECK(rename(dat, spare) == 0);
   CHECK(murmur_session_discard_oauth() == MURMUR_OAUTH_DISCARD_REFUSED);
   CHECK(access(spare, F_OK) == 0 && access(zeroed, F_OK) == 0);
   /* Nor one whose key will not open. */
   CHECK(chmod(zeroed, 0000) == 0);
   CHECK(murmur_session_discard_oauth() == MURMUR_OAUTH_DISCARD_REFUSED);
   CHECK(chmod(zeroed, 0600) == 0);
   CHECK(access(spare, F_OK) == 0);
   CHECK(murmur_oauth_store_clear());

   /* One that will not even open is not known to be bad: nothing is erased. */
   CHECK(murmur_oauth_store_save(&out));
   spit(dat, (const unsigned char *) "damaged", 7);
   CHECK(chmod(dat, 0000) == 0);
   CHECK(murmur_session_discard_oauth() == MURMUR_OAUTH_DISCARD_REFUSED);
   CHECK(chmod(dat, 0600) == 0);
   CHECK(access(dat, F_OK) == 0 && access(zeroed, F_OK) == 0);
   CHECK(murmur_oauth_store_clear());

   /* Nothing is asked unprompted: only the next press of Sign in does, once. */
   murmur_signin asked;
   murmur_signin_init(&asked);
   snprintf(asked.identifier, sizeof(asked.identifier), "tester.example.com");
   asked.focus = MURMUR_SIGNIN_ROWS - 1;
   asked.offer_discard = true;
   const murmur_input go = press(MURMUR_BTN_CONFIRM);
   CHECK(murmur_signin_update(&asked, &go) == MURMUR_SIGNIN_ASK_DISCARD);
   /* After Cancel the message still says to press Sign in, so it asks again. */
   CHECK(murmur_signin_update(&asked, &go) == MURMUR_SIGNIN_ASK_DISCARD);
   /* Leaving the screen or changing the form drops the offer. */
   const murmur_input leave = press(MURMUR_BTN_BACK);
   CHECK(murmur_signin_update(&asked, &leave) == MURMUR_SIGNIN_BACK);
   CHECK(!asked.offer_discard);
   asked.offer_discard = true;
   asked.focus = 1;
   CHECK(murmur_signin_update(&asked, &go) == MURMUR_SIGNIN_STAY);
   CHECK(!asked.offer_discard);

   /* After a confirmed erase, whatever came of it, Sign in just signs in. */
   const murmur_oauth_discard outcomes[] = { MURMUR_OAUTH_DISCARD_ERASED,
                                             MURMUR_OAUTH_DISCARD_REFUSED,
                                             MURMUR_OAUTH_DISCARD_FAILED };
   for (int i = 0; i < 3; i++) {
      murmur_signin_init(&asked);
      snprintf(asked.identifier, sizeof(asked.identifier), "tester.example.com");
      asked.focus = MURMUR_SIGNIN_ROWS - 1;
      asked.offer_discard = true;
      /* A failed erase may have removed the session files before it stopped. */
      CHECK(murmur_signin_discarded(&asked, outcomes[i]) ==
            (outcomes[i] != MURMUR_OAUTH_DISCARD_REFUSED));
      CHECK(murmur_signin_update(&asked, &go) == MURMUR_SIGNIN_SUBMIT);
      CHECK((asked.status[0] == '\0') == (outcomes[i] == MURMUR_OAUTH_DISCARD_ERASED));
      CHECK((strstr(asked.status, "users/<n>/") != NULL) ==
            (outcomes[i] != MURMUR_OAUTH_DISCARD_ERASED));
   }

   /* Cancel is first, so a second press of A does not erase. */
   static murmur_popup popup;
   murmur_signin_ask_discard(&popup);
   CHECK(popup.open && popup.count == 2 && popup.selected == 0);
   CHECK(popup.items[0].kind == MURMUR_POPUP_CANCEL);
   CHECK(popup.items[1].kind == MURMUR_POPUP_DISCARD_OAUTH);
   CHECK(strstr(popup.items[1].label, "oauth.dat, oauth.tmp and oauth.key") != NULL);
   CHECK(strstr(popup.title, "QR-code sign-in") != NULL);
   const murmur_input again = press(MURMUR_BTN_CONFIRM);
   const int chosen = murmur_popup_update(&popup, &again);
   CHECK(chosen == 0 && popup.items[chosen].kind == MURMUR_POPUP_CANCEL);

   /* An unknown Wii U user gets no OAuth session. */
   murmur_session_shutdown();
   murmur_test_set_user(0);
   CHECK(murmur_userdata_init(0) == MURMUR_USERDATA_NO_USER);
   murmur_session_init();
   CHECK(!murmur_session_console_oauth_available());
   murmur_session_shutdown();
   murmur_test_set_user(1);
   murmur_session_init();
   /* Named, but with no folder: not offered, since saving would fail. */
   CHECK(!murmur_session_console_oauth_available());
   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_console_oauth_available());

   /* Another user's session is not theirs to resume or revoke. */
   CHECK(murmur_userdata_init(2) == MURMUR_USERDATA_READY);
   CHECK(murmur_oauth_store_save(&out));
   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_has_saved());
   CHECK(murmur_userdata_init(2) == MURMUR_USERDATA_READY);
   CHECK(murmur_oauth_store_clear());
   CHECK(murmur_userdata_init(1) == MURMUR_USERDATA_READY);
   murmur_session_store_clear();

   murmur_session_shutdown();
   murmur_oauth_port_set(NULL);
   murmur_rng_shutdown();
}

void
murmur_test_oauth(const char *root, int *checks, int *failures)
{
   s_checks = checks;
   s_failures = failures;

   static const unsigned char SEED[64] = { 3, 1, 4 };
   CHECK(murmur_rng_init(SEED, sizeof(SEED)));
   test_strings();
   test_scope();
   test_relay();
   test_store(root);
   test_flow();
   test_session(root);
}
