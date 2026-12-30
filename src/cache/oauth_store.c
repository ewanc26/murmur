#include "cache/oauth_store.h"

#include "cache/session_store_internal.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/userdata.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAGIC       "MURMUROA"
#define MAGIC_LEN   8
#define VERSION     1
#define HEADER_SIZE (MAGIC_LEN + 1 + 7 + MURMUR_STORE_NONCE_SIZE)
/* Five length-prefixed fields and a checksum. */
#define PAYLOAD_MAX (sizeof(murmur_oauth_record) + 5 * 2 + 4)

typedef enum { FILE_STATE, FILE_TEMP, FILE_KEY } file_kind;

/* In the Wii U user's own folder, so nothing is named after the console's user
 * ID. These names are also listed in util/userdata.c. */
static bool
path_for(char *out, size_t out_size, file_kind kind)
{
   static const char *const NAMES[] = { "oauth.dat", "oauth.tmp", "oauth.key" };
   return murmur_user_path(out, out_size, NAMES[kind]);
}

/* The record's fields, in file order. */
typedef struct {
   char *value;
   size_t size;
} field;

static void
fields_of(murmur_oauth_record *r, field out[5])
{
   out[0] = (field) { r->did, sizeof(r->did) };
   out[1] = (field) { r->handle, sizeof(r->handle) };
   out[2] = (field) { r->issuer, sizeof(r->issuer) };
   out[3] = (field) { r->scope, sizeof(r->scope) };
   out[4] = (field) { r->session, sizeof(r->session) };
}

static bool
encode(const murmur_oauth_record *record, unsigned char *buf, size_t *out_len)
{
   field f[5];
   fields_of((murmur_oauth_record *) record, f);
   size_t len = 0;
   for (int i = 0; i < 5; i++) {
      const char *end = memchr(f[i].value, '\0', f[i].size);
      const size_t n = end ? (size_t) (end - f[i].value) : f[i].size;
      /* Refuse rather than save a clipped credential. */
      if (n >= f[i].size || n > 0xFFFF) {
         return false;
      }
      buf[len++] = (unsigned char) (n >> 8);
      buf[len++] = (unsigned char) n;
      memcpy(buf + len, f[i].value, n);
      len += n;
   }
   const uint32_t sum = murmur_store_checksum(buf, len);
   buf[len++] = (unsigned char) (sum >> 24);
   buf[len++] = (unsigned char) (sum >> 16);
   buf[len++] = (unsigned char) (sum >> 8);
   buf[len++] = (unsigned char) sum;
   *out_len = len;
   return true;
}

static bool
decode(const unsigned char *buf, size_t len, murmur_oauth_record *out)
{
   if (len < 4) {
      return false;
   }
   const size_t body = len - 4;
   const uint32_t sum = ((uint32_t) buf[body] << 24) | ((uint32_t) buf[body + 1] << 16) |
                        ((uint32_t) buf[body + 2] << 8) | (uint32_t) buf[body + 3];
   if (sum != murmur_store_checksum(buf, body)) {
      return false;
   }
   field f[5];
   fields_of(out, f);
   size_t pos = 0;
   for (int i = 0; i < 5; i++) {
      if (pos + 2 > body) {
         return false;
      }
      const size_t n = ((size_t) buf[pos] << 8) | buf[pos + 1];
      pos += 2;
      if (n >= f[i].size || pos + n > body) {
         return false;
      }
      memcpy(f[i].value, buf + pos, n);
      f[i].value[n] = '\0';
      pos += n;
   }
   return pos == body;
}

