#include "atproto/colibri.h"

#include <wolfram/time.h>

#include <cJSON.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- helpers --- */

static const char *
str_field(const cJSON *obj, const char *name)
{
   const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, name);
   return cJSON_IsString(item) && item->valuestring ? item->valuestring : NULL;
}

/* Copy a string into a fixed buffer. A value that does not fit is cut on a
 * UTF-8 boundary rather than mid-sequence, so a long name never leaves a
 * broken codepoint for the font to draw as tofu. */
static void
copy_str(char *out, size_t cap, const char *in)
{
   if (!out || cap == 0) {
      return;
   }
   if (!in) {
      out[0] = '\0';
      return;
   }
   size_t n = strlen(in);
   if (n >= cap) {
      n = cap - 1;
      while (n > 0 && ((unsigned char) in[n] & 0xC0) == 0x80) {
         n--;
      }
   }
   memcpy(out, in, n);
   out[n] = '\0';
}

/* Identifiers are not cut: a truncated DID or space-ref names something else,
 * so an entry whose identity does not fit is skipped instead. */
static bool
fits(const char *s, size_t cap)
{
   return s && strlen(s) < cap;
}

static const cJSON *
array_field(const cJSON *root, const char *name)
{
   const cJSON *a = cJSON_GetObjectItemCaseSensitive(root, name);
   return cJSON_IsArray(a) ? a : NULL;
}

/* --- reset --- */

void
murmur_space_list_reset(murmur_space_list *list)
{
   if (list) {
      memset(list, 0, sizeof(*list));
   }
}

void
murmur_channel_list_reset(murmur_channel_list *list)
{
   if (list) {
      memset(list, 0, sizeof(*list));
   }
}

void
murmur_message_list_reset(murmur_message_list *list)
{
   if (list) {
      memset(list, 0, sizeof(*list));
   }
}

/* --- Spaces --- */

bool
murmur_colibri_parse_spaces(const char *json, size_t len, murmur_space_list *out)
{
   if (!json || !out) {
      return false;
   }
   cJSON *root = cJSON_ParseWithLength(json, len);
   if (!cJSON_IsObject(root)) {
      cJSON_Delete(root);
      return false;
   }
   const cJSON *communities = array_field(root, "communities");
   if (!communities) {
      cJSON_Delete(root);
      return false;
   }

   murmur_space_list_reset(out);
   const cJSON *item;
   cJSON_ArrayForEach(item, communities) {
      if (out->count >= MURMUR_SPACES_MAX) {
         break;
      }
      const char *did = str_field(item, "did");
      const char *name = str_field(item, "name");
      if (!fits(did, MURMUR_ACTOR_DID_MAX) || !name) {
         continue;
      }
      murmur_space *s = &out->items[out->count++];
      copy_str(s->did, sizeof(s->did), did);
      copy_str(s->name, sizeof(s->name), name);
      copy_str(s->handle, sizeof(s->handle), str_field(item, "handle"));
      copy_str(s->managing_app, sizeof(s->managing_app), str_field(item, "managingApp"));
   }

   /* Joined Spaces whose AppView did not answer carry only a DID. They stay
    * in the list, named by DID, so the person can see they exist. */
   const cJSON *unavailable = array_field(root, "unavailable");
   if (unavailable) {
      cJSON_ArrayForEach(item, unavailable) {
         if (out->count >= MURMUR_SPACES_MAX) {
            break;
         }
         const char *did = str_field(item, "did");
         if (!fits(did, MURMUR_ACTOR_DID_MAX)) {
            continue;
         }
         murmur_space *s = &out->items[out->count++];
         copy_str(s->did, sizeof(s->did), did);
         copy_str(s->name, sizeof(s->name), did);
         copy_str(s->managing_app, sizeof(s->managing_app), str_field(item, "managingApp"));
         s->unavailable = true;
      }
   }

   cJSON_Delete(root);
   return true;
}

/* --- Channels --- */

