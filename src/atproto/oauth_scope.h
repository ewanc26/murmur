#pragma once

/*
 * What Murmur asks an authorisation server for, and whether it got it. The
 * table in docs/oauth.md explains each scope; change the two together, and the
 * hosted client metadata with them.
 */

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MURMUR_OAUTH_CLIENT_ID    "https://croft.click/oauth/murmur/client-metadata.json"
#define MURMUR_OAUTH_REDIRECT_URI "https://croft.click/oauth/murmur/callback"

/* Colibri's AppView as an `aud` value: the `#` of the service is written %23. */
#define MURMUR_SCOPE_AUD "?aud=did:web:api.colibri.social%23colibri_appview"
#define MURMUR_SCOPE_RPC(method) " rpc:social.colibri.beta." method MURMUR_SCOPE_AUD

#define MURMUR_OAUTH_SCOPE                                                     \
   "atproto"                                                                   \
   MURMUR_SCOPE_RPC("actor.listCommunities")                                   \
   MURMUR_SCOPE_RPC("community.listChannels")                                  \
   MURMUR_SCOPE_RPC("community.listCategories")                                \
   MURMUR_SCOPE_RPC("channel.listMessages")                                    \
   MURMUR_SCOPE_RPC("channel.listUnreadStatus")                                \
   MURMUR_SCOPE_RPC("channel.putReadCursors")                                  \
   MURMUR_SCOPE_RPC("polyfill.getStatus")                                      \
   MURMUR_SCOPE_RPC("polyfill.applyWrites")                                    \
   " space:social.colibri.beta.channel.text?authority=*"                       \
   "&collection=social.colibri.beta.message&action=create"

typedef struct {
   bool sign_in;       /* atproto and the three reads Murmur cannot do without */
   bool categories;
   bool unread;
   bool mark_read;
   bool send_appview;  /* polyfill.applyWrites */
   bool send_pds;      /* space createRecord */
} murmur_oauth_grant;

/*
 * Read a token response's `scope` by meaning: positional and `lxm=` forms are
 * the same, parameter order does not matter and values are percent-decoded.
 */
murmur_oauth_grant murmur_oauth_check_scope(const char *granted);

#ifdef __cplusplus
}
#endif
