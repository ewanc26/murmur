/*
 * How the OAuth-node client is set up. See `make pairing`.
 *
 * The two Wolfram functions below stand in front of the library's own, which
 * needs a shared libwolfram. Nothing goes over the network.
 */
#include "atproto/session.h"
#include "util/rng.h"

#include <wolfram/agent.h>
#include <wolfram/oauth_pairing.h>

#include <SDL.h>
#include <stdio.h>
#include <string.h>

void murmur_test_set_root(const char *path);

static const wf_xrpc_client *set_client;
static wf_tls_rng_fn set_fn;
static wf_status set_status = WF_ERR_UNSUPPORTED;
static unsigned runs;
static int run_had_rng;

wf_status
wf_xrpc_client_set_tls_rng(wf_xrpc_client *client, wf_tls_rng_fn fn, void *userdata)
{
   (void) userdata;
   set_client = client;
   set_fn = fn;
   return set_status;
}

wf_status
wf_oauth_pair_run(wf_xrpc_client *client, const char *handle,
                  const wf_oauth_pair_hooks *hooks, wf_oauth_pair_poll *out)
{
   (void) handle;
   (void) hooks;
   (void) out;
   runs++;
   run_had_rng = client == set_client && set_fn == murmur_rng_mbedtls;
   return WF_ERR_TIMEOUT;
}

static int failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static int
pair(murmur_job_result *r)
{
   memset(r, 0, sizeof(*r));
   set_client = NULL;
   set_fn = NULL;
   if (!murmur_session_begin_oauth("http://127.0.0.1:1", "a.example")) {
      return 0;
   }
   for (int i = 0; i < 500; i++) {
      if (murmur_session_poll(r)) {
         return 1;
      }
      SDL_Delay(10);
   }
   return 0;
}

int
main(int argc, char **argv)
{
   murmur_test_set_root(argc > 1 ? argv[1] : ".");
   (void) murmur_session_init();

   murmur_job_result r;
   CHECK(pair(&r));
   CHECK(runs == 1);
   CHECK(run_had_rng);

   set_status = WF_ERR_INVALID_ARG;
   CHECK(pair(&r));
   CHECK(runs == 1);
   CHECK(!r.ok);
   CHECK(strcmp(r.message, "Could not set up the OAuth-node client.") == 0);

   murmur_session_shutdown();
   printf("%d checks, %d failures\n", checks, failures);
   return failures != 0;
}