bool
murmur_colibri_parse_channels(const char *json, size_t len, const char *community,
                              murmur_channel_list *out)
{
   if (!json || !out) {
      return false;
   }
   cJSON *root = cJSON_ParseWithLength(json, len);
   const cJSON *channels = cJSON_IsObject(root) ? array_field(root, "channels") : NULL;
   if (!channels) {
      cJSON_Delete(root);
      return false;
   }

   murmur_channel_list_reset(out);
   copy_str(out->community, sizeof(out->community), community);
   const cJSON *item;
   cJSON_ArrayForEach(item, channels) {
      if (out->count >= MURMUR_CHANNELS_MAX) {
         break;
      }
      const char *space = str_field(item, "space");
      const char *name = str_field(item, "name");
      const char *type = str_field(item, "type");
      if (!fits(space, MURMUR_SPACE_REF_MAX) || !name) {
         continue;
      }
      murmur_channel *c = &out->items[out->count];
      if (!murmur_colibri_canonical_space(space, c->space, sizeof(c->space))) {
         continue;
      }
      out->count++;
      copy_str(c->name, sizeof(c->name), name);
      copy_str(c->topic, sizeof(c->topic), str_field(item, "description"));
      const char *category = str_field(item, "category");
      copy_str(c->category_rkey, sizeof(c->category_rkey),
               fits(category, MURMUR_RKEY_MAX) ? category : "");
      c->category[0] = '\0';
      c->text = type && strcmp(type, MURMUR_NSID_CHANNEL_TEXT) == 0;
   }

   cJSON_Delete(root);
   return true;
}

/* --- Categories --- */

/* Index of the channel whose identity is `space` (any accepted form), or -1. */
static int
find_channel(const murmur_channel_list *list, const char *space)
{
   char canon[MURMUR_SPACE_REF_MAX];
   if (!space || !murmur_colibri_canonical_space(space, canon, sizeof canon)) {
      return -1;
   }
   for (int i = 0; i < list->count; i++) {
      if (strcmp(list->items[i].space, canon) == 0) {
         return i;
      }
   }
   return -1;
}

bool
murmur_colibri_apply_categories(const char *json, size_t len, murmur_channel_list *list)
{
   if (!json || !list) {
      return false;
   }
   cJSON *root = cJSON_ParseWithLength(json, len);
   const cJSON *categories = cJSON_IsObject(root) ? array_field(root, "categories") : NULL;
   if (!categories) {
      cJSON_Delete(root);
      return false;
   }

   /* placed[i]: the category (by position in `categories`) channel i is
    * drawn under, or -1. First a category's own list, first claim wins... */
   int placed[MURMUR_CHANNELS_MAX];
   for (int i = 0; i < list->count; i++) {
      placed[i] = -1;
   }
   int k = 0;
   const cJSON *cat;
   cJSON_ArrayForEach(cat, categories) {
      const char *rkey = str_field(cat, "rkey");
      const cJSON *nested = array_field(cat, "channels");
      if (rkey && str_field(cat, "name") && nested) {
         const cJSON *entry;
         cJSON_ArrayForEach(entry, nested) {
            const int i = find_channel(list, str_field(entry, "space"));
            if (i >= 0 && placed[i] < 0) {
               placed[i] = k;
            }
         }
      }
      k++;
   }
   /* ...then the channel's own `category`, if a category has that key. */
   for (int i = 0; i < list->count; i++) {
      if (placed[i] >= 0 || !list->items[i].category_rkey[0]) {
         continue;
      }
      k = 0;
      cJSON_ArrayForEach(cat, categories) {
         const char *rkey = str_field(cat, "rkey");
         if (rkey && str_field(cat, "name") && array_field(cat, "channels") &&
             strcmp(rkey, list->items[i].category_rkey) == 0) {
            placed[i] = k;
            break;
         }
         k++;
      }
   }

   murmur_channel_list *out = malloc(sizeof(*out));
   if (!out) {
      cJSON_Delete(root);
      return false;
   }
   *out = *list;
   out->count = 0;
   bool taken[MURMUR_CHANNELS_MAX];
   memset(taken, 0, sizeof taken);

   /* No category first, in listChannels order. */
   for (int i = 0; i < list->count; i++) {
      if (placed[i] < 0) {
         out->items[out->count] = list->items[i];
         out->items[out->count].category[0] = '\0';
         out->count++;
         taken[i] = true;
      }
   }
   /* Then each category: the channels it lists, in its order, then any that
    * named it themselves, in listChannels order. */
   k = 0;
   cJSON_ArrayForEach(cat, categories) {
      const char *name = str_field(cat, "name");
      const cJSON *nested = array_field(cat, "channels");
      if (name && nested && str_field(cat, "rkey")) {
         const cJSON *entry;
         cJSON_ArrayForEach(entry, nested) {
            const int i = find_channel(list, str_field(entry, "space"));
            if (i >= 0 && !taken[i] && placed[i] == k) {
               out->items[out->count] = list->items[i];
               copy_str(out->items[out->count].category, MURMUR_NAME_MAX, name);
               out->count++;
               taken[i] = true;
            }
         }
         for (int i = 0; i < list->count; i++) {
            if (!taken[i] && placed[i] == k) {
               out->items[out->count] = list->items[i];
               copy_str(out->items[out->count].category, MURMUR_NAME_MAX, name);
               out->count++;
               taken[i] = true;
            }
         }
      }
      k++;
   }
   *list = *out;
   free(out);
   cJSON_Delete(root);
   return true;
}

