#pragma once

/*
 * The strings a person handles during console sign-in: the handle they type,
 * the match code they compare and the manual string they may type back
 * (docs/oauth.md, with the test vectors every client shares).
 */

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MURMUR_OAUTH_MATCH_SIZE   10  /* XXXX-XXXX */
#define MURMUR_OAUTH_AUTHCODE_MAX 513
#define MURMUR_OAUTH_MANUAL_MAX   (MURMUR_OAUTH_AUTHCODE_MAX + 16)

/* Trim, drop a leading @ and lower-case. False for anything that is not a
 * handle: a DID, an email address, a URL, or a name with no dot. */
bool murmur_oauth_normalise_handle(const char *typed, char *out, size_t out_size);

void murmur_oauth_match_code(const char *state, char out[MURMUR_OAUTH_MATCH_SIZE]);

/* Read `<code>.<check>` against the request's own state and issuer. Spaces are
 * ignored. False, with `code` empty, when the check does not agree. */
bool murmur_oauth_manual_code(const char *typed, const char *state,
                              const char *issuer, char *code, size_t code_size);

#ifdef __cplusplus
}
#endif
