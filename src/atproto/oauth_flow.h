#pragma once

/*
 * One console sign-in, start to finish: begin, show the request, wait for the
 * relay or a typed code, exchange it and check what was granted. It blocks, so
 * it runs on the session's worker. Everything it waits on is a hook, so the
 * host tests run it without a network or a clock.
 */

#include "atproto/oauth_port.h"
#include "atproto/oauth_relay.h"
#include "atproto/oauth_scope.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MURMUR_OAUTH_POLL_MS      3000u
#define MURMUR_OAUTH_POLL_MAX_MS 30000u
#define MURMUR_OAUTH_WAIT_MAX_MS (5u * 60u * 1000u)
#define MURMUR_OAUTH_TICK_MS       100u

typedef struct {
   uint32_t (*now_ms)(void *userdata);
   void (*sleep_ms)(uint32_t ms, void *userdata);
   bool (*cancelled)(void *userdata);
   /* True once for each string the person has typed. */
   bool (*take_manual)(char *out, size_t out_size, void *userdata);
   void (*show)(const murmur_oauth_request *request, const char *match_code,
                void *userdata);
   /* Something to tell the person while still waiting. */
   void (*note)(const char *message, void *userdata);
   murmur_relay_status (*poll)(const char *state, murmur_relay_answer *out,
                               void *userdata);
   void *userdata;
} murmur_oauth_hooks;

/*
 * Returns MURMUR_OAUTH_OK with `record` and `grant` filled. Otherwise `message`
 * says what happened, for the person, and `record` is wiped. A session that was
 * granted too little to read with is revoked before returning.
 */
murmur_oauth_status murmur_oauth_flow_run(const murmur_oauth_port *port,
                                          const char *handle,
                                          const murmur_oauth_hooks *hooks,
                                          murmur_oauth_record *record,
                                          murmur_oauth_grant *grant,
                                          char *message, size_t message_size);

#ifdef __cplusplus
}
#endif