/* --- Messages --- */

/* --- Media --- */

murmur_media_kind
murmur_colibri_media_kind(const char *mime)
{
   char t[MURMUR_MEDIA_MIME_MAX];
   size_t n = 0;
   for (; mime && mime[n] && n + 1 < sizeof t; n++) {
      char c = mime[n];
      t[n] = (c >= 'A' && c <= 'Z') ? (char) (c - 'A' + 'a') : c;
   }
   t[n] = '\0';
   if (strcmp(t, "image/gif") == 0) {
      return MURMUR_MEDIA_GIF;
   }
   if (strncmp(t, "image/", 6) == 0) {
      return MURMUR_MEDIA_IMAGE;
   }
   if (strncmp(t, "video/", 6) == 0) {
      return MURMUR_MEDIA_VIDEO;
   }
   if (strncmp(t, "audio/", 6) == 0) {
      return MURMUR_MEDIA_AUDIO;
   }
   return MURMUR_MEDIA_FILE;
}

/* The raw (still percent-encoded) value of query parameter `name`, as a
 * pointer into `url` and a length, or NULL. */
static const char *
query_param(const char *url, const char *name, size_t *len)
{
   const char *q = url ? strchr(url, '?') : NULL;
   size_t nlen = strlen(name);
   while (q) {
      q++;
      const char *end = q + strcspn(q, "&#");
      if ((size_t) (end - q) > nlen && strncmp(q, name, nlen) == 0 && q[nlen] == '=') {
         *len = (size_t) (end - q) - nlen - 1;
         return q + nlen + 1;
      }
      q = *end == '&' ? end : NULL;
   }
   return NULL;
}

bool
murmur_colibri_media_key(const char *url, char *out, size_t cap)
{
   size_t dl = 0, cl = 0;
   const char *did = query_param(url, "did", &dl);
   const char *cid = query_param(url, "cid", &cl);
   if (!out || cap == 0) {
      return false;
   }
   out[0] = '\0';
   if (!did || !cid || dl == 0 || cl == 0 || dl + cl + 2 > cap) {
      return false;
   }
   snprintf(out, cap, "%.*s %.*s", (int) dl, did, (int) cl, cid);
   return true;
}

bool
murmur_colibri_media_variant(const char *url, const char *variant, char *out, size_t cap)
{
   if (!url || !variant || !out || cap == 0 || !strchr(url, '?')) {
      return false;
   }
   size_t vl = 0;
   const char *v = query_param(url, "variant", &vl);
   int n;
   if (v) {
      n = snprintf(out, cap, "%.*s%s%s", (int) (v - url), url, variant, v + vl);
   } else {
      const char *hash = strchr(url, '#');
      size_t head = hash ? (size_t) (hash - url) : strlen(url);
      n = snprintf(out, cap, "%.*s&variant=%s%s", (int) head, url, variant, hash ? hash : "");
   }
   if (n < 0 || (size_t) n >= cap) {
      out[0] = '\0';
      return false;
   }
   return true;
}

int64_t
murmur_colibri_media_expiry(const char *url)
{
   size_t len = 0;
   const char *v = query_param(url, "exp", &len);
   int64_t exp = 0;
   for (size_t i = 0; v && i < len; i++) {
      if (v[i] < '0' || v[i] > '9' || exp > INT64_MAX / 10 - 10) {
         return 0;
      }
      exp = exp * 10 + (v[i] - '0');
   }
   return exp;
}

