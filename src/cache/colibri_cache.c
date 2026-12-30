#include "cache/colibri_cache.h"

#include "util/log.h"
#include "util/paths.h"

#include <wolfram/time.h>

#include <cJSON.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define FILE_PREFIX "colibri-"
/* A cache file is a few dozen KB at most (60 messages of up to 2 KB). Anything
 * much larger was not written by this module. */
#define FILE_MAX (512 * 1024)

uint32_t
murmur_colibri_cache_hash(const char *key)
{
   uint32_t h = 2166136261u;
   for (const unsigned char *p = (const unsigned char *) (key ? key : ""); *p; p++) {
      h ^= *p;
      h *= 16777619u;
   }
   return h;
}

static bool
file_for(char *out, size_t cap, const char *kind, const char *key)
{
   char rel[64];
   if (key) {
      snprintf(rel, sizeof rel, FILE_PREFIX "%s-%08x.json", kind,
               (unsigned) murmur_colibri_cache_hash(key));
   } else {
      snprintf(rel, sizeof rel, FILE_PREFIX "%s.json", kind);
   }
   return murmur_data_path(out, cap, rel);
}

static void
copy_str(char *out, size_t cap, const char *in)
{
   snprintf(out, cap, "%s", in ? in : "");
}

static const char *
str_of(const cJSON *obj, const char *name)
{
   const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, name);
   return cJSON_IsString(item) && item->valuestring ? item->valuestring : "";
}

/* Write via a temporary file and rename, so a power cut mid-write leaves the
 * previous copy rather than half a file. */
static bool
write_root(const char *path, cJSON *root)
{
   char *text = cJSON_PrintUnformatted(root);
   cJSON_Delete(root);
   if (!text) {
      return false;
   }
   /* A file over the read limit would be ignored on load, so writing one
    * only spends the budget on a permanent miss. Keep the previous copy. */
   if (strlen(text) > FILE_MAX) {
      free(text);
      MURMUR_LOGW("cache: not writing %s, over the %d KiB file limit", path,
                  FILE_MAX / 1024);
      return false;
   }

   char tmp[MURMUR_PATH_MAX + 8];
   snprintf(tmp, sizeof tmp, "%s.tmp", path);
   FILE *f = fopen(tmp, "wb");
   bool ok = false;
   if (f) {
      const size_t n = strlen(text);
      ok = fwrite(text, 1, n, f) == n;
      ok = (fclose(f) == 0) && ok;
   }
   free(text);
   if (!ok) {
      remove(tmp);
      MURMUR_LOGW("cache: could not write %s", path);
      return false;
   }
   /* FAT will not rename over an existing file. */
   remove(path);
   if (rename(tmp, path) != 0) {
      remove(tmp);
      MURMUR_LOGW("cache: could not replace %s", path);
      return false;
   }
   return true;
}

/* The parsed file, if it is this module's, this version's, this account's
 * and this key's. NULL otherwise. */
static cJSON *
read_root(const char *path, const char *account, const char *key)
{
   FILE *f = fopen(path, "rb");
   if (!f) {
      return NULL;
   }
   char *buf = malloc(FILE_MAX + 1);
   if (!buf) {
      fclose(f);
      return NULL;
   }
   const size_t n = fread(buf, 1, FILE_MAX + 1, f);
   fclose(f);
   if (n == 0 || n > FILE_MAX) {
      free(buf);
      return NULL;
   }
   cJSON *root = cJSON_ParseWithLength(buf, n);
   free(buf);

   const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "v");
   if (!cJSON_IsObject(root) || !cJSON_IsNumber(version) ||
       version->valueint != MURMUR_COLIBRI_CACHE_VERSION ||
       strcmp(str_of(root, "account"), account ? account : "") != 0 ||
       (key && strcmp(str_of(root, "key"), key) != 0)) {
      cJSON_Delete(root);
      return NULL;
   }
   return root;
}

