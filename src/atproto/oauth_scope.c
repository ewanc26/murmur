#include "atproto/oauth_scope.h"

#include <stddef.h>
#include <string.h>

#define TOKEN_MAX 512
#define APPVIEW_AUD "did:web:api.colibri.social#colibri_appview"

static int
hex_value(char c)
{
   if (c >= '0' && c <= '9') return c - '0';
   if (c >= 'a' && c <= 'f') return c - 'a' + 10;
   if (c >= 'A' && c <= 'F') return c - 'A' + 10;
   return -1;
}

static void
percent_decode(char *s)
{
   char *out = s;
   for (; *s; s++, out++) {
      if (s[0] == '%' && s[1] && s[2] && hex_value(s[1]) >= 0 && hex_value(s[2]) >= 0) {
         *out = (char) (hex_value(s[1]) * 16 + hex_value(s[2]));
         s += 2;
      } else {
         *out = *s;
      }
   }
   *out = '\0';
}

/* One `resource[:positional][?key=value&...]`, split in place. */
typedef struct {
   const char *resource;
   const char *positional; /* NULL when absent */
   const char *keys[16];
   const char *values[16];
   int params;
} scope_token;

static bool
split(char *text, scope_token *t)
{
   memset(t, 0, sizeof(*t));
   char *query = strchr(text, '?');
   if (query) {
      *query++ = '\0';
   }
   char *colon = strchr(text, ':');
   if (colon) {
      *colon++ = '\0';
      percent_decode(colon);
      t->positional = colon;
   }
   t->resource = text;
   while (query && *query) {
      char *next = strchr(query, '&');
      if (next) {
         *next++ = '\0';
      }
      char *eq = strchr(query, '=');
      /* A parameter we cannot hold could be a narrowing one. Trust none of it. */
      if (!eq || t->params == 16) {
         return false;
      }
      *eq++ = '\0';
      percent_decode(eq);
      t->keys[t->params] = query;
      t->values[t->params] = eq;
      t->params++;
      query = next;
   }
   return true;
}

/* Whether `key` (or, for `positional_key`, the positional value) holds `want`
 * or a wildcard. `absent` is the answer when the key is not given at all. */
static bool
allows(const scope_token *t, const char *key, bool positional_key,
       const char *want, bool absent)
{
   bool seen = false;
   if (positional_key && t->positional) {
      seen = true;
      if (strcmp(t->positional, want) == 0 || strcmp(t->positional, "*") == 0) {
         return true;
      }
   }
   for (int i = 0; i < t->params; i++) {
      if (strcmp(t->keys[i], key) == 0) {
         seen = true;
         if (strcmp(t->values[i], want) == 0 || strcmp(t->values[i], "*") == 0) {
            return true;
         }
      }
   }
   return seen ? false : absent;
}

static bool
grants_rpc(const scope_token *t, const char *method)
{
   char lxm[128] = "social.colibri.beta.";
   strncat(lxm, method, sizeof(lxm) - strlen(lxm) - 1);
   return strcmp(t->resource, "rpc") == 0 &&
          allows(t, "lxm", true, lxm, false) &&
          allows(t, "aud", false, APPVIEW_AUD, false);
}

static bool
grants_message_create(const scope_token *t)
{
   return strcmp(t->resource, "space") == 0 &&
          allows(t, "spaceType", true, "social.colibri.beta.channel.text", false) &&
          /* Omitted authority means "self": not the communities Murmur posts in. */
          allows(t, "authority", false, "*", false) &&
          /* A single space key would cover one channel only. */
          allows(t, "skey", false, "*", true) &&
          allows(t, "collection", false, "social.colibri.beta.message", true) &&
          allows(t, "action", false, "create", true);
}

murmur_oauth_grant
murmur_oauth_check_scope(const char *granted)
{
   bool atproto = false, communities = false, channels = false, messages = false;
   bool status = false;
   murmur_oauth_grant g;
   memset(&g, 0, sizeof(g));

   const char *p = granted ? granted : "";
   while (*p) {
      p += strspn(p, " ");
      const size_t len = strcspn(p, " ");
      char text[TOKEN_MAX];
      if (len > 0 && len < sizeof(text)) {
         memcpy(text, p, len);
         text[len] = '\0';
         scope_token t;
         if (split(text, &t)) {
            atproto |= strcmp(t.resource, "atproto") == 0 && !t.positional;
            communities |= grants_rpc(&t, "actor.listCommunities");
            channels |= grants_rpc(&t, "community.listChannels");
            messages |= grants_rpc(&t, "channel.listMessages");
            g.categories |= grants_rpc(&t, "community.listCategories");
            g.unread |= grants_rpc(&t, "channel.listUnreadStatus");
            g.mark_read |= grants_rpc(&t, "channel.putReadCursors");
            status |= grants_rpc(&t, "polyfill.getStatus");
            g.send_appview |= grants_rpc(&t, "polyfill.applyWrites");
            g.send_pds |= grants_message_create(&t);
         }
      }
      p += len;
   }

   /* Without the status call Murmur writes to the PDS, so an AppView write
    * grant on its own is never used. */
   g.send_appview = g.send_appview && status;
   g.sign_in = atproto && communities && channels && messages;
   return g;
}