static int
int_field(const cJSON *obj, const char *name)
{
   const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, name);
   return cJSON_IsNumber(v) && v->valuedouble >= 1 && v->valuedouble <= 100000
             ? (int) v->valuedouble : 0;
}

/* Append a messageView's (or forwardView's) attachmentView array, as the
 * client's splitAttachments reads one: a url and a mimeType are required,
 * an entry without them is skipped. */
static void
add_attachments(murmur_message *m, const cJSON *list)
{
   const cJSON *a;
   cJSON_ArrayForEach(a, list) {
      const char *url = str_field(a, "url");
      const char *mime = str_field(a, "mimeType");
      if (!cJSON_IsObject(a) || !url || !url[0] || !mime || !mime[0]) {
         continue;
      }
      m->attachment_total++;
      if (m->attachment_count >= MURMUR_ATTACHMENTS_MAX || !fits(url, MURMUR_MEDIA_URL_MAX)) {
         continue;
      }
      murmur_attachment *at = &m->attachments[m->attachment_count++];
      at->kind = murmur_colibri_media_kind(mime);
      copy_str(at->url, sizeof(at->url), url);
      const char *preview = str_field(a, "previewUrl");
      if (fits(preview, MURMUR_MEDIA_URL_MAX)) {
         copy_str(at->preview, sizeof(at->preview), preview);
      }
      murmur_colibri_media_key(url, at->key, sizeof(at->key));
      copy_str(at->name, sizeof(at->name), str_field(a, "name"));
      copy_str(at->mime, sizeof(at->mime), mime);
      const cJSON *size = cJSON_GetObjectItemCaseSensitive(a, "size");
      at->size = cJSON_IsNumber(size) && size->valuedouble > 0 ? (int64_t) size->valuedouble : 0;
      at->width = int_field(a, "width");
      at->height = int_field(a, "height");
      if (!at->width || !at->height) {
         at->width = at->height = 0;
      }
      at->spoiler = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(a, "spoiler"));
      copy_str(at->alt, sizeof(at->alt), str_field(a, "alt"));
   }
}

static bool
string_in(const cJSON *list, const char *s)
{
   const cJSON *v;
   cJSON_ArrayForEach(v, list) {
      if (cJSON_IsString(v) && v->valuestring && strcmp(v->valuestring, s) == 0) {
         return true;
      }
   }
   return false;
}

/* Whether a preview of `uri` is withheld, as the client's embedSuppression
 * and isEmbedSuppressed decide: the author's suppressedEmbeds, or an
 * "embeds-suppressed" label, for every link when it has no scope. */
static bool
embed_suppressed(const cJSON *message, const char *uri)
{
   if (string_in(array_field(message, "suppressedEmbeds"), uri)) {
      return true;
   }
   const cJSON *label;
   cJSON_ArrayForEach(label, array_field(message, "labels")) {
      const char *val = str_field(label, "val");
      if (!val || strcmp(val, "embeds-suppressed") != 0) {
         continue;
      }
      const cJSON *scope = array_field(label, "scope");
      if (!scope || cJSON_GetArraySize(scope) == 0 || string_in(scope, uri)) {
         return true;
      }
   }
   return false;
}

static const char *
host_of(const char *uri, char *out, size_t cap)
{
   const char *p = uri ? strstr(uri, "://") : NULL;
   p = p ? p + 3 : uri;
   size_t n = p ? strcspn(p, "/?#") : 0;
   if (!p || n == 0 || n >= cap) {
      return NULL;
   }
   memcpy(out, p, n);
   out[n] = '\0';
   return out;
}

