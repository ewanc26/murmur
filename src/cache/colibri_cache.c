#include "cache/colibri_cache.h"

#include "util/log.h"
#include "util/paths.h"

#include <wolfram/time.h>

#include <cJSON.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
   return write_root(path, root);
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
      cJSON_AddItemToArray(items, o);
   }
   return write_root(path, root);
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
   }
   cJSON_Delete(root);
   return true;
}

/* --- Messages --- */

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
      cJSON_AddStringToObject(o, "did", m->author_did);
      cJSON_AddStringToObject(o, "handle", m->author_handle);
      cJSON_AddStringToObject(o, "name", m->author_name);
      cJSON_AddStringToObject(o, "text", m->text);
      cJSON_AddStringToObject(o, "createdAt", m->created_at);
      cJSON_AddBoolToObject(o, "edited", m->edited);
      cJSON_AddBoolToObject(o, "extra", m->has_extra);
      cJSON_AddItemToArray(items, o);
   }
   return write_root(path, root);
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
      copy_str(m->author_did, sizeof m->author_did, str_of(o, "did"));
      copy_str(m->author_handle, sizeof m->author_handle, str_of(o, "handle"));
      copy_str(m->author_name, sizeof m->author_name, str_of(o, "name"));
      copy_str(m->text, sizeof m->text, str_of(o, "text"));
      copy_str(m->created_at, sizeof m->created_at, str_of(o, "createdAt"));
      m->edited = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "edited"));
      m->has_extra = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "extra"));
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