static cJSON *
new_root(const char *account, const char *key, const char *array_name, cJSON **array)
{
   cJSON *root = cJSON_CreateObject();
   if (!root) {
      return NULL;
   }
   cJSON_AddNumberToObject(root, "v", MURMUR_COLIBRI_CACHE_VERSION);
   cJSON_AddStringToObject(root, "account", account);
   if (key) {
      cJSON_AddStringToObject(root, "key", key);
   }
   *array = cJSON_AddArrayToObject(root, array_name);
   if (!*array) {
      cJSON_Delete(root);
      return NULL;
   }
   return root;
}

/* --- Budget and eviction --- */

/*
 * Only this module's exact file names are cache files:
 *
 *   colibri-spaces.json[.tmp]
 *   colibri-ch-<8 hex>.json[.tmp]
 *   colibri-msg-<8 hex>.json[.tmp]
 *
 * The .tmp forms are a save interrupted by a power cut. Everything else in
 * the data root is not ours to delete: the sign-in files (session.dat,
 * device.key, oauth.dat, oauth.tmp, oauth.key), the users/ folders holding
 * each Wii U user's sign-in, and the entropy seed (entropy.bin) are named
 * here as well as failing the pattern, so loosening the pattern one day
 * cannot quietly start evicting them.
 */
static bool
is_cache_name(const char *name)
{
   static const char *const protected_names[] = {
      "session.dat", "device.key", "entropy.bin",
      "oauth.dat",   "oauth.tmp",  "oauth.key",
      "users",
   };
   for (size_t i = 0; i < sizeof protected_names / sizeof protected_names[0]; i++) {
      if (strcmp(name, protected_names[i]) == 0) {
         return false;
      }
   }

   const char *rest = NULL;
   if (strcmp(name, FILE_PREFIX "spaces.json") == 0 ||
       strcmp(name, FILE_PREFIX "spaces.json.tmp") == 0) {
      return true;
   }
   if (strncmp(name, FILE_PREFIX "ch-", strlen(FILE_PREFIX "ch-")) == 0) {
      rest = name + strlen(FILE_PREFIX "ch-");
   } else if (strncmp(name, FILE_PREFIX "msg-", strlen(FILE_PREFIX "msg-")) == 0) {
      rest = name + strlen(FILE_PREFIX "msg-");
   } else {
      return false;
   }
   for (int i = 0; i < 8; i++) {
      const char c = rest[i];
      const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                       (c >= 'A' && c <= 'F');
      if (!hex) {
         return false;
      }
   }
   return strcmp(rest + 8, ".json") == 0 || strcmp(rest + 8, ".json.tmp") == 0;
}

struct cache_entry {
   char name[32]; /* the longest cache name is 29 characters */
   uint64_t size;
   int64_t written; /* st_mtime, seconds */
};

/* Least recently written first. FAT stamps writes two seconds apart at
 * finest, so files from one burst tie; the name breaks the tie so the
 * order is at least the same on every run. */
static int
entry_order(const void *a, const void *b)
{
   const struct cache_entry *ea = a;
   const struct cache_entry *eb = b;
   if (ea->written != eb->written) {
      return ea->written < eb->written ? -1 : 1;
   }
   return strcmp(ea->name, eb->name);
}

/*
 * Evict until the cache fits `budget_bytes`. `keep` names the file a save
 * has just written: it is the most recently written by definition, but its
 * stamp can tie with older files, so it is exempt rather than left to the
 * tie-break. NULL keeps nothing.
 */