/* The first linkEmbed left showing, from the message, else from its forward. */
static void
take_embed(murmur_message *m, const cJSON *item, const cJSON *forward)
{
   const cJSON *sources[2] = {item, forward};
   for (int s = 0; s < 2 && !m->has_embed; s++) {
      const cJSON *e;
      cJSON_ArrayForEach(e, array_field(sources[s], "embeds")) {
         const char *uri = str_field(e, "uri");
         if (!cJSON_IsObject(e) || !fits(uri, MURMUR_URI_MAX) || embed_suppressed(item, uri)) {
            continue;
         }
         murmur_link_embed *out = &m->embed;
         copy_str(out->uri, sizeof(out->uri), uri);
         copy_str(out->title, sizeof(out->title), str_field(e, "title"));
         copy_str(out->description, sizeof(out->description), str_field(e, "description"));
         const char *site = str_field(e, "siteName");
         char host[MURMUR_NAME_MAX];
         copy_str(out->site, sizeof(out->site),
                  (site && site[0]) ? site : host_of(uri, host, sizeof host));
         const cJSON *image = cJSON_GetObjectItemCaseSensitive(e, "image");
         const char *src = cJSON_IsObject(image) ? str_field(image, "url") : NULL;
         if (fits(src, MURMUR_MEDIA_URL_MAX)) {
            copy_str(out->image, sizeof(out->image), src);
            out->image_width = int_field(image, "width");
            out->image_height = int_field(image, "height");
         }
         m->has_embed = true;
         break;
      }
   }
}

static bool
flatten_message(const cJSON *item, int64_t now, murmur_message *m)
{
   const char *uri = str_field(item, "uri");
   const char *created = str_field(item, "createdAt");
   const cJSON *author = cJSON_GetObjectItemCaseSensitive(item, "author");
   const char *did = cJSON_IsObject(author) ? str_field(author, "did") : NULL;
   if (!fits(uri, MURMUR_URI_MAX) || !created || !fits(did, MURMUR_ACTOR_DID_MAX)) {
      return false;
   }

   memset(m, 0, sizeof(*m));
   copy_str(m->uri, sizeof(m->uri), uri);
   copy_str(m->rkey, sizeof(m->rkey), str_field(item, "rkey"));
   copy_str(m->author_did, sizeof(m->author_did), did);
   copy_str(m->author_handle, sizeof(m->author_handle), str_field(author, "handle"));
   const char *display = str_field(author, "displayName");
   copy_str(m->author_name, sizeof(m->author_name),
            (display && display[0]) ? display : m->author_handle);
   copy_str(m->text, sizeof(m->text), str_field(item, "text"));
   copy_str(m->created_at, sizeof(m->created_at), created);

   /* An unparseable stamp shows no age rather than a wrong one, as Cobalt's
    * feed does. */
   int64_t epoch = 0;
   if (wf_time_parse_rfc3339(created, &epoch) == WF_OK) {
      m->created = epoch;
      wf_time_relative(epoch, now, m->age, sizeof(m->age));
   }

   m->edited = str_field(item, "updatedAt") != NULL;

   add_attachments(m, array_field(item, "attachments"));
   const cJSON *forward = cJSON_GetObjectItemCaseSensitive(item, "forward");
   if (cJSON_IsObject(forward)) {
      m->forwarded = true;
      copy_str(m->forward_source, sizeof(m->forward_source), str_field(forward, "sourceName"));
      copy_str(m->forward_text, sizeof(m->forward_text), str_field(forward, "text"));
      add_attachments(m, array_field(forward, "attachments"));
   }
   take_embed(m, item, cJSON_IsObject(forward) ? forward : NULL);
   m->has_extra = m->attachment_total > 0 || m->has_embed || m->forwarded;
   return true;
}

bool
murmur_colibri_parse_messages(const char *json, size_t len, const char *channel, int64_t now,
                              murmur_message_list *out)
{
   if (!json || !out) {
      return false;
   }
   cJSON *root = cJSON_ParseWithLength(json, len);
   const cJSON *messages = cJSON_IsObject(root) ? array_field(root, "messages") : NULL;
   if (!messages) {
      cJSON_Delete(root);
      return false;
   }

   murmur_message_list_reset(out);
   if (!murmur_colibri_canonical_space(channel, out->channel, sizeof(out->channel))) {
      cJSON_Delete(root);
      return false;
   }

   /* Served newest first. Keep the newest MESSAGES_MAX, then reverse, so the
    * newest ends up at the bottom of the screen. */
   const cJSON *item;
   cJSON_ArrayForEach(item, messages) {
      if (out->count >= MURMUR_MESSAGES_MAX) {
         break;
      }
      if (flatten_message(item, now, &out->items[out->count])) {
         out->count++;
      }
   }
   /* Swapped a slice at a time: a message is about 20 KB, too much for a
    * temporary on the worker's stack. */
   for (int i = 0, j = out->count - 1; i < j; i++, j--) {
      unsigned char *a = (unsigned char *) &out->items[i];
      unsigned char *b = (unsigned char *) &out->items[j];
      unsigned char tmp[256];
      for (size_t off = 0; off < sizeof(murmur_message); off += sizeof tmp) {
         size_t n = sizeof(murmur_message) - off < sizeof tmp ? sizeof(murmur_message) - off : sizeof tmp;
         memcpy(tmp, a + off, n);
         memcpy(a + off, b + off, n);
         memcpy(b + off, tmp, n);
      }
   }

   cJSON_Delete(root);
   return true;
}