static bool
read_sealed(const char *path, const unsigned char key[MURMUR_STORE_KEY_SIZE],
            murmur_oauth_record *out)
{
   FILE *f = fopen(path, "rb");
   if (!f) {
      return false;
   }
   unsigned char header[HEADER_SIZE];
   unsigned char *payload = malloc(PAYLOAD_MAX);
   bool ok = payload && fread(header, 1, sizeof(header), f) == sizeof(header) &&
             memcmp(header, MAGIC, MAGIC_LEN) == 0 && header[MAGIC_LEN] == VERSION;
   const size_t len = ok ? fread(payload, 1, PAYLOAD_MAX, f) : 0;
   fclose(f);

   ok = ok && len >= 4 &&
        murmur_store_crypt(key, header + MAGIC_LEN + 8, payload, len) &&
        decode(payload, len, out);
   if (!ok) {
      murmur_store_wipe(out, sizeof(*out));
   }
   if (payload) {
      murmur_store_wipe(payload, PAYLOAD_MAX);
      free(payload);
   }
   return ok;
}

typedef enum {
   TEMP_NONE,  /* no whole temporary file */
   TEMP_MOVED, /* it is the main file now */
   TEMP_STUCK, /* it is whole but could not be renamed: the only good copy */
} temp_state;

/* Make a whole temporary file the main one; a partial one is left alone. Fills
 * `out`, when given, with what it held. */
static temp_state
promote(const char *path, const char *tmp,
        const unsigned char key[MURMUR_STORE_KEY_SIZE], murmur_oauth_record *out)
{
   murmur_oauth_record *held = out ? out : malloc(sizeof(*held));
   const bool whole = held && read_sealed(tmp, key, held);
   temp_state state = TEMP_NONE;
   if (whole) {
      remove(path);
      state = TEMP_MOVED;
      if (rename(tmp, path) != 0) {
         MURMUR_LOGW("oauth store: the session is still in its temporary file");
         state = TEMP_STUCK;
      }
   }
   if (!out && held) {
      murmur_store_wipe(held, sizeof(*held));
      free(held);
   }
   return state;
}

bool
murmur_oauth_store_save(const murmur_oauth_record *record)
{
   char path[MURMUR_PATH_MAX], tmp[MURMUR_PATH_MAX], key_path[MURMUR_PATH_MAX];
   if (!record || !path_for(path, sizeof(path), FILE_STATE) ||
       !path_for(tmp, sizeof(tmp), FILE_TEMP) ||
       !path_for(key_path, sizeof(key_path), FILE_KEY)) {
      return false;
   }

   unsigned char key[MURMUR_STORE_KEY_SIZE];
   /* A zeroed key is kept while a session file is there: it may be sealed
    * under it, and replacing the key ahead of the file would lose that
    * sign-in to a failed save. With nothing beside it, a new key is made. */
   if (!murmur_store_key(key_path, key, true, murmur_oauth_store_present())) {
      return false;
   }

   unsigned char header[HEADER_SIZE];
   memset(header, 0, sizeof(header));
   memcpy(header, MAGIC, MAGIC_LEN);
   header[MAGIC_LEN] = VERSION;

   unsigned char *payload = malloc(PAYLOAD_MAX);
   size_t len = 0;
   bool ok = payload && encode(record, payload, &len) &&
             murmur_store_random(header + MAGIC_LEN + 8, MURMUR_STORE_NONCE_SIZE,
                                 "murmur.oauth.nonce") &&
             murmur_store_crypt(key, header + MAGIC_LEN + 8, payload, len);
   if (ok) {
      /* An interrupted save leaves the newest tokens in the temporary file, so
       * put a whole one in place before writing over it. If it will not move,
       * it stays untouched and the new session is written to the main file, so
       * that one whole copy exists throughout. */
      const bool stuck = promote(path, tmp, key, NULL) == TEMP_STUCK;
      const char *target = stuck ? path : tmp;

      FILE *f = fopen(target, "wb");
      ok = f && fwrite(header, 1, sizeof(header), f) == sizeof(header) &&
           fwrite(payload, 1, len, f) == len;
      if (f && fclose(f) != 0) {
         ok = false;
      }
      if (!ok) {
         remove(target);
      } else if (stuck) {
         remove(tmp); /* or load() would take the older tokens over these */
      } else {
         /* The Wii U's FAT will not rename over a file. Between these two
          * lines only the temporary file exists, which load() reads. */
         remove(path);
         if (rename(tmp, path) != 0) {
            MURMUR_LOGW("oauth store: the new session is still in its temporary file");
         }
      }
   }

   murmur_store_wipe(key, sizeof(key));
   if (payload) {
      murmur_store_wipe(payload, PAYLOAD_MAX);
      free(payload);
   }
   if (!ok) {
      MURMUR_LOGE("oauth store: could not save the session");
   }
   return ok;
}