static int
enforce_budget(uint64_t budget_bytes, const char *keep)
{
   const char *root = murmur_data_root();
   if (!root) {
      return 0;
   }
   DIR *dir = opendir(root);
   if (!dir) {
      return 0;
   }

   struct cache_entry *entries = NULL;
   size_t count = 0;
   size_t capacity = 0;
   uint64_t total = 0;
   bool failed = false;
   struct dirent *ent;
   while (!failed && (ent = readdir(dir)) != NULL) {
      if (!is_cache_name(ent->d_name)) {
         continue;
      }
      char path[MURMUR_PATH_MAX];
      struct stat st;
      if (!murmur_data_path(path, sizeof path, ent->d_name) || stat(path, &st) != 0 ||
          !S_ISREG(st.st_mode) || st.st_size < 0) {
         /* A directory wearing a cache name, or a file that went away
          * mid-scan: not counted, never removed. */
         continue;
      }
      if (count == capacity) {
         const size_t grown = capacity ? capacity * 2 : 64;
         struct cache_entry *next = realloc(entries, grown * sizeof *next);
         if (!next) {
            failed = true;
            break;
         }
         entries = next;
         capacity = grown;
      }
      struct cache_entry *e = &entries[count++];
      /* is_cache_name has already bounded this to 29 characters. */
      snprintf(e->name, sizeof e->name, "%.29s", ent->d_name);
      e->size = (uint64_t) st.st_size;
      e->written = (int64_t) st.st_mtime;
      total += e->size;
   }
   closedir(dir);
   if (failed || total <= budget_bytes) {
      free(entries);
      return 0;
   }

   qsort(entries, count, sizeof *entries, entry_order);
   int evicted = 0;
   uint64_t freed = 0;
   for (size_t i = 0; i < count && total > budget_bytes; i++) {
      if (keep && strcmp(entries[i].name, keep) == 0) {
         continue;
      }
      char path[MURMUR_PATH_MAX];
      if (murmur_data_path(path, sizeof path, entries[i].name) && remove(path) == 0) {
         total -= entries[i].size;
         freed += entries[i].size;
         evicted++;
      } else {
         MURMUR_LOGW("cache: could not evict %s", entries[i].name);
      }
   }
   free(entries);
   if (evicted > 0) {
      MURMUR_LOGI("cache: evicted %d file(s), %llu KiB, to fit the %llu KiB budget",
                  evicted, (unsigned long long) (freed / 1024),
                  (unsigned long long) (budget_bytes / 1024));
   }
   return evicted;
}

int
murmur_colibri_cache_enforce_budget(uint64_t budget_bytes)
{
   return enforce_budget(budget_bytes, NULL);
}

/* After a save: trim to the budget, keeping the file just written. */
static bool
saved(const char *path, bool ok)
{
   if (ok) {
      const char *name = strrchr(path, '/');
      enforce_budget(MURMUR_COLIBRI_CACHE_BUDGET_BYTES, name ? name + 1 : path);
   }
   return ok;
}

/* --- Spaces --- */

bool
murmur_colibri_cache_save_spaces(const char *account, const murmur_space_list *list)
{
   char path[MURMUR_PATH_MAX];
   cJSON *items = NULL;
   if (!account || !account[0] || !list || !file_for(path, sizeof path, "spaces", NULL)) {
      return false;
   }
   cJSON *root = new_root(account, NULL, "spaces", &items);
   if (!root) {
      return false;
   }
   for (int i = 0; i < list->count; i++) {
      const murmur_space *s = &list->items[i];
      cJSON *o = cJSON_CreateObject();
      if (!o) {
         cJSON_Delete(root);
         return false;
      }
      cJSON_AddStringToObject(o, "did", s->did);
      cJSON_AddStringToObject(o, "handle", s->handle);
      cJSON_AddStringToObject(o, "name", s->name);
      cJSON_AddStringToObject(o, "managingApp", s->managing_app);
      cJSON_AddBoolToObject(o, "unavailable", s->unavailable);
      cJSON_AddItemToArray(items, o);
   }
   return saved(path, write_root(path, root));
}

bool
murmur_colibri_cache_load_spaces(const char *account, murmur_space_list *out)
{
   char path[MURMUR_PATH_MAX];
   if (!out || !file_for(path, sizeof path, "spaces", NULL)) {
      return false;
   }
   cJSON *root = read_root(path, account, NULL);
   const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "spaces");
   if (!cJSON_IsArray(items)) {
      cJSON_Delete(root);
      return false;
   }
   murmur_space_list_reset(out);
   const cJSON *o;
   cJSON_ArrayForEach(o, items) {
      if (out->count >= MURMUR_SPACES_MAX) {
         break;
      }
      if (!str_of(o, "did")[0]) {
         continue;
      }
      murmur_space *s = &out->items[out->count++];
      copy_str(s->did, sizeof s->did, str_of(o, "did"));
      copy_str(s->handle, sizeof s->handle, str_of(o, "handle"));
      copy_str(s->name, sizeof s->name, str_of(o, "name"));
      copy_str(s->managing_app, sizeof s->managing_app, str_of(o, "managingApp"));
      s->unavailable = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "unavailable"));
   }
   cJSON_Delete(root);
   return true;
}