bool
murmur_message_list_same_channel(const murmur_message_list *a, const char *channel)
{
   char canon[MURMUR_SPACE_REF_MAX];
   return a && channel && murmur_colibri_canonical_space(channel, canon, sizeof(canon)) &&
          strcmp(a->channel, canon) == 0;
}

/* --- sending --- */

murmur_host_mode
murmur_colibri_parse_host_mode(const char *json, size_t len)
{
   if (!json) {
      return MURMUR_HOST_UNKNOWN;
   }
   cJSON *root = cJSON_ParseWithLength(json, len);
   const char *mode = cJSON_IsObject(root) ? str_field(root, "mode") : NULL;
   murmur_host_mode out = MURMUR_HOST_UNKNOWN;
   if (mode) {
      if (strcmp(mode, "native") == 0) {
         out = MURMUR_HOST_NATIVE;
      } else if (strcmp(mode, "polyfill") == 0) {
         out = MURMUR_HOST_POLYFILL;
      } else if (strcmp(mode, "migrating") == 0) {
         out = MURMUR_HOST_MIGRATING;
      }
   }
   cJSON_Delete(root);
   return out;
}

bool
murmur_colibri_send_via_pds(murmur_host_mode mode)
{
   return mode != MURMUR_HOST_POLYFILL && mode != MURMUR_HOST_MIGRATING;
}

bool
murmur_colibri_host_mismatch(const char *error, long http_status)
{
   if (http_status == 501) {
      return true;
   }
   return error && (strcmp(error, "RepoNotHosted") == 0 ||
                    strcmp(error, "MethodNotImplemented") == 0 ||
                    strcmp(error, "SpacesUnsupported") == 0);
}

#define SPACE_PREFIX "at:space/"
#define LEGACY_PREFIX "at://"

bool
murmur_colibri_canonical_space(const char *in, char *out, size_t cap)
{
   if (!out || cap == 0) {
      return false;
   }
   out[0] = '\0';
   if (!in) {
      return true;
   }

   /* at://<authority>/space/<rest>, with <rest> of 2 or 5 non-empty segments,
    * becomes at:space/<authority>/<rest>. Anything else is left alone. */
   const size_t lp = strlen(LEGACY_PREFIX);
   if (strncmp(in, LEGACY_PREFIX, lp) == 0) {
      const char *authority = in + lp;
      const char *slash = strchr(authority, '/');
      if (slash && slash > authority && strncmp(slash, "/space/", 7) == 0) {
         const char *rest = slash + 7;
         int segments = 1;
         bool empty = rest[0] == '\0' || rest[0] == '/';
         for (const char *p = rest; *p; p++) {
            if (*p == '/') {
               segments++;
               if (p[1] == '\0' || p[1] == '/') {
                  empty = true;
               }
            }
         }
         if (!empty && (segments == 2 || segments == 5)) {
            const int n = snprintf(out, cap, "%s%.*s/%s", SPACE_PREFIX,
                                   (int) (slash - authority), authority, rest);
            return n >= 0 && (size_t) n < cap;
         }
      }
   }

   const size_t n = strlen(in);
   if (n >= cap) {
      return false;
   }
   memcpy(out, in, n + 1);
   return true;
}

bool
murmur_colibri_text_valid(const char *text)
{
   if (!text) {
      return false;
   }
   const size_t n = strlen(text);
   if (n == 0 || n > MURMUR_MESSAGE_TEXT_MAX - 1) {
      return false;
   }
   for (size_t i = 0; i < n; i++) {
      if (text[i] != ' ' && text[i] != '\t' && text[i] != '\n' && text[i] != '\r') {
         return true;
      }
   }
   return false;
}