bool
murmur_oauth_store_load(murmur_oauth_record *out)
{
   if (!out) {
      return false;
   }
   memset(out, 0, sizeof(*out));

   char path[MURMUR_PATH_MAX], tmp[MURMUR_PATH_MAX], key_path[MURMUR_PATH_MAX];
   if (!path_for(path, sizeof(path), FILE_STATE) ||
       !path_for(tmp, sizeof(tmp), FILE_TEMP) ||
       !path_for(key_path, sizeof(key_path), FILE_KEY)) {
      return false;
   }

   unsigned char key[MURMUR_STORE_KEY_SIZE];
   if (!murmur_store_key(key_path, key, false, false)) {
      return false;
   }

   /* A whole temporary file is newer than the main one: it was written from a
    * later token, and the older refresh token may already be spent. */
   const bool ok = promote(path, tmp, key, out) != TEMP_NONE ||
                   read_sealed(path, key, out);
   murmur_store_wipe(key, sizeof(key));
   return ok;
}

bool
murmur_oauth_store_exists(void)
{
   for (file_kind kind = FILE_STATE; kind <= FILE_TEMP; kind++) {
      char path[MURMUR_PATH_MAX];
      if (path_for(path, sizeof(path), kind)) {
         FILE *f = fopen(path, "rb");
         if (f) {
            fclose(f);
            return true;
         }
      }
   }
   return false;
}

bool
murmur_oauth_store_clear(void)
{
   /* With no folder nothing was read or saved, so there is nothing to erase. */
   if (murmur_userdata_status() != MURMUR_USERDATA_READY) {
      return true;
   }
   bool ok = true;
   for (file_kind kind = FILE_STATE; kind <= FILE_KEY; kind++) {
      char path[MURMUR_PATH_MAX];
      const bool gone = path_for(path, sizeof(path), kind) && murmur_store_shred(path);
      /* The key counts too: left behind, it is still part of the sign-in on
       * the card, and a half-erased one is zeros of the right length. Saying
       * so is what lets sign-out report it instead of claiming a clean card. */
      ok = gone && ok;
   }
   return ok;
}

bool
murmur_oauth_store_present(void)
{
   for (file_kind kind = FILE_STATE; kind <= FILE_TEMP; kind++) {
      char path[MURMUR_PATH_MAX];
      struct stat st;
      if (path_for(path, sizeof(path), kind)) {
         errno = 0;
         /* One that will not open is still there. A folder is not a session. */
         if (stat(path, &st) == 0 ? S_ISREG(st.st_mode) : errno != ENOENT) {
            return true;
         }
      }
   }
   return false;
}

murmur_oauth_kept
murmur_oauth_store_keep_unreadable(void)
{
   if (murmur_userdata_status() != MURMUR_USERDATA_READY ||
       !murmur_oauth_store_present()) {
      return MURMUR_OAUTH_KEEP_NONE;
   }
   murmur_oauth_record *probe = malloc(sizeof(*probe));
   if (!probe) {
      return MURMUR_OAUTH_KEEP_STUCK; /* not known to be unreadable: move nothing */
   }
   const bool readable = murmur_oauth_store_load(probe);
   murmur_store_wipe(probe, sizeof(*probe));
   free(probe);
   if (readable) {
      return MURMUR_OAUTH_KEEP_NONE;
   }
   /* The key first, as for an app password. */
   static const char *const NAMES[] = { "oauth.key", "oauth.dat", "oauth.tmp" };
   return murmur_userdata_keep_aside(NAMES, 3, NULL) ? MURMUR_OAUTH_KEEP_MOVED
                                                     : MURMUR_OAUTH_KEEP_STUCK;
}