/* --- Channels --- */

bool
murmur_colibri_cache_save_channels(const char *account, const murmur_channel_list *list)
{
   char path[MURMUR_PATH_MAX];
   cJSON *items = NULL;
   if (!account || !account[0] || !list || !list->community[0] ||
       !file_for(path, sizeof path, "ch", list->community)) {
      return false;
   }
   cJSON *root = new_root(account, list->community, "channels", &items);
   if (!root) {
      return false;
   }
   for (int i = 0; i < list->count; i++) {
      const murmur_channel *c = &list->items[i];
      cJSON *o = cJSON_CreateObject();
      if (!o) {
         cJSON_Delete(root);
         return false;
      }
      cJSON_AddStringToObject(o, "space", c->space);
      cJSON_AddStringToObject(o, "name", c->name);
      cJSON_AddStringToObject(o, "topic", c->topic);
      /* The list is saved already in category order, so the names are all a
       * reload needs; the key is kept so a refresh can place it again. */
      cJSON_AddStringToObject(o, "category", c->category);
      cJSON_AddStringToObject(o, "categoryKey", c->category_rkey);
      cJSON_AddBoolToObject(o, "text", c->text);
      /* Last-known unread state; a file from before it has none, so no marker. */
      cJSON_AddBoolToObject(o, "unread", c->unread);
      cJSON_AddNumberToObject(o, "mentions", c->mentions);
      cJSON_AddItemToArray(items, o);
   }
   return saved(path, write_root(path, root));
}

bool
murmur_colibri_cache_load_channels(const char *account, const char *community,
                                   murmur_channel_list *out)
{
   char path[MURMUR_PATH_MAX];
   if (!out || !community || !file_for(path, sizeof path, "ch", community)) {
      return false;
   }
   cJSON *root = read_root(path, account, community);
   const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "channels");
   if (!cJSON_IsArray(items)) {
      cJSON_Delete(root);
      return false;
   }
   murmur_channel_list_reset(out);
   copy_str(out->community, sizeof out->community, community);
   const cJSON *o;
   cJSON_ArrayForEach(o, items) {
      if (out->count >= MURMUR_CHANNELS_MAX) {
         break;
      }
      if (!str_of(o, "space")[0]) {
         continue;
      }
      murmur_channel *c = &out->items[out->count++];
      copy_str(c->space, sizeof c->space, str_of(o, "space"));
      copy_str(c->name, sizeof c->name, str_of(o, "name"));
      copy_str(c->topic, sizeof c->topic, str_of(o, "topic"));
      /* Absent in a file from before categories: no category, flat as then. */
      copy_str(c->category, sizeof c->category, str_of(o, "category"));
      copy_str(c->category_rkey, sizeof c->category_rkey, str_of(o, "categoryKey"));
      c->text = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "text"));
      c->unread = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "unread"));
      const cJSON *mentions = cJSON_GetObjectItemCaseSensitive(o, "mentions");
      c->mentions = cJSON_IsNumber(mentions) && mentions->valuedouble > 0
         ? (mentions->valuedouble > 99 ? 99 : (int) mentions->valuedouble) : 0;
   }
   cJSON_Delete(root);
   return true;
}

/* --- Messages --- */

/* A message's media without its links. The AppView's links are signed for
 * this viewer and expire within the hour, so a cached one is a credential
 * that would be dead by the next launch; what is kept is what to lay out
 * (kind, size, name, alt) until the fetch brings fresh links. */