char *
murmur_colibri_send_body(bool via_pds, const char *channel, const char *repo, const char *rkey,
                         const char *text, const char *created_at)
{
   if (!channel || !channel[0] || !rkey || !rkey[0] || !murmur_colibri_text_valid(text) ||
       !created_at || (via_pds && (!repo || !repo[0]))) {
      return NULL;
   }

   cJSON *root = cJSON_CreateObject();
   cJSON *record = cJSON_CreateObject();
   if (!root || !record) {
      cJSON_Delete(root);
      cJSON_Delete(record);
      return NULL;
   }
   cJSON_AddStringToObject(record, "$type", MURMUR_NSID_MESSAGE);
   cJSON_AddStringToObject(record, "text", text);
   cJSON_AddStringToObject(record, "createdAt", created_at);
   cJSON_AddStringToObject(root, "space", channel);

   if (via_pds) {
      cJSON_AddStringToObject(root, "repo", repo);
      cJSON_AddStringToObject(root, "collection", MURMUR_NSID_MESSAGE);
      cJSON_AddStringToObject(root, "rkey", rkey);
      cJSON_AddItemToObject(root, "record", record);
   } else {
      cJSON *writes = cJSON_AddArrayToObject(root, "writes");
      cJSON *create = cJSON_CreateObject();
      if (!writes || !create) {
         cJSON_Delete(create);
         cJSON_Delete(record);
         cJSON_Delete(root);
         return NULL;
      }
      cJSON_AddStringToObject(create, "$type", MURMUR_NSID_POLYFILL_WRITES "#create");
      cJSON_AddStringToObject(create, "collection", MURMUR_NSID_MESSAGE);
      cJSON_AddStringToObject(create, "rkey", rkey);
      cJSON_AddItemToObject(create, "value", record);
      cJSON_AddItemToArray(writes, create);
   }

   char *body = cJSON_PrintUnformatted(root);
   cJSON_Delete(root);
   return body;
}

/* --- grouping --- */

/* Days since the epoch, rounding down for times before it. */
static int64_t
day_of(int64_t t)
{
   return t >= 0 ? t / 86400 : -((-t + 86399) / 86400);
}

bool
murmur_colibri_message_joins(const murmur_message *prev, const murmur_message *cur)
{
   if (!prev || !cur || prev->created == 0 || cur->created == 0) {
      return false;
   }
   if (strcmp(prev->author_did, cur->author_did) != 0) {
      return false;
   }
   if (day_of(prev->created) != day_of(cur->created)) {
      return false;
   }
   const int64_t gap = cur->created - prev->created;
   return (gap < 0 ? -gap : gap) < MURMUR_MESSAGE_GROUP_SECONDS;
}

bool
murmur_colibri_new_day(const murmur_message *prev, const murmur_message *cur)
{
   if (!prev || !cur || prev->created == 0 || cur->created == 0) {
      return false;
   }
   return day_of(prev->created) != day_of(cur->created);
}

void
murmur_colibri_day_label(int64_t when, int64_t now, char *out, size_t cap)
{
   if (!out || cap == 0) {
      return;
   }
   out[0] = '\0';
   if (when == 0) {
      return;
   }
   const int64_t day = day_of(when);
   if (now != 0 && day == day_of(now)) {
      snprintf(out, cap, "Today");
      return;
   }
   if (now != 0 && day == day_of(now) - 1) {
      snprintf(out, cap, "Yesterday");
      return;
   }
   /* Civil date from a day count (Howard Hinnant's days_from_civil, inverted). */
   int64_t z = day + 719468;
   const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
   const int64_t doe = z - era * 146097;
   const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
   const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
   const int64_t mp = (5 * doy + 2) / 153;
   const int d = (int) (doy - (153 * mp + 2) / 5 + 1);
   const int m = (int) (mp < 10 ? mp + 3 : mp - 9);
   const long long y = (long long) (yoe + era * 400 + (m <= 2 ? 1 : 0));
   static const char *const MONTHS[12] = {
      "January", "February", "March", "April", "May", "June",
      "July", "August", "September", "October", "November", "December",
   };
   snprintf(out, cap, "%d %s %lld", d, MONTHS[m - 1], y);
}
