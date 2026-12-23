#pragma once

/*
 * The seam between Murmur and Wolfram's OAuth client (docs/oauth.md).
 *
 * Discovery, PKCE, PAR, DPoP, the token exchange, refresh and revocation are
 * Wolfram's. Murmur does none of them. Wolfram v0.60.0 does not build its OAuth
 * client for the console, so no backend is installed yet and Murmur offers no
 * OAuth sign-in: murmur_oauth_port_get() returns NULL. The host tests install a
 * fake one.
 *
 * No function here may put a code, a token, a key or an authorisation URL in a
 * message or a log.
 */

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MURMUR_OAUTH_AUTH_URL_MAX  512
#define MURMUR_OAUTH_STATE_MAX     129
#define MURMUR_OAUTH_ISSUER_MAX    256 /* with the NUL */
#define MURMUR_OAUTH_PENDING_MAX  4096
#define MURMUR_OAUTH_SCOPE_MAX    2048
#define MURMUR_OAUTH_BLOB_MAX     8192
#define MURMUR_OAUTH_DID_MAX       128
#define MURMUR_OAUTH_HANDLE_MAX    128

typedef enum {
   MURMUR_OAUTH_OK = 0,
   MURMUR_OAUTH_REJECTED,    /* the server refused (invalid_grant and the like) */
   MURMUR_OAUTH_UNREACHABLE, /* network or server trouble; nothing was decided */
   MURMUR_OAUTH_FAILED,      /* anything else */
} murmur_oauth_status;

/* A sign-in waiting for approval. */
typedef struct {
   char url[MURMUR_OAUTH_AUTH_URL_MAX]; /* to show as a QR code */
   char state[MURMUR_OAUTH_STATE_MAX];  /* at least 128 random bits */
   char issuer[MURMUR_OAUTH_ISSUER_MAX];
   /* PKCE verifier, DPoP key and whatever else complete() needs. Opaque,
    * secret, held in memory only. */
   char pending[MURMUR_OAUTH_PENDING_MAX];
   unsigned expires_in; /* seconds; 0 when the server did not say */
} murmur_oauth_request;

/* A signed-in account, as kept on the card. */
typedef struct {
   char did[MURMUR_OAUTH_DID_MAX];
   char handle[MURMUR_OAUTH_HANDLE_MAX];
   char issuer[MURMUR_OAUTH_ISSUER_MAX];
   char scope[MURMUR_OAUTH_SCOPE_MAX]; /* as granted */
   /* Tokens and DPoP private key, serialised by the backend. */
   char session[MURMUR_OAUTH_BLOB_MAX];
} murmur_oauth_record;

/*
 * Called by the backend whenever the tokens rotate. It must return true before
 * the backend uses the new ones: refresh tokens work once.
 */
typedef bool (*murmur_oauth_persist_fn)(const murmur_oauth_record *record,
                                        void *userdata);

struct wf_agent;

/* mbedTLS's RNG callback shape, which is Wolfram's wf_tls_rng_fn. */
typedef int (*murmur_oauth_rng_fn)(void *userdata, unsigned char *output, size_t len);

typedef struct {
   /*
    * Called once, before any other function here. Every connection the backend
    * makes must verify against `ca_path` and draw handshake randomness from
    * `rng`: the console's own sources are not usable (util/rng.h).
    */
   murmur_oauth_status (*configure)(const char *ca_path, murmur_oauth_rng_fn rng,
                                    void *rng_userdata);
   /* Resolve `handle`, push the authorisation request and describe it. */
   murmur_oauth_status (*begin)(const char *handle, const char *client_id,
                                const char *redirect_uri, const char *scope,
                                murmur_oauth_request *out, char *message,
                                size_t message_size);
   /* Exchange the code. Verifies `state`, `iss` and that `sub` is the account
    * begin() resolved. */
   murmur_oauth_status (*complete)(const murmur_oauth_request *request,
                                   const char *code, const char *iss,
                                   murmur_oauth_record *out, char *message,
                                   size_t message_size);
   /* Revoke at the authorisation server. */
   murmur_oauth_status (*revoke)(const murmur_oauth_record *record);
   /* An agent making DPoP-proofed requests as `record`, refreshing as needed. */
   murmur_oauth_status (*open_agent)(const murmur_oauth_record *record,
                                     murmur_oauth_persist_fn persist,
                                     void *userdata, struct wf_agent **out);
} murmur_oauth_port;

/* The installed backend, or NULL when this build cannot do OAuth. */
const murmur_oauth_port *murmur_oauth_port_get(void);
/* Set before the session starts; NULL removes it. */
void murmur_oauth_port_set(const murmur_oauth_port *port);

#ifdef __cplusplus
}
#endif
