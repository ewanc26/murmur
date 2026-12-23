#pragma once

/*
 * The body and reply of the relay's `takeCallback` (docs/oauth.md). Pure; the
 * call itself is session_oauth.c's, over Wolfram's transport.
 */

#include "atproto/oauth_code.h"
#include "atproto/oauth_port.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MURMUR_RELAY_SERVICE  "https://croft.click"
#define MURMUR_NSID_RELAY_TAKE "click.croft.oauth.takeCallback"

typedef enum {
   MURMUR_RELAY_PENDING = 0,
   MURMUR_RELAY_CONSUMED,     /* already read: an earlier reply was lost */
   MURMUR_RELAY_COMPLETE,     /* `code` or `error` is set, with `iss` */
   MURMUR_RELAY_RATE_LIMITED,
   MURMUR_RELAY_UNREACHABLE,  /* including a reply that cannot be read */
} murmur_relay_status;

typedef struct {
   char code[MURMUR_OAUTH_AUTHCODE_MAX];
   char iss[MURMUR_OAUTH_ISSUER_MAX];
   char error[65];
} murmur_relay_answer;

bool murmur_relay_body(const char *state, char *out, size_t out_size);
murmur_relay_status murmur_relay_parse(const char *json, size_t len,
                                       murmur_relay_answer *out);

#ifdef __cplusplus
}
#endif