static bool
add_media(cJSON *o, const murmur_message *m)
{
   if (m->attachment_total > 0) {
      cJSON *list = cJSON_AddArrayToObject(o, "attachments");
      if (!list) {
         return false;
      }
      cJSON_AddNumberToObject(o, "attachmentTotal", m->attachment_total);
      for (int i = 0; i < m->attachment_count; i++) {
         const murmur_attachment *a = &m->attachments[i];
         cJSON *e = cJSON_CreateObject();
         if (!e) {
            return false;
         }
         cJSON_AddNumberToObject(e, "kind", (double) a->kind);
         cJSON_AddStringToObject(e, "key", a->key);
         cJSON_AddStringToObject(e, "name", a->name);
         cJSON_AddStringToObject(e, "mime", a->mime);
         cJSON_AddNumberToObject(e, "size", (double) a->size);
         cJSON_AddNumberToObject(e, "w", a->width);
         cJSON_AddNumberToObject(e, "h", a->height);
         cJSON_AddBoolToObject(e, "spoiler", a->spoiler);
         cJSON_AddStringToObject(e, "alt", a->alt);
         cJSON_AddItemToArray(list, e);
      }
   }
   if (m->has_embed) {
      cJSON *e = cJSON_AddObjectToObject(o, "embed");
      if (!e) {
         return false;
      }
      cJSON_AddStringToObject(e, "uri", m->embed.uri);
      cJSON_AddStringToObject(e, "title", m->embed.title);
      cJSON_AddStringToObject(e, "site", m->embed.site);
      cJSON_AddStringToObject(e, "description", m->embed.description);
   }
   if (m->forwarded) {
      cJSON *f = cJSON_AddObjectToObject(o, "forward");
      if (!f) {
         return false;
      }
      cJSON_AddStringToObject(f, "source", m->forward_source);
      cJSON_AddStringToObject(f, "text", m->forward_text);
   }
   return true;
}

static int
num_of(const cJSON *o, const char *name, int lo, int hi)
{
   const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, name);
   if (!cJSON_IsNumber(v) || v->valuedouble < lo || v->valuedouble > hi) {
      return lo;
   }
   return (int) v->valuedouble;
}

static void
read_media(const cJSON *o, murmur_message *m)
{
   const cJSON *e;
   cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(o, "attachments")) {
      if (m->attachment_count >= MURMUR_ATTACHMENTS_MAX || !cJSON_IsObject(e)) {
         break;
      }
      murmur_attachment *a = &m->attachments[m->attachment_count++];
      a->kind = (murmur_media_kind) num_of(e, "kind", MURMUR_MEDIA_IMAGE, MURMUR_MEDIA_FILE);
      copy_str(a->key, sizeof a->key, str_of(e, "key"));
      copy_str(a->name, sizeof a->name, str_of(e, "name"));
      copy_str(a->mime, sizeof a->mime, str_of(e, "mime"));
      const cJSON *size = cJSON_GetObjectItemCaseSensitive(e, "size");
      a->size = cJSON_IsNumber(size) && size->valuedouble > 0 ? (int64_t) size->valuedouble : 0;
      a->width = num_of(e, "w", 0, 100000);
      a->height = num_of(e, "h", 0, 100000);
      a->spoiler = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "spoiler"));
      copy_str(a->alt, sizeof a->alt, str_of(e, "alt"));
   }
   m->attachment_total = num_of(o, "attachmentTotal", m->attachment_count, 10000);
   const cJSON *embed = cJSON_GetObjectItemCaseSensitive(o, "embed");
   if (cJSON_IsObject(embed) && str_of(embed, "uri")[0]) {
      m->has_embed = true;
      copy_str(m->embed.uri, sizeof m->embed.uri, str_of(embed, "uri"));
      copy_str(m->embed.title, sizeof m->embed.title, str_of(embed, "title"));
      copy_str(m->embed.site, sizeof m->embed.site, str_of(embed, "site"));
      copy_str(m->embed.description, sizeof m->embed.description, str_of(embed, "description"));
   }
   const cJSON *fwd = cJSON_GetObjectItemCaseSensitive(o, "forward");
   if (cJSON_IsObject(fwd)) {
      m->forwarded = true;
      copy_str(m->forward_source, sizeof m->forward_source, str_of(fwd, "source"));
      copy_str(m->forward_text, sizeof m->forward_text, str_of(fwd, "text"));
   }
   m->has_extra = m->attachment_total > 0 || m->has_embed || m->forwarded;
}