typedef enum {
   PROBE_BAD,     /* read in full, and it opens nothing */
   PROBE_GOOD,
   PROBE_UNKNOWN, /* it could not be read: it may be fine */
} probe_result;

/* The whole of a file into `buf`. A file that is not there reads as empty. */
static bool
read_whole(const char *path, unsigned char *buf, size_t cap, size_t *len)
{
   *len = 0;
   errno = 0;
   FILE *f = fopen(path, "rb");
   if (!f) {
      return errno == ENOENT;
   }
   *len = fread(buf, 1, cap, f);
   const bool ok = !ferror(f);
   fclose(f);
   return ok;
}

/* Whether either session file opens. Each is read once, into memory already
 * held, so that running short can never look like a bad file. */
static probe_result
probe_files(unsigned char *file, size_t cap, murmur_oauth_record *out)
{
   char path[MURMUR_PATH_MAX];
   unsigned char key[MURMUR_STORE_KEY_SIZE + 1];
   size_t key_len = 0;
   if (!path_for(path, sizeof(path), FILE_KEY) ||
       !read_whole(path, key, sizeof(key), &key_len)) {
      return PROBE_UNKNOWN;
   }
   /* A key of zeros still opens what an earlier build sealed under it, so
    * only its length decides whether it can be tried. */
   const bool key_whole = key_len == MURMUR_STORE_KEY_SIZE;
   probe_result result = PROBE_BAD;
   for (file_kind kind = FILE_STATE; kind <= FILE_TEMP; kind++) {
      size_t len = 0;
      if (!path_for(path, sizeof(path), kind) || !read_whole(path, file, cap, &len)) {
         result = PROBE_UNKNOWN;
         break;
      }
      if (key_whole && len >= HEADER_SIZE + 4 && memcmp(file, MAGIC, MAGIC_LEN) == 0 &&
          file[MAGIC_LEN] == VERSION &&
          murmur_store_crypt(key, file + MAGIC_LEN + 8, file + HEADER_SIZE,
                             len - HEADER_SIZE) &&
          decode(file + HEADER_SIZE, len - HEADER_SIZE, out)) {
         result = PROBE_GOOD;
         break;
      }
   }
   murmur_store_wipe(key, sizeof(key));
   return result;
}

murmur_oauth_discard
murmur_oauth_store_discard_unreadable(void)
{
   if (murmur_userdata_status() != MURMUR_USERDATA_READY) {
      return MURMUR_OAUTH_DISCARD_REFUSED;
   }
   const size_t cap = HEADER_SIZE + PAYLOAD_MAX;
   unsigned char *file = malloc(cap);
   murmur_oauth_record *probe = calloc(1, sizeof(*probe));
   probe_result found = PROBE_UNKNOWN;
   if (file && probe) {
      found = probe_files(file, cap, probe);
   }
   if (file) {
      murmur_store_wipe(file, cap);
      free(file);
   }
   if (probe) {
      murmur_store_wipe(probe, sizeof(*probe));
      free(probe);
   }
   if (found != PROBE_BAD) {
      return MURMUR_OAUTH_DISCARD_REFUSED;
   }
   /* The session files first: the key goes only once both are gone. */
   bool gone = true;
   for (file_kind kind = FILE_STATE; kind <= FILE_TEMP; kind++) {
      char path[MURMUR_PATH_MAX];
      gone = path_for(path, sizeof(path), kind) && murmur_store_shred(path) && gone;
   }
   char key_path[MURMUR_PATH_MAX];
   /* The key goes too, or the erase is only partly done and reported as
    * failed: a half-erased one is zeros of the right length. */
   gone = gone && path_for(key_path, sizeof(key_path), FILE_KEY) &&
          murmur_store_shred(key_path);
   return gone ? MURMUR_OAUTH_DISCARD_ERASED : MURMUR_OAUTH_DISCARD_FAILED;
}