bool
murmur_colibri_cache_save_messages(const char *account, const murmur_message_list *list)
{
   char path[MURMUR_PATH_MAX];
   cJSON *items = NULL;
   if (!account || !account[0] || !list || !list->channel[0] ||
       !file_for(path, sizeof path, "msg", list->channel)) {
      return false;
   }
   cJSON *root = new_root(account, list->channel, "messages", &items);
   if (!root) {
      return false;
   }
   for (int i = 0; i < list->count; i++) {
      const murmur_message *m = &list->items[i];
      cJSON *o = cJSON_CreateObject();
      if (!o) {
         cJSON_Delete(root);
         return false;
      }
      cJSON_AddStringToObject(o, "uri", m->uri);
      cJSON_AddStringToObject(o, "rkey", m->rkey);
      cJSON_AddStringToObject(o, "placement", m->placement);
      cJSON_AddStringToObject(o, "did", m->author_did);
      cJSON_AddStringToObject(o, "handle", m->author_handle);
      cJSON_AddStringToObject(o, "name", m->author_name);
      cJSON_AddStringToObject(o, "text", m->text);
      cJSON_AddStringToObject(o, "createdAt", m->created_at);
      cJSON_AddBoolToObject(o, "edited", m->edited);
      if (!add_media(o, m)) {
         cJSON_Delete(o);
         cJSON_Delete(root);
         return false;
      }
      cJSON_AddItemToArray(items, o);
   }
   return saved(path, write_root(path, root));
}

bool
murmur_colibri_cache_load_messages(const char *account, const char *channel, int64_t now,
                                   murmur_message_list *out)
{
   char path[MURMUR_PATH_MAX];
   if (!out || !channel || !file_for(path, sizeof path, "msg", channel)) {
      return false;
   }
   cJSON *root = read_root(path, account, channel);
   const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "messages");
   if (!cJSON_IsArray(items)) {
      cJSON_Delete(root);
      return false;
   }
   murmur_message_list_reset(out);
   copy_str(out->channel, sizeof out->channel, channel);
   const cJSON *o;
   cJSON_ArrayForEach(o, items) {
      if (out->count >= MURMUR_MESSAGES_MAX) {
         break;
      }
      if (!str_of(o, "uri")[0]) {
         continue;
      }
      murmur_message *m = &out->items[out->count++];
      memset(m, 0, sizeof *m);
      copy_str(m->uri, sizeof m->uri, str_of(o, "uri"));
      copy_str(m->rkey, sizeof m->rkey, str_of(o, "rkey"));
      /* A file from before placements were kept cannot say where its messages
       * sit, so "-" stops a read cursor being made from them. */
      copy_str(m->placement, sizeof m->placement,
               cJSON_HasObjectItem(o, "placement") ? str_of(o, "placement") : "-");
      copy_str(m->author_did, sizeof m->author_did, str_of(o, "did"));
      copy_str(m->author_handle, sizeof m->author_handle, str_of(o, "handle"));
      copy_str(m->author_name, sizeof m->author_name, str_of(o, "name"));
      copy_str(m->text, sizeof m->text, str_of(o, "text"));
      copy_str(m->created_at, sizeof m->created_at, str_of(o, "createdAt"));
      m->edited = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "edited"));
      read_media(o, m);
      int64_t epoch = 0;
      if (wf_time_parse_rfc3339(m->created_at, &epoch) == WF_OK) {
         m->created = epoch;
         wf_time_relative(epoch, now, m->age, sizeof m->age);
      }
   }
   cJSON_Delete(root);
   return true;
}

void
murmur_colibri_cache_clear(void)
{
   const char *root = murmur_data_root();
   if (!root) {
      return;
   }
   DIR *dir = opendir(root);
   if (!dir) {
      return;
   }
   struct dirent *ent;
   int removed = 0;
   while ((ent = readdir(dir)) != NULL) {
      if (strncmp(ent->d_name, FILE_PREFIX, strlen(FILE_PREFIX)) != 0) {
         continue;
      }
      char path[MURMUR_PATH_MAX];
      if (murmur_data_path(path, sizeof path, ent->d_name) && remove(path) == 0) {
         removed++;
      }
   }
   closedir(dir);
   MURMUR_LOGI("cache: cleared %d Colibri file(s)", removed);
}
