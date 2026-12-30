/*
 * Unit tests for Murmur's platform-independent code.
 *
 * Scope is deliberately narrow, per AGENTS.md §10: the parts that can be tested
 * without a console are tested properly here, and nothing pretends to stand in
 * for a hardware pass. Rendering, input plumbing, ProcUI lifecycle and anything
 * that talks to a PDS or to Colibri are verified on the Wii U or not at all.
 *
 * The session store, service normaliser, RNG, keyboard, list navigation,
 * entropy gathering and request handshake tests are Murmur's, carried over with
 * the code they test.
 */

#include "app/entropyview.h"
#include "app/signin.h"
#include "app/readmark.h"
#include "atproto/colibri.h"
#include "atproto/readqueue.h"
#include "atproto/session.h"
#include "atproto/atproto.h"
#include "cache/colibri_cache.h"
#include "cache/session_store.h"
#include "cache/session_store_internal.h"
#include "input/input.h"
#include "ui/imagecache.h"
#include "ui/imageview.h"
#include "ui/keyboard.h"
#include "ui/listnav.h"
#include "ui/theme.h"
#include "util/clock.h"
#include "util/entropy.h"
#include "util/entropy_gather.h"
#include "util/heap.h"
#include "util/memreport.h"
#include "util/paths.h"
#include "util/rng.h"
#include "util/userdata.h"

#include <cJSON.h>
#include <SDL.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "test_oauth.h"

void murmur_test_set_root(const char *path);
void murmur_test_log_verbose(int on);
void murmur_test_log_capture_start(void);
const char *murmur_test_log_capture_stop(void);

/* The user most tests play, and two more for the per-user ones. */
#define TEST_USER   0x80000001u
#define TEST_USER_A 0x8000ABCDu
#define TEST_USER_B 0x8000BEEFu
void murmur_test_set_heap(const murmur_heap_numbers *numbers);

static int s_checks = 0;
static int s_failures = 0;
static const char *s_current = "";



#define CHECK(cond)                                                            \
   do {                                                                        \
      s_checks++;                                                              \
      if (!(cond)) {                                                           \
         s_failures++;                                                         \
         fprintf(stderr, "  FAIL %s:%d in %s: %s\n", __FILE__, __LINE__,       \
                 s_current, #cond);                                            \
      }                                                                        \
   } while (0)

#define CHECK_STR(actual, expected)                                            \
   do {                                                                        \
      s_checks++;                                                              \
      if (strcmp((actual), (expected)) != 0) {                                 \
         s_failures++;                                                         \
         fprintf(stderr, "  FAIL %s:%d in %s: got \"%s\", wanted \"%s\"\n",    \
                 __FILE__, __LINE__, s_current, (actual), (expected));         \
      }                                                                        \
   } while (0)

static void
begin(const char *name)
{
   s_current = name;
   printf("- %s\n", name);
}

static void
feed_scribble(murmur_gather *g, int n, int step_x, int step_y, uint32_t tick0)
{
   /* A zig-zag across the panel, offset every call so cells differ. */
   for (int i = 0; i < n; i++) {
      int x = (i * step_x) % MURMUR_GATHER_PANEL_W;
      int y = (i * step_y) % MURMUR_GATHER_PANEL_H;
      murmur_gather_add(g, x, y, tick0 + (uint32_t) i * 7919u);
   }
}

static void
touch_release_at(murmur_input *in, int x, int y)
{
   memset(in, 0, sizeof(*in));
   in->touch_x = x;
   in->touch_y = y;
   in->touch_ended = true;
}

/* --- palette contrast --- */

/* WCAG 2 relative luminance of an sRGB colour. */
static double
luminance(SDL_Color c)
{
   const double v[3] = { c.r / 255.0, c.g / 255.0, c.b / 255.0 };
   double l[3];
   for (int i = 0; i < 3; i++) {
      l[i] = v[i] <= 0.04045 ? v[i] / 12.92 : pow((v[i] + 0.055) / 1.055, 2.4);
   }
   return 0.2126 * l[0] + 0.7152 * l[1] + 0.0722 * l[2];
}

static double
contrast(SDL_Color a, SDL_Color b)
{
   const double la = luminance(a), lb = luminance(b);
   return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}

/* Every pairing the screens actually draw text in, held to WCAG AA for normal
 * text (4.5:1). The TV is read from across a room, so this is a floor, not a
 * target; ui/theme.c's palette clears it with room to spare. */
static void
test_palette_contrast(void)
{
   begin("palette contrast");
   CHECK(contrast(MURMUR_COLOUR_TEXT, MURMUR_COLOUR_TILE) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_TEXT_DIM, MURMUR_COLOUR_TILE) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_ACCENT_TEXT, MURMUR_COLOUR_TILE) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_ERROR, MURMUR_COLOUR_TILE) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_TEXT_DIM, MURMUR_COLOUR_CHIP) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_ON_ACCENT, MURMUR_COLOUR_ACCENT) >= 4.5);
   /* The title and its note sit on the band; the footer, a notice and the
    * empty state's detail sit on the ground, top to bottom. */
   CHECK(contrast(MURMUR_COLOUR_HEADER_TEXT, MURMUR_COLOUR_BAND_TOP) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_TEXT_DIM, MURMUR_COLOUR_BAND_BOTTOM) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_TEXT, MURMUR_COLOUR_BG_BOTTOM) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_TEXT_DIM, MURMUR_COLOUR_BG_BOTTOM) >= 4.5);
   CHECK(contrast(MURMUR_COLOUR_ERROR, MURMUR_COLOUR_BG_BOTTOM) >= 4.5);
   /* A Space's initial on its badge; a channel's glyph on the chip. */
   for (int i = 0; i < MURMUR_BADGE_TINT_COUNT; i++) {
      CHECK(contrast(MURMUR_COLOUR_BADGE_INK, MURMUR_BADGE_TINTS[i]) >= 4.5);
   }
   /* The selection ring and the amber bar have to stand off the card. */
   CHECK(contrast(MURMUR_COLOUR_ACCENT, MURMUR_COLOUR_TILE) >= 3.0);
}

/* --- service URL normalisation --- */

static void
test_normalise_service(void)
{
   begin("service URL normalisation");

   char out[MURMUR_SERVICE_MAX];

   /* Nothing typed falls back to the default PDS rather than failing. */
   CHECK(murmur_session_normalise_service("", out, sizeof(out)));
   CHECK_STR(out, murmur_session_default_service());

   CHECK(murmur_session_normalise_service(NULL, out, sizeof(out)));
   CHECK_STR(out, murmur_session_default_service());

   /* A bare host gets https, because nobody is typing a scheme on a D-pad. */
   CHECK(murmur_session_normalise_service("bsky.social", out, sizeof(out)));
   CHECK_STR(out, "https://bsky.social");

   /* Surrounding whitespace and trailing slashes both go: Wolfram builds
    * "<base>/xrpc/<nsid>", so a trailing slash would double up. */
   CHECK(murmur_session_normalise_service("  bsky.social/  ", out, sizeof(out)));
   CHECK_STR(out, "https://bsky.social");

   CHECK(murmur_session_normalise_service("https://pds.example.com///", out,
                                          sizeof(out)));
   CHECK_STR(out, "https://pds.example.com");

   /* An explicit scheme is respected, including http for a PDS on the LAN. */
   CHECK(murmur_session_normalise_service("http://10.0.0.5:3000", out, sizeof(out)));
   CHECK_STR(out, "http://10.0.0.5:3000");

   /* "://" after a path separator is not a scheme. */
   CHECK(murmur_session_normalise_service("example.com/a://b", out, sizeof(out)));
   CHECK_STR(out, "https://example.com/a://b");

   /* Too long to hold is a refusal, not a truncation that would silently point
    * at the wrong host. */
   char oversized[MURMUR_SERVICE_MAX + 32];
   memset(oversized, 'a', sizeof(oversized) - 1);
   oversized[sizeof(oversized) - 1] = '\0';
   CHECK(!murmur_session_normalise_service(oversized, out, sizeof(out)));
   CHECK_STR(out, "");
}

/* --- the application RNG --- */

/* A fixed stand-in for the 64 bytes `make bundle` writes to entropy.bin. */
static void
fill_test_seed(unsigned char seed[MURMUR_ENTROPY_SEED_SIZE], unsigned char tag)
{
   for (size_t i = 0; i < MURMUR_ENTROPY_SEED_SIZE; i++) {
      seed[i] = (unsigned char) (i * 7u + tag);
   }
}

static void
test_rng(void)
{
   begin("application RNG");

   unsigned char buffer[64];

   /* Unseeded, it must refuse rather than return anything at all — the whole
    * reason this module exists is that the platform's own fallback is not
    * usable, so falling back is never the right answer. */
   murmur_rng_shutdown();
   CHECK(!murmur_rng_ready());
   memset(buffer, 0xAA, sizeof(buffer));
   CHECK(!murmur_rng_bytes(buffer, sizeof(buffer)));

   /* And it zeroes the caller's buffer, so a failure cannot be mistaken for
    * randomness by a caller that forgot to check. */
   bool all_zero = true;
   for (size_t i = 0; i < sizeof(buffer); i++) {
      if (buffer[i] != 0) {
         all_zero = false;
      }
   }
   CHECK(all_zero);

   /* The mbedTLS-shaped entry point must report failure in mbedTLS's terms,
    * because this is what libcurl calls mid-handshake. */
   CHECK(murmur_rng_mbedtls(NULL, buffer, sizeof(buffer)) != 0);

   unsigned char seed[MURMUR_ENTROPY_SEED_SIZE];
   fill_test_seed(seed, 0x11);
   CHECK(murmur_rng_init(seed, sizeof(seed)));
   CHECK(murmur_rng_ready());

   unsigned char first[64];
   CHECK(murmur_rng_bytes(first, sizeof(first)));
   CHECK(murmur_rng_mbedtls(NULL, buffer, sizeof(buffer)) == 0);

   /* Successive draws differ — a DRBG that returned its state verbatim would
    * pass a "did it produce bytes" check but nothing else. */
   CHECK(memcmp(first, buffer, sizeof(first)) != 0);

   /* Re-seeding with the same seed reproduces the same stream. That is the
    * DRBG being deterministic, which is exactly why the seed has to be
    * rotated on every boot (see provision_entropy in atproto/atproto.c). */
   CHECK(murmur_rng_init(seed, sizeof(seed)));
   unsigned char again[64];
   CHECK(murmur_rng_bytes(again, sizeof(again)));
   CHECK(memcmp(first, again, sizeof(first)) == 0);

   /* A different seed gives a different stream. */
   unsigned char other_seed[MURMUR_ENTROPY_SEED_SIZE];
   fill_test_seed(other_seed, 0x77);
   CHECK(murmur_rng_init(other_seed, sizeof(other_seed)));
   unsigned char different[64];
   CHECK(murmur_rng_bytes(different, sizeof(different)));
   CHECK(memcmp(first, different, sizeof(first)) != 0);

   /* Rubbish input is refused rather than producing a weakly seeded generator. */
   CHECK(!murmur_rng_init(NULL, 64));
   CHECK(!murmur_rng_init(seed, 0));

   /* Leave it seeded for the store tests that follow. */
   CHECK(murmur_rng_init(seed, sizeof(seed)));
   CHECK(murmur_rng_ready());
}

/* --- credential store --- */

static long
file_size(const char *path)
{
   FILE *f = fopen(path, "rb");
   if (!f) {
      return -1;
   }
   fseek(f, 0, SEEK_END);
   long size = ftell(f);
   fclose(f);
   return size;
}

/* Read a file and report whether `needle` appears anywhere in its bytes. */
static bool
file_contains(const char *path, const char *needle)
{
   FILE *f = fopen(path, "rb");
   if (!f) {
      return false;
   }

   static char buffer[65536];
   size_t len = fread(buffer, 1, sizeof(buffer) - 1, f);
   fclose(f);
   buffer[len] = '\0';

   const size_t needle_len = strlen(needle);
   if (needle_len == 0 || needle_len > len) {
      return false;
   }
   for (size_t i = 0; i + needle_len <= len; i++) {
      if (memcmp(buffer + i, needle, needle_len) == 0) {
         return true;
      }
   }
   return false;
}

static void
fill_session(murmur_stored_session *s)
{
   memset(s, 0, sizeof(*s));
   snprintf(s->service, sizeof(s->service), "https://pds.example.com");
   snprintf(s->handle, sizeof(s->handle), "someone.bsky.social");
   snprintf(s->did, sizeof(s->did), "did:plc:abcdefghijklmnopqrstuvwx");
   snprintf(s->access_jwt, sizeof(s->access_jwt),
            "eyJhbGciOiJIUzI1NiJ9.ACCESSTOKENPAYLOAD.signaturegoeshere");
   snprintf(s->refresh_jwt, sizeof(s->refresh_jwt),
            "eyJhbGciOiJIUzI1NiJ9.REFRESHTOKENPAYLOAD.othersignature");
}

static void
test_session_store_roundtrip(const char *root)
{
   begin("credential store round trip");

   char session_path[512];
   snprintf(session_path, sizeof(session_path), "%s/users/0/session.dat", root);

   murmur_stored_session written;
   fill_session(&written);

   CHECK(!murmur_session_store_exists());
   CHECK(murmur_session_store_save(&written));
   CHECK(murmur_session_store_exists());

   murmur_stored_session read;
   CHECK(murmur_session_store_load(&read));
   CHECK_STR(read.service, written.service);
   CHECK_STR(read.handle, written.handle);
   CHECK_STR(read.did, written.did);
   CHECK_STR(read.access_jwt, written.access_jwt);
   CHECK_STR(read.refresh_jwt, written.refresh_jwt);

   /* Proves file_contains is actually reading the file, so the four negative
    * assertions below mean something rather than passing vacuously. */
   CHECK(file_contains(session_path, "MURMURSN"));

   /* The whole point of the module: AGENTS.md §7's "at minimum not in
    * plaintext". If a token can be grepped out of the file, it failed. */
   CHECK(!file_contains(session_path, "ACCESSTOKENPAYLOAD"));
   CHECK(!file_contains(session_path, "REFRESHTOKENPAYLOAD"));
   CHECK(!file_contains(session_path, "someone.bsky.social"));
   CHECK(!file_contains(session_path, "did:plc:"));

   /* Saving again must overwrite rather than append. */
   long first = file_size(session_path);
   CHECK(murmur_session_store_save(&written));
   CHECK(file_size(session_path) == first);

   /*
    * A fresh nonce per save means two saves of identical credentials must not
    * produce identical ciphertext — otherwise CTR would be reusing a keystream
    * across writes, and the XOR of two saved sessions would leak.
    *
    * Compared from HEADER_BYTES onwards deliberately: the header carries the
    * nonce, which of course differs, so including it would make this pass
    * even if the payload were not encrypted at all.
    */
   enum { HEADER_BYTES = 32 };
   static char first_bytes[512];
   static char second_bytes[512];
   FILE *f = fopen(session_path, "rb");
   size_t n1 = f ? fread(first_bytes, 1, sizeof(first_bytes), f) : 0;
   if (f) fclose(f);
   CHECK(murmur_session_store_save(&written));
   f = fopen(session_path, "rb");
   size_t n2 = f ? fread(second_bytes, 1, sizeof(second_bytes), f) : 0;
   if (f) fclose(f);
   CHECK(n1 > (size_t) HEADER_BYTES && n1 == n2);
   if (n1 > (size_t) HEADER_BYTES && n1 == n2) {
      CHECK(memcmp(first_bytes + HEADER_BYTES, second_bytes + HEADER_BYTES,
                   n1 - HEADER_BYTES) != 0);
   }

   memset(&written, 0, sizeof(written));
   memset(&read, 0, sizeof(read));
}

/* An erase cut short leaves a key of zeros, which anyone could use. */
static void
test_session_store_zeroed_key(const char *root)
{
   begin("a key file of zeros is not a key");

   char session_path[512];
   char tmp_path[512];
   char key_path[512];
   snprintf(session_path, sizeof(session_path), "%s/users/0/session.dat", root);
   snprintf(tmp_path, sizeof(tmp_path), "%s/users/0/session.dat.tmp", root);
   snprintf(key_path, sizeof(key_path), "%s/users/0/device.key", root);
   static const unsigned char ZEROS[32];

   murmur_stored_session written;
   fill_session(&written);
   murmur_stored_session read;

   /* A lone key: a session beside it would be moved aside, key and all. */
   CHECK(murmur_session_store_clear());
   FILE *f = fopen(key_path, "wb");
   CHECK(f && fwrite(ZEROS, 1, sizeof(ZEROS), f) == sizeof(ZEROS));
   if (f) {
      fclose(f);
   }
   CHECK(murmur_session_store_save(&written));
   unsigned char key[32] = { 0 };
   f = fopen(key_path, "rb");
   CHECK(f && fread(key, 1, sizeof(key), f) == sizeof(key));
   if (f) {
      fclose(f);
   }
   CHECK(memcmp(key, ZEROS, sizeof(ZEROS)) != 0);
   CHECK(murmur_session_store_load(&read));
   CHECK_STR(read.handle, written.handle);
   CHECK(murmur_session_store_clear());

   /* A session already sealed under zeros, as an earlier build could write
    * it (made from fill_session() with made-up data). It still reads, and
    * its key is left while it is there: replacing it ahead of the file would
    * lose the sign-in to a failed save. */
   static const unsigned char SEALED[] = {
      0x4d, 0x55, 0x52, 0x4d, 0x55, 0x52, 0x53, 0x4e, 0x01, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
      0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0xf5, 0x12, 0x72, 0x4f,
      0x0c, 0x9f, 0xdc, 0x38, 0xe3, 0x2a, 0x47, 0x05, 0xbc, 0xd4, 0x4c, 0x6d,
      0xc5, 0xbc, 0x97, 0x37, 0xcd, 0x53, 0x91, 0x83, 0xdd, 0x15, 0xb3, 0x7d,
      0xbe, 0xdf, 0x44, 0x8a, 0x79, 0xd8, 0xa1, 0x77, 0x9e, 0xb0, 0x90, 0x7e,
      0xf8, 0x0a, 0x9d, 0xff, 0x5f, 0x26, 0xfe, 0xee, 0x42, 0x53, 0xbf, 0x47,
      0xb2, 0x30, 0xb8, 0x7f, 0xc9, 0x28, 0xd1, 0x80, 0x32, 0x49, 0xef, 0x33,
      0x3c, 0xe2, 0x8f, 0xe8, 0x57, 0x6e, 0xa5, 0x88, 0xfc, 0x66, 0x50, 0x4f,
      0x7b, 0xa7, 0x7d, 0x83, 0x74, 0x9a, 0xbc, 0xd8, 0xd2, 0xa0, 0x7b, 0xe7,
      0x6e, 0x15, 0xed, 0x2f, 0x58, 0x0b, 0x98, 0x9f, 0xfd, 0xf9, 0x45, 0xdd,
      0xc9, 0xde, 0xba, 0x72, 0x26, 0xbd, 0xa5, 0x4d, 0x79, 0xd8, 0x09, 0x8d,
      0x4b, 0x25, 0xda, 0xff, 0x86, 0x76, 0xa4, 0xfd, 0xf6, 0x60, 0xd6, 0xa3,
      0x91, 0x81, 0xfc, 0xbf, 0xf7, 0xb2, 0xc0, 0x7b, 0x70, 0xe5, 0xbd, 0xfc,
      0x6b, 0x37, 0xcd, 0x62, 0xd6, 0x3e, 0x18, 0x32, 0x3f, 0x72, 0xb1, 0xc2,
      0xf2, 0xb3, 0xc8, 0x3a, 0x1f, 0x9c, 0x53, 0xbb, 0xf7, 0x29, 0xfd, 0x83,
      0x39, 0x99, 0x7f, 0x9e, 0x33, 0x4b, 0x52, 0x41, 0xf7, 0xaf, 0x60, 0xca,
      0xcb, 0xb3, 0xa5, 0xba, 0x95, 0x7b, 0xf8, 0xb2, 0xb8, 0x94, 0x8c, 0x8d,
      0x2b, 0xab, 0x5f, 0x98, 0x52, 0x0f, 0xb3, 0x29, 0x99, 0x51, 0x11, 0xfe,
      0x20, 0x7c, 0x15, 0xe1, 0x06, 0x70, 0xc1, 0xb4,
   };
   f = fopen(session_path, "wb");
   CHECK(f && fwrite(SEALED, 1, sizeof(SEALED), f) == sizeof(SEALED));
   if (f) {
      fclose(f);
   }
   f = fopen(key_path, "wb");
   CHECK(f && fwrite(ZEROS, 1, sizeof(ZEROS), f) == sizeof(ZEROS));
   if (f) {
      fclose(f);
   }
   CHECK(murmur_session_store_load(&read));
   CHECK_STR(read.handle, written.handle);
   CHECK(murmur_session_store_save(&read));
   CHECK(murmur_session_store_load(&read));
   f = fopen(key_path, "rb");
   CHECK(f && fread(key, 1, sizeof(key), f) == sizeof(key) &&
         memcmp(key, ZEROS, sizeof(ZEROS)) == 0);
   if (f) {
      fclose(f);
   }
   CHECK(murmur_session_store_clear());

   /* Only an unfinished save is there: a load does not read it, so the save
    * keeps it aside with its zeroed key, as any unreadable session, and the
    * new session gets a fresh key. Nothing is sealed under zeros and the
    * unfinished save is not lost. */
   f = fopen(tmp_path, "wb");
   CHECK(f && fwrite(SEALED, 1, sizeof(SEALED), f) == sizeof(SEALED));
   if (f) {
      fclose(f);
   }
   f = fopen(key_path, "wb");
   CHECK(f && fwrite(ZEROS, 1, sizeof(ZEROS), f) == sizeof(ZEROS));
   if (f) {
      fclose(f);
   }
   CHECK(murmur_session_store_save(&written));
   CHECK(murmur_session_store_load(&read));
   f = fopen(key_path, "rb");
   CHECK(f && fread(key, 1, sizeof(key), f) == sizeof(key) &&
         memcmp(key, ZEROS, sizeof(ZEROS)) != 0);
   if (f) {
      fclose(f);
   }
   char kept_path[512];
   snprintf(kept_path, sizeof(kept_path), "%s/users/0/kept-0/device.key", root);
   f = fopen(kept_path, "rb");
   CHECK(f && fread(key, 1, sizeof(key), f) == sizeof(key) &&
         memcmp(key, ZEROS, sizeof(ZEROS)) == 0);
   if (f) {
      fclose(f);
   }
   CHECK(murmur_session_store_clear());
   /* Leave no kept folder for the tests after this one. */
   CHECK(remove(kept_path) == 0);
   snprintf(kept_path, sizeof(kept_path), "%s/users/0/kept-0/session.dat.tmp",
            root);
   CHECK(remove(kept_path) == 0);
   snprintf(kept_path, sizeof(kept_path), "%s/users/0/kept-0", root);
   CHECK(rmdir(kept_path) == 0);
}

static void
test_session_store_clear(const char *root)
{
   begin("credential store sign-out");

   char session_path[512];
   char key_path[512];
   snprintf(session_path, sizeof(session_path), "%s/users/0/session.dat", root);
   snprintf(key_path, sizeof(key_path), "%s/users/0/device.key", root);

   murmur_stored_session written;
   fill_session(&written);
   CHECK(murmur_session_store_save(&written));

   CHECK(murmur_session_store_clear());
   CHECK(!murmur_session_store_exists());
   CHECK(file_size(session_path) == -1);
   /* The device key goes too, so any copy of session.dat taken before signing
    * out is left without the key it was written under. */
   CHECK(file_size(key_path) == -1);

   murmur_stored_session read;
   CHECK(!murmur_session_store_load(&read));
   CHECK_STR(read.handle, "");
}

static void
test_session_store_rejects_damage(const char *root)
{
   begin("credential store rejects a damaged or foreign file");

   char session_path[512];
   char key_path[512];
   snprintf(session_path, sizeof(session_path), "%s/users/0/session.dat", root);
   snprintf(key_path, sizeof(key_path), "%s/users/0/device.key", root);

   murmur_stored_session written;
   fill_session(&written);
   CHECK(murmur_session_store_save(&written));

   /* Flip a bit in the ciphertext: the payload checksum must catch it rather
    * than handing back a mangled token that would fail confusingly later. */
   FILE *f = fopen(session_path, "r+b");
   CHECK(f != NULL);
   if (f) {
      fseek(f, 40, SEEK_SET);
      int byte = fgetc(f);
      fseek(f, 40, SEEK_SET);
      fputc(byte ^ 0x40, f);
      fclose(f);
   }

   murmur_stored_session read;
   CHECK(!murmur_session_store_load(&read));

   /* A session file written under a different device key must be rejected,
    * not silently decrypted into garbage. */
   CHECK(murmur_session_store_save(&written));
   CHECK(remove(key_path) == 0);
   CHECK(!murmur_session_store_load(&read));

   /* Something that is not a session file at all. */
   f = fopen(session_path, "wb");
   CHECK(f != NULL);
   if (f) {
      fputs("this is not a session file", f);
      fclose(f);
   }
   CHECK(!murmur_session_store_load(&read));

   murmur_session_store_clear();
}

static void
test_session_store_needs_entropy(void)
{
   begin("credential store refuses to run without entropy");

   murmur_stored_session written;
   fill_session(&written);

   /*
    * With no seeded generator there is no safe way to mint a device key or a
    * CTR nonce, and the platform's own fallback is the tick counter. Saving
    * has to fail rather than produce a file whose key is guessable from the
    * console's uptime.
    */
   murmur_rng_shutdown();
   CHECK(!murmur_session_store_save(&written));
   CHECK(!murmur_session_store_exists());

   unsigned char seed[MURMUR_ENTROPY_SEED_SIZE];
   fill_test_seed(seed, 0x11);
   CHECK(murmur_rng_init(seed, sizeof(seed)));
   CHECK(murmur_session_store_save(&written));

   murmur_session_store_clear();
   memset(&written, 0, sizeof(written));
}

/* --- keyboard --- */

/* One frame in which exactly `btn` was pressed. */
static murmur_input
tap(murmur_button btn)
{
   murmur_input in;
   memset(&in, 0, sizeof(in));
   in.pressed[btn] = true;
   in.held[btn] = true;
   return in;
}

static void
type_key(murmur_keyboard *kb, int row, int col)
{
   kb->row = row;
   kb->col = col;
   murmur_input in = tap(MURMUR_BTN_CONFIRM);
   murmur_keyboard_update(kb, &in);
}

static void
test_keyboard_typing(void)
{
   begin("keyboard typing and layers");

   char buffer[16] = "";
   murmur_keyboard kb;
   murmur_keyboard_open(&kb, buffer, sizeof(buffer), false, false);

   /* Row 1 is "qwertyuiop". */
   type_key(&kb, 1, 0);
   type_key(&kb, 1, 1);
   CHECK_STR(buffer, "qw");

   /* Function row, first key: shift. It is sticky, so both following letters
    * come out capitalised. */
   type_key(&kb, 4, 0);
   type_key(&kb, 1, 0);
   type_key(&kb, 1, 1);
   CHECK_STR(buffer, "qwQW");

   /* Shift again to go back down. */
   type_key(&kb, 4, 0);
   type_key(&kb, 1, 2);
   CHECK_STR(buffer, "qwQWe");

   /* Space bar is the third function key. */
   type_key(&kb, 4, 2);
   CHECK_STR(buffer, "qwQWe ");

   /* B is backspace, without having to walk the focus to the Del key. */
   murmur_input back = tap(MURMUR_BTN_BACK);
   murmur_keyboard_update(&kb, &back);
   CHECK_STR(buffer, "qwQWe");

   /* Del key (fourth function key) does the same thing. */
   type_key(&kb, 4, 3);
   CHECK_STR(buffer, "qwQW");

   /* OK and Cancel are reported to the caller rather than editing. */
   kb.row = 4;
   kb.col = 4;
   murmur_input confirm = tap(MURMUR_BTN_CONFIRM);
   CHECK(murmur_keyboard_update(&kb, &confirm) == MURMUR_KB_ACCEPTED);
   kb.row = 4;
   kb.col = 5;
   CHECK(murmur_keyboard_update(&kb, &confirm) == MURMUR_KB_CANCELLED);
   CHECK_STR(buffer, "qwQW");

   /* The Emoji key swaps in a layer of multi-byte characters; typing one
    * appends its whole UTF-8 sequence and Del removes it in one step. */
   buffer[0] = '\0';
   type_key(&kb, 4, 6);
   type_key(&kb, 0, 0);
   CHECK_STR(buffer, "\xF0\x9F\x98\x80");
   type_key(&kb, 4, 3);
   CHECK_STR(buffer, "");
}

/*
 * A post's draft needs paragraph breaks, so the keyboard it is typed on has a
 * Ret key; a handle, a password or a query is one line and keeps the wider
 * space bar. The text renderer already breaks on '\n', so nothing else has to
 * change for the break to survive into the card.
 */
static void
test_keyboard_multiline(void)
{
   begin("a post's keyboard types line breaks; a one-line field has no Ret");

   char buffer[32] = "";
   murmur_keyboard kb;
   murmur_keyboard_open(&kb, buffer, sizeof(buffer), false, true);

   /* Row 1 is "qwertyuiop"; the function row is Shift, #+=, Space, Del, Ret,
    * OK, Cancel, Emoji. */
   type_key(&kb, 1, 0);
   type_key(&kb, 4, 4);
   type_key(&kb, 1, 1);
   CHECK_STR(buffer, "q\nw");

   /* B steps over a break like any other byte. */
   murmur_input back = tap(MURMUR_BTN_BACK);
   murmur_keyboard_update(&kb, &back);
   CHECK_STR(buffer, "q\n");

   /* The same key on a single-line field is OK, which reports to the caller
    * and leaves the buffer alone. */
   char single[8] = "";
   murmur_keyboard_open(&kb, single, sizeof(single), false, false);
   type_key(&kb, 4, 4);
   CHECK_STR(single, "");
}

static void
test_keyboard_bounds(void)
{
   begin("keyboard respects the buffer it was given");

   char buffer[4] = "";
   murmur_keyboard kb;
   murmur_keyboard_open(&kb, buffer, sizeof(buffer), false, false);

   for (int i = 0; i < 10; i++) {
      type_key(&kb, 1, 0);
   }
   /* Three characters plus a terminator, and no overrun. */
   CHECK_STR(buffer, "qqq");

   /* Backspacing an empty buffer must not walk backwards out of it. */
   char empty[8] = "";
   murmur_keyboard_open(&kb, empty, sizeof(empty), false, false);
   murmur_input back = tap(MURMUR_BTN_BACK);
   murmur_keyboard_update(&kb, &back);
   murmur_keyboard_update(&kb, &back);
   CHECK_STR(empty, "");
}

static void
test_keyboard_multibyte(void)
{
   begin("keyboard deletes whole codepoints");

   /* Seeded from stored text rather than typed: display names and handles are
    * UTF-8, and deleting one byte of a multi-byte sequence would leave a
    * dangling continuation byte that renders as tofu. */
   char buffer[32] = "caf\xc3\xa9";   /* "café" */
   murmur_keyboard kb;
   murmur_keyboard_open(&kb, buffer, sizeof(buffer), false, false);

   murmur_input back = tap(MURMUR_BTN_BACK);
   murmur_keyboard_update(&kb, &back);
   CHECK_STR(buffer, "caf");
}

static void
test_keyboard_display(void)
{
   begin("keyboard display text");

   char buffer[64] = "hello";
   murmur_keyboard kb;
   char shown[32];

   /* Plain text, with a caret so an empty field still reads as focused. */
   murmur_keyboard_open(&kb, buffer, sizeof(buffer), false, false);
   murmur_keyboard_display_text(&kb, shown, sizeof(shown));
   CHECK_STR(shown, "hello_");

   /* Masked: one dot per character, never the characters themselves. */
   murmur_keyboard_open(&kb, buffer, sizeof(buffer), true, false);
   murmur_keyboard_display_text(&kb, shown, sizeof(shown));
   CHECK_STR(shown, "*****_");

   /* A masked multi-byte string is masked per character, not per byte. */
   char accented[32] = "caf\xc3\xa9";
   murmur_keyboard_open(&kb, accented, sizeof(accented), true, false);
   murmur_keyboard_display_text(&kb, shown, sizeof(shown));
   CHECK_STR(shown, "****_");

   /* Longer than the field: the tail is kept, because that is where the caret
    * is, and the window never opens mid-codepoint. */
   char lengthy[64] = "abcdefghijklmnopqrstuvwxyz";
   murmur_keyboard_open(&kb, lengthy, sizeof(lengthy), false, false);
   char narrow[8];
   murmur_keyboard_display_text(&kb, narrow, sizeof(narrow));
   CHECK_STR(narrow, "uvwxyz_");

   /* An empty buffer is just the caret. */
   char blank[8] = "";
   murmur_keyboard_open(&kb, blank, sizeof(blank), false, false);
   murmur_keyboard_display_text(&kb, shown, sizeof(shown));
   CHECK_STR(shown, "_");
}


static void
put_bytes_short(const char *path)
{
   FILE *f = fopen(path, "wb");
   CHECK(f != NULL);
   if (f) {
      fputs("short", f);
      fclose(f);
   }
}

static void
test_entropy_boot_seed(const char *root)
{
   begin("the working seed differs from one start to the next");

   char path[512];
   snprintf(path, sizeof(path), "%s/boot-seed.bin", root);
   unsigned char file[MURMUR_ENTROPY_SEED_SIZE], after[MURMUR_ENTROPY_SEED_SIZE];
   unsigned char one[MURMUR_ENTROPY_SEED_SIZE], two[MURMUR_ENTROPY_SEED_SIZE];
   for (int i = 0; i < MURMUR_ENTROPY_SEED_SIZE; i++) {
      file[i] = (unsigned char) i;
   }
   CHECK(murmur_entropy_seed_save(path, file));

   CHECK(murmur_entropy_seed_begin(path, 1000u, 7u, one));
   CHECK(murmur_entropy_seed_begin(path, 1000u, 7u, two));
   CHECK(memcmp(one, two, sizeof(one)) == 0);
   CHECK(memcmp(one, file, 32) != 0);
   CHECK(memcmp(one + 32, file + 32, 32) != 0);

   /* The same file at a later time, and at the same time on another tick. */
   CHECK(murmur_entropy_seed_begin(path, 2000u, 7u, two));
   CHECK(memcmp(one, two, 32) != 0);
   CHECK(memcmp(one + 32, two + 32, 32) != 0);
   CHECK(murmur_entropy_seed_begin(path, 1000u, 8u, two));
   CHECK(memcmp(one, two, 32) != 0);
   CHECK(memcmp(one + 32, two + 32, 32) != 0);

   /* The generator built on it differs too. */
   unsigned char drawn[32], other[32];
   const bool was_ready = murmur_rng_ready();
   CHECK(murmur_entropy_seed_begin(path, 2000u, 7u, two));
   CHECK(murmur_rng_init(one, sizeof(one)));
   CHECK(murmur_rng_bytes(drawn, sizeof(drawn)));
   CHECK(murmur_rng_init(two, sizeof(two)));
   CHECK(murmur_rng_bytes(other, sizeof(other)));
   CHECK(memcmp(drawn, other, sizeof(drawn)) != 0);
   /* Leave the generator ready or not, as it was found. */
   if (!was_ready) {
      murmur_rng_shutdown();
   }

   /* Another file at the same moment. */
   file[0] ^= 1u;
   CHECK(murmur_entropy_seed_save(path, file));
   CHECK(murmur_entropy_seed_begin(path, 1000u, 7u, two));
   CHECK(memcmp(one, two, 32) != 0);
   CHECK(memcmp(one + 32, two + 32, 32) != 0);

   /* Reading it changes nothing on the card. */
   CHECK(murmur_entropy_seed_load(path, after));
   CHECK(memcmp(after, file, sizeof(file)) == 0);

   /* The clock never stands in for a seed. */
   static const unsigned char zero[MURMUR_ENTROPY_SEED_SIZE];
   put_bytes_short(path);
   memset(two, 0xa5, sizeof(two));
   CHECK(!murmur_entropy_seed_begin(path, 1000u, 7u, two));
   CHECK(memcmp(two, zero, sizeof(two)) == 0);
   memset(two, 0xa5, sizeof(two));
   CHECK(!murmur_entropy_seed_begin("/nonexistent-dir/x/entropy.bin", 1000u, 7u, two));
   CHECK(memcmp(two, zero, sizeof(two)) == 0);
}

static size_t
slurp_bytes(const char *path, unsigned char *out, size_t size)
{
   FILE *f = fopen(path, "rb");
   if (!f) {
      return 0;
   }
   const size_t n = fread(out, 1, size, f);
   fclose(f);
   return n;
}

static void
test_entropy_provisioning(const char *root)
{
   begin("generators are enabled only when provisioning completes");

   char dir[512], seed_path[600], block[600], session[600], key[600];
   snprintf(dir, sizeof(dir), "%s/provision", root);
   snprintf(seed_path, sizeof(seed_path), "%s/entropy.bin", dir);
   snprintf(block, sizeof(block), "%s/entropy.bin.tmp", dir);
   char cmd[600];
   snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
   CHECK(system(cmd) == 0);
   CHECK(mkdir(dir, 0700) == 0);
   murmur_test_set_root(dir);
   CHECK(murmur_userdata_init(0x80000001u) == MURMUR_USERDATA_READY);
   CHECK(murmur_user_path(session, sizeof(session), "session.dat"));
   CHECK(murmur_user_path(key, sizeof(key), "device.key"));
   const bool was_ready = murmur_rng_ready();

   unsigned char seed[MURMUR_ENTROPY_SEED_SIZE];
   unsigned char now[MURMUR_ENTROPY_SEED_SIZE + 1];
   for (int i = 0; i < MURMUR_ENTROPY_SEED_SIZE; i++) {
      seed[i] = (unsigned char) (200 - i);
   }
   CHECK(murmur_entropy_seed_save(seed_path, seed));

   /* A saved sign-in, which must come through untouched. */
   CHECK(murmur_rng_init(seed, sizeof(seed)));
   static murmur_stored_session stored;
   memset(&stored, 0, sizeof(stored));
   snprintf(stored.service, sizeof(stored.service), "https://pds.example");
   snprintf(stored.handle, sizeof(stored.handle), "a.example");
   snprintf(stored.did, sizeof(stored.did), "did:plc:provision");
   snprintf(stored.access_jwt, sizeof(stored.access_jwt), "access");
   snprintf(stored.refresh_jwt, sizeof(stored.refresh_jwt), "refresh");
   CHECK(murmur_session_store_save(&stored));
   static unsigned char session_before[65536], session_after[65536];
   unsigned char key_before[64], key_after[64];
   const size_t session_len = slurp_bytes(session, session_before, sizeof(session_before));
   const size_t key_len = slurp_bytes(key, key_before, sizeof(key_before));
   CHECK(session_len > 0 && key_len > 0);
   murmur_rng_shutdown();

   /* A directory where the next seed is written makes the save fail. */
   CHECK(mkdir(block, 0700) == 0);
   murmur_atproto_init();
   CHECK(!murmur_rng_ready());
   CHECK(murmur_atproto_seed_failed());
   CHECK(!murmur_atproto_needs_seed());
   CHECK(slurp_bytes(seed_path, now, sizeof(now)) == sizeof(seed));
   CHECK(memcmp(now, seed, sizeof(seed)) == 0);
   CHECK(!murmur_session_store_save(&stored));
   CHECK(murmur_session_store_load(&stored));
   CHECK(strcmp(stored.did, "did:plc:provision") == 0);
   CHECK(slurp_bytes(session, session_after, sizeof(session_after)) == session_len);
   CHECK(memcmp(session_before, session_after, session_len) == 0);
   CHECK(slurp_bytes(key, key_after, sizeof(key_after)) == key_len);
   CHECK(memcmp(key_before, key_after, key_len) == 0);
   murmur_atproto_shutdown();

   /* With the card writable again the same seed is used and replaced. */
   CHECK(rmdir(block) == 0);
   murmur_atproto_init();
   CHECK(murmur_rng_ready());
   CHECK(!murmur_atproto_seed_failed());
   CHECK(slurp_bytes(seed_path, now, sizeof(now)) == sizeof(seed));
   CHECK(memcmp(now, seed, sizeof(seed)) != 0);
   murmur_atproto_shutdown();

   /* A damaged seed is not reported as a setup that failed part way. */
   put_bytes_short(seed_path);
   murmur_atproto_init();
   CHECK(!murmur_rng_ready());
   CHECK(!murmur_atproto_seed_failed());
   CHECK(!murmur_atproto_needs_seed());
   murmur_atproto_shutdown();

   /* Later tests get the same data root and readiness as before. */
   murmur_test_set_root(root);
   CHECK(murmur_userdata_init(0x80000001u) == MURMUR_USERDATA_READY);
   if (was_ready) {
      CHECK(murmur_rng_init(seed, sizeof(seed)));
   }
}

static void
test_entropy_gather(const char *root)
{
   begin("first-run seed from touch input");

   murmur_gather g;
   unsigned char seed[MURMUR_ENTROPY_SEED_SIZE];

   /* A resting finger, or jitter under 4px, is not a stream of samples. */
   murmur_gather_init(&g, "dev", 3);
   for (int i = 0; i < 5000; i++) {
      murmur_gather_add(&g, 100 + (i & 1), 100 + ((i >> 1) & 1), (uint32_t) i);
   }
   CHECK(g.accepted <= 1);
   CHECK(!murmur_gather_done(&g));
   CHECK(!murmur_gather_finish(&g, seed));
   {
      int zero = 1;
      for (int i = 0; i < MURMUR_ENTROPY_SEED_SIZE; i++) if (seed[i]) zero = 0;
      CHECK(zero);   /* refusal leaves nothing behind */
   }

   /* Plenty of movement in one small area: enough samples, too few places. */
   murmur_gather_init(&g, NULL, 0);
   for (int i = 0; i < 2000; i++) {
      murmur_gather_add(&g, 100 + (i % 2) * 20, 100 + (i % 3) * 10, (uint32_t) i);
   }
   CHECK(g.accepted == MURMUR_GATHER_SAMPLES);
   CHECK(g.cells < MURMUR_GATHER_CELLS);
   CHECK(!murmur_gather_done(&g));
   CHECK(murmur_gather_percent(&g) < 100);

   /* Off-panel coordinates are refused. */
   CHECK(!murmur_gather_add(&g, -1, 5, 0));
   CHECK(!murmur_gather_add(&g, 5, MURMUR_GATHER_PANEL_H, 0));

   /* A real scribble completes, and different strokes give different seeds. */
   unsigned char a[MURMUR_ENTROPY_SEED_SIZE], b[MURMUR_ENTROPY_SEED_SIZE];
   murmur_gather_init(&g, "dev", 3);
   feed_scribble(&g, 3000, 37, 23, 1000);
   CHECK(murmur_gather_done(&g));
   CHECK(murmur_gather_percent(&g) == 100);
   CHECK(murmur_gather_finish(&g, a));
   murmur_gather_init(&g, "dev", 3);
   feed_scribble(&g, 3000, 41, 29, 1000);
   CHECK(murmur_gather_finish(&g, b));
   CHECK(memcmp(a, b, sizeof a) != 0);
   /* Same input, same device bytes: same seed (it is a hash, not a coin). */
   murmur_gather_init(&g, "dev", 3);
   feed_scribble(&g, 3000, 37, 23, 1000);
   unsigned char c[MURMUR_ENTROPY_SEED_SIZE];
   CHECK(murmur_gather_finish(&g, c));
   CHECK(memcmp(a, c, sizeof a) == 0);
   /* Different device bytes, same strokes: different seed. */
   murmur_gather_init(&g, "other", 5);
   feed_scribble(&g, 3000, 37, 23, 1000);
   CHECK(murmur_gather_finish(&g, c));
   CHECK(memcmp(a, c, sizeof a) != 0);
   /* The two halves are not the same bytes (48 from one digest, 16 from the other). */
   CHECK(memcmp(a, a + 48, 16) != 0);

   /* The screen: collects from touch, saves, then asks for a restart. */
   char path[300];
   snprintf(path, sizeof path, "%s/gathered.bin", root);
   remove(path);
   murmur_entropy_view v;
   murmur_entropy_view_init(&v, path, "dev", 3);
   murmur_input in;
   memset(&in, 0, sizeof in);
   CHECK(!murmur_entropy_seed_exists(path));
   for (int i = 0; i < 3000 && v.state == MURMUR_ENTROPY_VIEW_COLLECTING; i++) {
      in.touch_down = true;
      in.touch_x = (i * 37) % MURMUR_GATHER_PANEL_W;
      in.touch_y = (i * 23) % MURMUR_GATHER_PANEL_H;
      CHECK(murmur_entropy_view_update(&v, &in, 5000u + (uint32_t) i * 7919u) == MURMUR_ENTROPY_VIEW_STAY);
   }
   CHECK(v.state == MURMUR_ENTROPY_VIEW_SAVED);
   CHECK(murmur_entropy_seed_exists(path));
   unsigned char loaded[MURMUR_ENTROPY_SEED_SIZE];
   CHECK(murmur_entropy_seed_load(path, loaded));
   in.touch_down = false;
   in.pressed[MURMUR_BTN_CONFIRM] = true;
   CHECK(murmur_entropy_view_update(&v, &in, 0) == MURMUR_ENTROPY_VIEW_QUIT);
   remove(path);

   /* An unwritable path fails visibly and can be retried. */
   murmur_entropy_view_init(&v, "/nonexistent-dir/x/entropy.bin", NULL, 0);
   memset(&in, 0, sizeof in);
   for (int i = 0; i < 3000 && v.state == MURMUR_ENTROPY_VIEW_COLLECTING; i++) {
      in.touch_down = true;
      in.touch_x = (i * 37) % MURMUR_GATHER_PANEL_W;
      in.touch_y = (i * 23) % MURMUR_GATHER_PANEL_H;
      murmur_entropy_view_update(&v, &in, (uint32_t) i);
   }
   CHECK(v.state == MURMUR_ENTROPY_VIEW_FAILED);
   memset(&in, 0, sizeof in);
   in.pressed[MURMUR_BTN_BACK] = true;
   CHECK(murmur_entropy_view_update(&v, &in, 0) == MURMUR_ENTROPY_VIEW_SKIP);
}

static void
test_selection_survives_a_shrinking_list(void)
{
   begin("selection survives a list shrinking under it");

   /*
    * Regression. Replying re-roots the thread on the parent, which is usually
    * far shorter than what was on screen. The cursor stayed where it was, and
    * the scroll maths only ever raises `scroll` to meet `selected` — so it
    * could not recover. The draw loop started past the end, the screen went
    * blank, and it took one press of UP per row to escape. The user's own
    * reply was invisible, which is the one thing that path exists to show.
    */
   int selected = 25;
   int scroll = 25;

   murmur_list_clamp(&selected, &scroll, 4);
   CHECK(selected == 3);
   CHECK(scroll == 0);

   /* An in-range cursor is left alone — this must not fight normal scrolling. */
   selected = 7;
   scroll = 5;
   murmur_list_clamp(&selected, &scroll, 20);
   CHECK(selected == 7);
   CHECK(scroll == 5);

   /* `scroll` is never allowed past `selected`, which would draw the cursor
    * off the top of the viewport. */
   selected = 2;
   scroll = 9;
   murmur_list_clamp(&selected, &scroll, 20);
   CHECK(selected == 2);
   CHECK(scroll == 2);

   /* An empty list reports -1 rather than 0, so a caller that forgot its own
    * emptiness check indexes out of range loudly rather than reading row 0. */
   selected = 7;
   scroll = 3;
   murmur_list_clamp(&selected, &scroll, 0);
   CHECK(selected == -1);
   CHECK(scroll == 0);

   /* Negative input is brought back rather than propagated. */
   selected = -5;
   scroll = -5;
   murmur_list_clamp(&selected, &scroll, 10);
   CHECK(selected == 0);
   CHECK(scroll == 0);

   /* NULL is ignored rather than crashing. */
   murmur_list_clamp(NULL, &scroll, 10);
   murmur_list_clamp(&selected, NULL, 10);
}

static void
test_session_request_handshake(void)
{
   begin("async request handshake");

   murmur_session_init();

   /* If this ever fails on a host the fallback path is being tested instead of
    * the threaded one, and the rest of this test means much less. */
   CHECK(murmur_session_threaded());

   CHECK(murmur_session_state() == MURMUR_AUTH_SIGNED_OUT);
   CHECK(!murmur_session_busy());

   murmur_job_result result;
   CHECK(!murmur_session_poll(&result));

   /* A request with nothing to send is refused before it reaches the worker. */
   CHECK(!murmur_session_begin_login("bsky.social", "", "app-pass"));
   CHECK(!murmur_session_begin_login("bsky.social", "someone.test", ""));

   /* A second request while one is in flight must be refused rather than
    * queued behind it or, worse, racing it onto the same wf_session. The test
    * holds the session lock across both calls: the worker needs it to take or
    * finish a job, so the first cannot complete in between. Without Wolfram a
    * job returns at once, so nothing on the network can hold it. */
   murmur_session_lock();
   CHECK(murmur_session_begin_login("bsky.social", "someone.test", "app-pass"));
   CHECK(murmur_session_busy());
   CHECK(!murmur_session_begin_login("bsky.social", "other.test", "pass"));
   murmur_session_unlock();

   bool completed = false;
   for (int i = 0; i < 500 && !completed; i++) {
      completed = murmur_session_poll(&result);
      if (!completed) {
         SDL_Delay(10);
      }
   }

   CHECK(completed);
   if (completed) {
      CHECK(result.kind == MURMUR_JOB_LOGIN);
      /* No Wolfram in a host build, so this is the expected outcome; what is
       * being checked is that a reason came back at all. */
      CHECK(!result.ok);
      CHECK(result.message[0] != '\0');
   }

   /* The result is delivered once and only once. */
   CHECK(!murmur_session_poll(&result));

   /* A failed sign-in must leave the user signed out, not in limbo. */
   CHECK(murmur_session_state() == MURMUR_AUTH_SIGNED_OUT);
   CHECK(!murmur_session_busy());

   murmur_session_shutdown();
}

static void
test_signin_validation(void)
{
   begin("sign-in refuses to submit an incomplete form");

   murmur_session_init();

   murmur_signin form;
   murmur_signin_init(&form);

   /* Focus starts on the identifier rather than the prefilled server field. */
   CHECK(form.focus == 1);
   CHECK(form.editing == -1);

   /* Submitting with nothing filled in must not fire a request; it should say
    * what is missing and move the focus there. */
   form.focus = MURMUR_SIGNIN_ROWS - 1;
   murmur_input confirm = tap(MURMUR_BTN_CONFIRM);
   CHECK(murmur_signin_update(&form, &confirm) == MURMUR_SIGNIN_STAY);
   CHECK(form.status[0] != '\0');
   CHECK(form.status_is_error);
   CHECK(form.focus == 1);

   /* Identifier but no password: this now selects browser OAuth. */
   snprintf(form.identifier, sizeof(form.identifier), "someone.bsky.social");
   form.focus = MURMUR_SIGNIN_ROWS - 1;
   CHECK(murmur_signin_update(&form, &confirm) == MURMUR_SIGNIN_SUBMIT);

   /* Supplying an app password still selects the legacy direct-login path. */
   snprintf(form.password, sizeof(form.password), "abcd-efgh-ijkl-mnop");
   form.focus = MURMUR_SIGNIN_ROWS - 1;
   CHECK(murmur_signin_update(&form, &confirm) == MURMUR_SIGNIN_SUBMIT);

   /* Signing out of the screen wipes the password rather than leaving it in
    * the app's allocation. */
   murmur_signin_clear_password(&form);
   CHECK(form.password[0] == '\0');

   murmur_session_shutdown();
}

static void
test_listnav(void)
{
   begin("list navigation shared by the scrolling screens");

   static murmur_listnav nav;
   murmur_listnav_init(&nav);
   CHECK(nav.selected == 0 && nav.scroll == 0 && nav.last_visible == -1);
   CHECK(!nav.hit_valid && nav.hit_count == 0);

   /* The D-pad moves one row and stops at both ends. */
   murmur_input in = tap(MURMUR_BTN_DOWN);
   CHECK(murmur_listnav_move(&nav, &in, 3) == -1);
   CHECK(nav.selected == 1);
   murmur_listnav_move(&nav, &in, 3);
   murmur_listnav_move(&nav, &in, 3);
   CHECK(nav.selected == 2);
   in = tap(MURMUR_BTN_UP);
   murmur_listnav_move(&nav, &in, 3);
   CHECK(nav.selected == 1);

   /* A shrunken list pulls the selection back in; an empty one is left alone. */
   nav.selected = 9;
   murmur_listnav_move(&nav, &in, 2);
   CHECK(nav.selected <= 1);
   nav.selected = 5;
   CHECK(murmur_listnav_move(&nav, &in, 0) == -1);
   CHECK(nav.selected == 5);
   CHECK(murmur_listnav_move(NULL, &in, 3) == -1);

   /* A frame's rows are recorded, and a tap on one selects it and reports it. */
   murmur_listnav_init(&nav);
   const SDL_Rect a = { 0, 0, 100, 40 };
   const SDL_Rect b = { 0, 50, 100, 40 };
   murmur_listnav_draw_begin(&nav, true);
   murmur_listnav_draw_add(&nav, true, &a, 4);
   murmur_listnav_draw_add(&nav, true, &b, 5);
   murmur_listnav_draw_end(&nav, true, 5);
   CHECK(nav.hit_valid && nav.hit_count == 2 && nav.last_visible == 5);
   touch_release_at(&in, 10, 60);
   CHECK(murmur_listnav_move(&nav, &in, 10) == 5);
   CHECK(nav.selected == 5);

   /* The TV frame never touches the hit rectangles. */
   murmur_listnav_draw_begin(&nav, false);
   murmur_listnav_draw_add(&nav, false, &a, 0);
   CHECK(nav.hit_count == 2);

   /* Following: back is exact, forward uses what the last frame fitted. */
   nav.selected = 8;
   nav.scroll = 4;
   nav.last_visible = 6;
   murmur_listnav_follow(&nav);
   CHECK(nav.scroll == 6);
   nav.selected = 2;
   murmur_listnav_follow(&nav);
   CHECK(nav.scroll == 2);
   nav.selected = 20;
   nav.last_visible = -1;
   nav.scroll = 3;
   murmur_listnav_follow(&nav);
   CHECK(nav.scroll == 3);   /* nothing fitted yet, so nothing to scroll by */

   /* An empty list publishes "nothing visible", and rewind goes to the top. */
   murmur_listnav_draw_empty(&nav, true);
   CHECK(nav.last_visible == -1);
   nav.selected = 7;
   nav.scroll = 3;
   murmur_listnav_rewind(&nav);
   CHECK(nav.selected == 0 && nav.scroll == 0 && nav.last_visible == -1);
}

/* --- Colibri --- */

#define CH_LEGACY "at://did:plc:owner/space/social.colibri.beta.community/abc"
#define CH_CANON  "at:space/did:plc:owner/social.colibri.beta.community/abc"

static void
test_colibri_spaces(void)
{
   begin("Colibri: listCommunities");
   murmur_space_list list;
   const char *json =
      "{\"communities\":["
      "{\"did\":\"did:plc:a\",\"name\":\"Alpha\",\"handle\":\"alpha.test\"},"
      "{\"name\":\"no did\"},"
      "{\"did\":\"did:plc:b\",\"name\":\"Beta\",\"managingApp\":\"colibri\"}],"
      "\"unavailable\":[{\"did\":\"did:plc:c\",\"name\":\"Gamma\"}]}";
   CHECK(murmur_colibri_parse_spaces(json, strlen(json), &list));
   CHECK(list.count == 3);
   CHECK_STR(list.items[0].name, "Alpha");
   CHECK_STR(list.items[0].handle, "alpha.test");
   CHECK_STR(list.items[1].did, "did:plc:b");
   CHECK(!list.items[1].unavailable);
   CHECK(list.items[2].unavailable);

   const char *empty = "{\"communities\":[]}";
   CHECK(murmur_colibri_parse_spaces(empty, strlen(empty), &list));
   CHECK(list.count == 0);
   CHECK(!murmur_colibri_parse_spaces("[1,2]", 5, &list));
   CHECK(!murmur_colibri_parse_spaces("not json", 8, &list));
}

static void
test_colibri_channels(void)
{
   begin("Colibri: listChannels");
   murmur_channel_list list;
   const char *json =
      "{\"channels\":["
      "{\"space\":\"" CH_LEGACY "\",\"name\":\"general\",\"type\":\"social.colibri.beta.channel.text\","
      "\"description\":\"Say hello\"},"
      "{\"space\":\"" CH_CANON "2\",\"name\":\"lounge\",\"type\":\"social.colibri.beta.channel.voice\"},"
      "{\"name\":\"no space\"}]}";
   CHECK(murmur_colibri_parse_channels(json, strlen(json), "did:plc:owner", &list));
   CHECK(list.count == 2);
   CHECK_STR(list.community, "did:plc:owner");
   /* The legacy form is canonicalised so Wolfram's space parser accepts it. */
   CHECK_STR(list.items[0].space, CH_CANON);
   CHECK_STR(list.items[0].topic, "Say hello");
   CHECK(list.items[0].text);
   CHECK(!list.items[1].text);
   CHECK_STR(list.items[0].category_rkey, "");
}

static void
test_colibri_categories(void)
{
   begin("Colibri: listCategories placement");
   /* Five channels: a, b, c, d, e (CH_CANON with a suffix). b names category
    * "talk" itself and nothing lists it; c is listed by two categories, so the
    * first claims it; d names a category that does not exist; e is listed in
    * the legacy form. */
   murmur_channel_list list;
   const char *channels =
      "{\"channels\":["
      "{\"space\":\"" CH_CANON "a\",\"name\":\"a\",\"type\":\"social.colibri.beta.channel.text\"},"
      "{\"space\":\"" CH_CANON "b\",\"name\":\"b\",\"type\":\"social.colibri.beta.channel.text\",\"category\":\"talk\"},"
      "{\"space\":\"" CH_CANON "c\",\"name\":\"c\",\"type\":\"social.colibri.beta.channel.text\"},"
      "{\"space\":\"" CH_CANON "d\",\"name\":\"d\",\"type\":\"social.colibri.beta.channel.text\",\"category\":\"gone\"},"
      "{\"space\":\"" CH_CANON "e\",\"name\":\"e\",\"type\":\"social.colibri.beta.channel.text\"}]}";
   CHECK(murmur_colibri_parse_channels(channels, strlen(channels), "did:plc:owner", &list));
   CHECK(list.count == 5);
   CHECK_STR(list.items[1].category_rkey, "talk");

   const char *cats =
      "{\"categories\":["
      "{\"rkey\":\"talk\",\"name\":\"Talk\",\"channels\":["
      "{\"space\":\"" CH_CANON "c\"},{\"space\":\"" CH_LEGACY "e\"},"
      "{\"space\":\"" CH_CANON "zzz\"}]},"
      "{\"rkey\":\"media\",\"name\":\"Media\",\"channels\":[{\"space\":\"" CH_CANON "c\"}]}]}";
   CHECK(murmur_colibri_apply_categories(cats, strlen(cats), &list));
   /* a and d (unknown category) first, then Talk: c, e as it lists them, then
    * b, which named it. Media is left empty: c went to Talk first. A listed
    * channel listChannels did not return (zzz) is not invented. */
   CHECK(list.count == 5);
   CHECK_STR(list.items[0].name, "a");
   CHECK_STR(list.items[0].category, "");
   CHECK_STR(list.items[1].name, "d");
   CHECK_STR(list.items[1].category, "");
   CHECK_STR(list.items[2].name, "c");
   CHECK_STR(list.items[2].category, "Talk");
   CHECK_STR(list.items[3].name, "e");
   CHECK_STR(list.items[3].category, "Talk");
   CHECK_STR(list.items[4].name, "b");
   CHECK_STR(list.items[4].category, "Talk");

   /* An unreadable response leaves the list alone. */
   CHECK(!murmur_colibri_apply_categories("{\"nope\":1}", 10, &list));
   CHECK_STR(list.items[2].name, "c");
   CHECK(list.count == 5);
}

static void
test_colibri_unread(void)
{
   begin("Colibri: listUnreadStatus marks");
   /* Three channels. a is unread with two mentions, written in the legacy
    * form the AppView may serve; b has nothing unread; c is not listed by
    * the status response at all. */
   murmur_channel_list list;
   const char *channels =
      "{\"channels\":["
      "{\"space\":\"" CH_CANON "a\",\"name\":\"a\",\"type\":\"social.colibri.beta.channel.text\"},"
      "{\"space\":\"" CH_CANON "b\",\"name\":\"b\",\"type\":\"social.colibri.beta.channel.text\"},"
      "{\"space\":\"" CH_CANON "c\",\"name\":\"c\",\"type\":\"social.colibri.beta.channel.text\"}]}";
   CHECK(murmur_colibri_parse_channels(channels, strlen(channels), "did:plc:owner", &list));
   CHECK(!list.items[0].unread && list.items[0].mentions == 0);

   const char *status =
      "{\"statuses\":["
      "{\"channel\":\"" CH_LEGACY "a\",\"hasUnread\":true,\"unreadMentions\":2},"
      "{\"channel\":\"" CH_CANON "b\",\"hasUnread\":false,\"unreadMentions\":0},"
      "{\"channel\":\"" CH_CANON "gone\",\"hasUnread\":true,\"unreadMentions\":5},"
      "{\"hasUnread\":true,\"unreadMentions\":1}]}";
   CHECK(murmur_colibri_apply_unread(status, strlen(status), &list));
   CHECK(list.items[0].unread && list.items[0].mentions == 2);
   CHECK(!list.items[1].unread && list.items[1].mentions == 0);
   CHECK(!list.items[2].unread && list.items[2].mentions == 0);

   /* A later response that no longer lists a clears its marker. */
   const char *empty = "{\"statuses\":[]}";
   CHECK(murmur_colibri_apply_unread(empty, strlen(empty), &list));
   CHECK(!list.items[0].unread && list.items[0].mentions == 0);

   /* An unreadable response leaves the markers as they were. */
   CHECK(murmur_colibri_apply_unread(status, strlen(status), &list));
   CHECK(!murmur_colibri_apply_unread("{\"nope\":1}", 10, &list));
   CHECK(list.items[0].unread && list.items[0].mentions == 2);
}

static void
test_colibri_keep_unread(void)
{
   begin("Colibri: unread markers survive a failed read");
   /* The last-known list is in another order, has a channel that has since
    * gone and lacks one that is new. */
   murmur_channel_list last;
   const char *before =
      "{\"channels\":["
      "{\"space\":\"" CH_CANON "gone\",\"name\":\"gone\"},"
      "{\"space\":\"" CH_CANON "b\",\"name\":\"b\"},"
      "{\"space\":\"" CH_CANON "a\",\"name\":\"a\"}]}";
   CHECK(murmur_colibri_parse_channels(before, strlen(before), "did:plc:owner", &last));
   const char *status =
      "{\"statuses\":["
      "{\"channel\":\"" CH_CANON "gone\",\"hasUnread\":true,\"unreadMentions\":7},"
      "{\"channel\":\"" CH_CANON "a\",\"hasUnread\":true,\"unreadMentions\":3},"
      "{\"channel\":\"" CH_CANON "b\",\"hasUnread\":true,\"unreadMentions\":0}]}";
   CHECK(murmur_colibri_apply_unread(status, strlen(status), &last));

   murmur_channel_list fresh;
   const char *after =
      "{\"channels\":["
      "{\"space\":\"" CH_CANON "a\",\"name\":\"a\"},"
      "{\"space\":\"" CH_CANON "b\",\"name\":\"b\"},"
      "{\"space\":\"" CH_CANON "new\",\"name\":\"new\"}]}";
   CHECK(murmur_colibri_parse_channels(after, strlen(after), "did:plc:owner", &fresh));
   murmur_colibri_keep_unread(&fresh, &last);
   CHECK(fresh.items[0].unread && fresh.items[0].mentions == 3);
   CHECK(fresh.items[1].unread && fresh.items[1].mentions == 0);
   CHECK(!fresh.items[2].unread && fresh.items[2].mentions == 0);

   /* An unreadable reply keeps them; a readable one has the last word. */
   CHECK(!murmur_colibri_apply_unread("{\"nope\":1}", 10, &fresh));
   CHECK(fresh.items[0].unread && fresh.items[0].mentions == 3);
   const char *empty = "{\"statuses\":[]}";
   CHECK(murmur_colibri_apply_unread(empty, strlen(empty), &fresh));
   CHECK(!fresh.items[0].unread && fresh.items[0].mentions == 0);
   CHECK(!fresh.items[1].unread);
}

static void
test_colibri_read_cursors(void)
{
   begin("Colibri: read cursors");
   static murmur_message msg;
   memset(&msg, 0, sizeof msg);
   CHECK_STR(murmur_colibri_message_placement(&msg), "");
   snprintf(msg.rkey, sizeof msg.rkey, "3kaaaaaaaaaaa");
   CHECK_STR(murmur_colibri_message_placement(&msg), "3kaaaaaaaaaaa");
   snprintf(msg.placement, sizeof msg.placement, "3kbbbbbbbbbbb");
   CHECK_STR(murmur_colibri_message_placement(&msg), "3kbbbbbbbbbbb");
   snprintf(msg.placement, sizeof msg.placement, "-");
   CHECK_STR(murmur_colibri_message_placement(&msg), "");

   static murmur_message_list parsed;
   const char *served =
      "{\"messages\":[{\"uri\":\"u\",\"rkey\":\"3kaaaaaaaaaaa\",\"placement\":\"3kbbbbbbbbbbb\","
      "\"createdAt\":\"2026-12-03T10:00:00.000Z\",\"author\":{\"did\":\"did:plc:x\"}}]}";
   CHECK(murmur_colibri_parse_messages(served, strlen(served), CH_CANON "a", 0, &parsed));
   CHECK(parsed.count == 1);
   CHECK_STR(parsed.items[0].placement, "3kbbbbbbbbbbb");

   char *body = murmur_colibri_read_body(CH_LEGACY "general", "3kbbbbbbbbbbb");
   CHECK(body != NULL);
   cJSON *root = body ? cJSON_Parse(body) : NULL;
   const cJSON *one = cJSON_GetArrayItem(cJSON_GetObjectItem(root, "cursors"), 0);
   CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(root, "cursors")) == 1);
   if (one) {
      CHECK_STR(cJSON_GetObjectItem(root, "community")->valuestring, "did:plc:owner");
      CHECK_STR(cJSON_GetObjectItem(one, "channel")->valuestring, "abcgeneral");
      CHECK_STR(cJSON_GetObjectItem(one, "cursor")->valuestring, "3kbbbbbbbbbbb");
   }
   cJSON_Delete(root);
   cJSON_free(body);
   CHECK(!murmur_colibri_read_body(CH_CANON "general", "r2"));
   CHECK(!murmur_colibri_read_body("nonsense", "3kbbbbbbbbbbb"));

   static murmur_channel_list list;
   murmur_channel_list_reset(&list);
   list.count = 2;
   snprintf(list.items[0].space, sizeof list.items[0].space, CH_CANON "a");
   snprintf(list.items[1].space, sizeof list.items[1].space, CH_CANON "b");
   list.items[0].unread = list.items[1].unread = true;
   list.items[0].mentions = 3;
   const char *res = "{\"statuses\":[{\"channel\":\"" CH_LEGACY
                     "a\",\"hasUnread\":false,\"unreadMentions\":0}]}";
   CHECK(murmur_colibri_apply_read(res, strlen(res), CH_CANON "a", &list));
   CHECK(!list.items[0].unread && list.items[0].mentions == 0);
   CHECK(list.items[1].unread);
   CHECK(!murmur_colibri_apply_read(res, strlen(res), CH_CANON "b", &list));
   CHECK(list.items[1].unread);
}

/* Frames 16 ms apart from `from` to `to`; true if a write fell due. */
static bool
look(murmur_readmark *mark, const char *channel, const char *cursor, uint32_t from, uint32_t to)
{
   bool due = false;
   for (uint32_t t = from; t <= to; t += 16) {
      due = murmur_readmark_see(mark, channel, cursor, t) || due;
   }
   return due;
}

static void
test_readmark(void)
{
   begin("Read marks: only after viewing");
   static murmur_readmark mark;
   murmur_readmark_reset(&mark);

   /* Opening a channel, or glancing at it, writes nothing. */
   CHECK(!murmur_readmark_see(&mark, "a", "3kb", 1000));
   CHECK(!look(&mark, "a", "3kb", 1016, 2900));
   /* Held for the dwell it is due, until it is handed on. */
   CHECK(look(&mark, "a", "3kb", 2916, 3100));
   CHECK(murmur_readmark_see(&mark, "a", "3kb", 3110));
   murmur_readmark_sent(&mark);
   CHECK(!look(&mark, "a", "3kb", 3120, 9000));
   /* Scrolling back never writes an older cursor. */
   CHECK(!look(&mark, "a", "3ka", 9016, 14000));
   /* A newer message waits its own turn. */
   CHECK(!look(&mark, "a", "3kc", 14016, 15900));
   CHECK(look(&mark, "a", "3kc", 15916, 16100));
   murmur_readmark_sent(&mark);
   /* Looking away, or a gap in the frames, starts the wait again. */
   CHECK(!look(&mark, "a", "3kd", 17000, 18500));
   CHECK(!murmur_readmark_see(&mark, "a", "", 18516));
   CHECK(!look(&mark, "a", "3kd", 18532, 20400));
   CHECK(!murmur_readmark_see(&mark, "a", "3kd", 60000));
   CHECK(!look(&mark, "a", "3kd", 60016, 61900));
   CHECK(look(&mark, "a", "3kd", 61916, 62100));
   /* Another channel starts afresh. */
   CHECK(!murmur_readmark_see(&mark, "b", "3ka", 62116));
   CHECK(look(&mark, "b", "3ka", 62132, 64200));
}

static void
test_readqueue(void)
{
   begin("Read cursors: waiting and retrying");
   static murmur_readqueue q;
   static murmur_read_item item;
   uint32_t ms = 1;
   murmur_readqueue_reset(&q);
   CHECK(!murmur_readqueue_wait(&q, 0, &ms));

   /* Newest per channel; an older one does not replace it. */
   CHECK(murmur_readqueue_put(&q, "a", "3kc"));
   CHECK(murmur_readqueue_put(&q, "a", "3kb"));
   CHECK(murmur_readqueue_put(&q, "b", "3ka"));
   CHECK(murmur_readqueue_wait(&q, 100, &ms) && ms == 0);
   CHECK(murmur_readqueue_take(&q, 100, &item));
   CHECK_STR(item.channel, "a");
   CHECK_STR(item.cursor, "3kc");

   /* A failure waits, longer each time, then is given up. */
   murmur_readqueue_failed(&q, &item, 100);
   CHECK(murmur_readqueue_take(&q, 100, &item));
   CHECK_STR(item.channel, "b");
   CHECK(!murmur_readqueue_take(&q, 100, &item));
   CHECK(murmur_readqueue_wait(&q, 100, &ms) && ms == MURMUR_READQUEUE_RETRY_MS);
   CHECK(murmur_readqueue_take(&q, 100 + MURMUR_READQUEUE_RETRY_MS, &item));
   murmur_readqueue_failed(&q, &item, 0);
   CHECK(murmur_readqueue_wait(&q, 0, &ms) && ms == 2 * MURMUR_READQUEUE_RETRY_MS);
   CHECK(murmur_readqueue_take(&q, 60000, &item));
   murmur_readqueue_failed(&q, &item, 60000);
   CHECK(murmur_readqueue_take(&q, 120000, &item));
   murmur_readqueue_failed(&q, &item, 120000);
   CHECK(!murmur_readqueue_wait(&q, 120000, &ms));

   /* A newer cursor queued during a write wins over the failed one. */
   CHECK(murmur_readqueue_put(&q, "a", "3kc"));
   CHECK(murmur_readqueue_take(&q, 0, &item));
   CHECK(murmur_readqueue_put(&q, "a", "3kd"));
   murmur_readqueue_failed(&q, &item, 0);
   CHECK(murmur_readqueue_take(&q, 0, &item));
   CHECK_STR(item.cursor, "3kd");
   CHECK(!murmur_readqueue_take(&q, 60000, &item));

   /* An older one queued during the write does not win over it. */
   CHECK(murmur_readqueue_put(&q, "a", "3kf"));
   CHECK(murmur_readqueue_take(&q, 0, &item));
   CHECK(murmur_readqueue_put(&q, "a", "3ke"));
   murmur_readqueue_failed(&q, &item, 0);
   CHECK(murmur_readqueue_take(&q, MURMUR_READQUEUE_RETRY_MS, &item));
   CHECK_STR(item.cursor, "3kf");
   CHECK(!murmur_readqueue_take(&q, 60000, &item));

   /* Full: another channel is refused. */
   char name[8];
   for (int i = 0; i < MURMUR_READQUEUE_SLOTS; i++) {
      snprintf(name, sizeof name, "c%d", i);
      CHECK(murmur_readqueue_put(&q, name, "3kb"));
   }
   CHECK(!murmur_readqueue_put(&q, "z", "3kb"));
   CHECK(murmur_readqueue_put(&q, "c0", "3kc"));
}

static void
test_colibri_messages(void)
{
   begin("Colibri: listMessages");
   static murmur_message_list list;
   /* Served newest first. */
   const char *json =
      "{\"messages\":["
      "{\"uri\":\"u2\",\"rkey\":\"r2\",\"createdAt\":\"2026-12-03T10:00:00.000Z\",\"text\":\"second\","
      "\"author\":{\"did\":\"did:plc:x\",\"handle\":\"x.test\",\"displayName\":\"Ex\"},"
      "\"updatedAt\":\"2026-12-03T10:01:00.000Z\","
      "\"attachments\":[{\"url\":\"https://a.test/f\",\"mimeType\":\"text/plain\"}]},"
      "{\"uri\":\"u0\",\"createdAt\":\"2026-12-03T09:00:00.000Z\",\"text\":\"no author\"},"
      "{\"uri\":\"u1\",\"createdAt\":\"2026-12-03T09:00:00.000Z\",\"text\":\"first\","
      "\"author\":{\"did\":\"did:plc:y\"}}]}";
   CHECK(murmur_colibri_parse_messages(json, strlen(json), CH_LEGACY, 1796292000, &list));
   CHECK(list.count == 2);
   CHECK_STR(list.channel, CH_CANON);
   /* Held oldest first, so the newest sits at the bottom of the screen. */
   CHECK_STR(list.items[0].text, "first");
   CHECK_STR(list.items[1].text, "second");
   CHECK_STR(list.items[1].author_name, "Ex");
   CHECK_STR(list.items[1].author_handle, "x.test");
   CHECK(list.items[1].edited);
   CHECK(list.items[1].has_extra);
   CHECK(!list.items[0].has_extra);
   CHECK(list.items[0].age[0] != '\0');
   CHECK(murmur_message_list_same_channel(&list, CH_CANON));
   CHECK(!murmur_message_list_same_channel(&list, CH_CANON "x"));
}

#define MEDIA_URL(cid, variant) \
   "https://api.colibri.test/xrpc/social.colibri.beta.blob.get?did=did%3Aplc%3Aa&cid=" cid \
   "&space=at%3Aspace%2Fx" variant "&viewer=did%3Aplc%3Ame&exp=1796300100&sig=abc"

/* Which failed sends are retried on the other host. The PDS's stock answer to a
 * space write is InvalidRequest with a "No service configured" message (#36). */
static void
test_colibri_send_retry(void)
{
   begin("Colibri: send retry");
   const char *unserved = "No service configured for com.atproto.space.createRecord";
   CHECK(murmur_colibri_send_retry("InvalidRequest", unserved, 400));
   CHECK(!murmur_colibri_send_retry("InvalidRequest", "Record is too long.", 400));
   CHECK(!murmur_colibri_send_retry("InvalidRequest", NULL, 400));
   CHECK(!murmur_colibri_send_retry("InvalidRequest", "No service configured for app.x", 400));

   CHECK(murmur_colibri_send_retry("RepoNotHosted", NULL, 400));
   CHECK(murmur_colibri_send_retry("MethodNotImplemented", NULL, 400));
   CHECK(murmur_colibri_send_retry("SpacesUnsupported", NULL, 400));
   CHECK(murmur_colibri_send_retry(NULL, NULL, 501));
   CHECK(!murmur_colibri_send_retry("", NULL, 500));
   CHECK(!murmur_colibri_send_retry(NULL, NULL, 0));
}

static void
test_colibri_media(void)
{
   begin("Colibri: media");
   CHECK(murmur_colibri_media_kind("image/webp") == MURMUR_MEDIA_IMAGE);
   CHECK(murmur_colibri_media_kind("IMAGE/GIF") == MURMUR_MEDIA_GIF);
   CHECK(murmur_colibri_media_kind("video/mp4") == MURMUR_MEDIA_VIDEO);
   CHECK(murmur_colibri_media_kind("audio/ogg") == MURMUR_MEDIA_AUDIO);
   CHECK(murmur_colibri_media_kind("application/pdf") == MURMUR_MEDIA_FILE);
   CHECK(murmur_colibri_media_kind(NULL) == MURMUR_MEDIA_FILE);

   char out[MURMUR_MEDIA_URL_MAX];
   CHECK(murmur_colibri_media_key(MEDIA_URL("bafyA", ""), out, sizeof out));
   CHECK_STR(out, "did%3Aplc%3Aa bafyA");
   /* Re-signed later, the same blob is the same key. */
   char again[MURMUR_MEDIA_KEY_MAX];
   CHECK(murmur_colibri_media_key(MEDIA_URL("bafyA", "&variant=timeline"), again, sizeof again));
   CHECK_STR(again, out);
   CHECK(!murmur_colibri_media_key("https://x.test/a.png", out, sizeof out));
   CHECK(!murmur_colibri_media_key(MEDIA_URL("bafyA", ""), out, 8));

   CHECK(murmur_colibri_media_variant(MEDIA_URL("c", "&variant=timeline"), "thumbnail", out,
                                      sizeof out));
   CHECK_STR(out, MEDIA_URL("c", "&variant=thumbnail"));
   CHECK(murmur_colibri_media_variant("https://x.test/b?did=d&cid=c#f", "thumbnail", out,
                                      sizeof out));
   CHECK_STR(out, "https://x.test/b?did=d&cid=c&variant=thumbnail#f");
   CHECK(!murmur_colibri_media_variant("https://x.test/b", "thumbnail", out, sizeof out));
   CHECK(!murmur_colibri_media_variant(MEDIA_URL("c", ""), "thumbnail", out, 16));

   CHECK(murmur_colibri_media_expiry(MEDIA_URL("c", "")) == 1796300100);
   CHECK(murmur_colibri_media_expiry("https://x.test/b?exp=12x") == 0);
   CHECK(murmur_colibri_media_expiry("https://x.test/b") == 0);

   static murmur_message_list list;
   const char *json =
      "{\"messages\":["
      "{\"uri\":\"u3\",\"createdAt\":\"2026-12-03T10:00:00.000Z\",\"text\":\"\","
      "\"author\":{\"did\":\"did:plc:x\"},"
      "\"forward\":{\"sourceName\":\"general\",\"text\":\"copied\",\"createdAt\":\"2026-12-02T10:00:00.000Z\","
      "\"attachments\":[{\"url\":\"" MEDIA_URL("f1", "") "\",\"mimeType\":\"image/png\"}],"
      "\"embeds\":[{\"uri\":\"https://fwd.test/x\",\"title\":\"From the forward\"}]}},"
      "{\"uri\":\"u2\",\"createdAt\":\"2026-12-03T09:00:00.000Z\",\"text\":\"look\","
      "\"author\":{\"did\":\"did:plc:x\"},"
      "\"suppressedEmbeds\":[\"https://hidden.test/\"],"
      "\"embeds\":[{\"uri\":\"https://hidden.test/\",\"title\":\"Hidden\"},"
      "{\"uri\":\"https://news.test/a?b\",\"title\":\"News\",\"description\":\"About it\","
      "\"image\":{\"url\":\"https://api.colibri.test/img?u=1&sig=s\",\"width\":1200,\"height\":630}}],"
      "\"attachments\":["
      "{\"url\":\"" MEDIA_URL("a1", "") "\",\"previewUrl\":\"" MEDIA_URL("a1", "&variant=timeline") "\","
      "\"mimeType\":\"image/jpeg\",\"name\":\"cat.jpg\",\"size\":2048,\"width\":800,\"height\":600,"
      "\"alt\":\"A cat\",\"spoiler\":true},"
      "{\"mimeType\":\"image/png\"},"
      "{\"url\":\"" MEDIA_URL("a2", "") "\",\"mimeType\":\"video/mp4\",\"width\":0,\"height\":5},"
      "{\"url\":\"" MEDIA_URL("a3", "") "\",\"mimeType\":\"image/gif\"},"
      "{\"url\":\"" MEDIA_URL("a4", "") "\",\"mimeType\":\"audio/ogg\"},"
      "{\"url\":\"" MEDIA_URL("a5", "") "\",\"mimeType\":\"application/pdf\",\"name\":\"spec.pdf\"}]},"
      "{\"uri\":\"u1\",\"createdAt\":\"2026-12-03T08:00:00.000Z\",\"text\":\"plain\","
      "\"author\":{\"did\":\"did:plc:x\"},\"embeds\":[{\"uri\":\"https://all.test/\"}],"
      "\"labels\":[{\"val\":\"embeds-suppressed\"}]}]}";
   CHECK(murmur_colibri_parse_messages(json, strlen(json), CH_CANON, 1796292000, &list));
   CHECK(list.count == 3);

   const murmur_message *plain = &list.items[0];
   CHECK(!plain->has_embed); /* an unscoped embeds-suppressed label withholds every preview */
   CHECK(!plain->has_extra);

   const murmur_message *m = &list.items[1];
   /* One without a url is skipped; five kept would be one over the cap. */
   CHECK(m->attachment_total == 5);
   CHECK(m->attachment_count == MURMUR_ATTACHMENTS_MAX);
   const murmur_attachment *a = &m->attachments[0];
   CHECK(a->kind == MURMUR_MEDIA_IMAGE);
   CHECK_STR(a->url, MEDIA_URL("a1", ""));
   CHECK_STR(a->preview, MEDIA_URL("a1", "&variant=timeline"));
   CHECK_STR(a->key, "did%3Aplc%3Aa a1");
   CHECK_STR(a->name, "cat.jpg");
   CHECK_STR(a->mime, "image/jpeg");
   CHECK(a->size == 2048 && a->width == 800 && a->height == 600);
   CHECK(a->spoiler);
   CHECK_STR(a->alt, "A cat");
   /* Half a size is no size. */
   CHECK(m->attachments[1].kind == MURMUR_MEDIA_VIDEO);
   CHECK(m->attachments[1].width == 0 && m->attachments[1].height == 0);
   CHECK(m->attachments[1].preview[0] == '\0');
   CHECK(m->attachments[2].kind == MURMUR_MEDIA_GIF);
   CHECK(m->attachments[3].kind == MURMUR_MEDIA_AUDIO);
   /* The author's suppressed link is passed over for the next. */
   CHECK(m->has_embed);
   CHECK_STR(m->embed.uri, "https://news.test/a?b");
   CHECK_STR(m->embed.title, "News");
   CHECK_STR(m->embed.site, "news.test");
   CHECK_STR(m->embed.description, "About it");
   CHECK_STR(m->embed.image, "https://api.colibri.test/img?u=1&sig=s");
   CHECK(m->embed.image_width == 1200 && m->embed.image_height == 630);
   CHECK(m->has_extra);

   const murmur_message *f = &list.items[2];
   CHECK(f->forwarded);
   CHECK_STR(f->forward_source, "general");
   CHECK_STR(f->forward_text, "copied");
   CHECK(f->attachment_count == 1);
   CHECK_STR(f->attachments[0].key, "did%3Aplc%3Aa f1");
   CHECK(f->has_embed);
   CHECK_STR(f->embed.title, "From the forward");
}

static void
test_media_drawing_helpers(void)
{
   begin("media: fit and sources");
   int w = 0, h = 0;
   murmur_image_contain_fit(400, 300, 800, 600, &w, &h);
   CHECK(w == 400 && h == 300);
   murmur_image_contain_fit(400, 300, 1000, 1000, &w, &h);
   CHECK(w == 300 && h == 300);
   murmur_image_contain_fit(400, 300, 4000, 10, &w, &h);
   CHECK(w == 400 && h == 1);
   murmur_image_contain_fit(400, 300, 0, 10, &w, &h);
   CHECK(w == 0 && h == 0);

   SDL_Rect crop;
   murmur_image_cover_crop(300, 200, 1200, 1200, &crop); /* square into 3:2 */
   CHECK(crop.x == 0 && crop.w == 1200 && crop.h == 800 && crop.y == 200);
   murmur_image_cover_crop(200, 200, 1600, 900, &crop);  /* wide into square */
   CHECK(crop.y == 0 && crop.h == 900 && crop.w == 900 && crop.x == 350);
   murmur_image_cover_crop(300, 200, 600, 400, &crop);   /* same ratio: all of it */
   CHECK(crop.x == 0 && crop.y == 0 && crop.w == 600 && crop.h == 400);
   murmur_image_cover_crop(0, 200, 600, 400, &crop);
   CHECK(crop.w == 0 && crop.h == 0);

   murmur_attachment a;
   memset(&a, 0, sizeof a);
   char key[MURMUR_IMAGECACHE_URL_MAX], url[MURMUR_IMAGECACHE_URL_MAX];
   /* From the SD cache: no link yet, nothing to fetch. */
   snprintf(a.key, sizeof a.key, "did%%3Aplc%%3Aa a1");
   CHECK(!murmur_media_source(&a, "thumbnail", key, sizeof key, url, sizeof url));

   a.kind = MURMUR_MEDIA_IMAGE;
   snprintf(a.url, sizeof a.url, "%s", MEDIA_URL("a1", ""));
   snprintf(a.preview, sizeof a.preview, "%s", MEDIA_URL("a1", "&variant=timeline"));
   CHECK(murmur_media_source(&a, "thumbnail", key, sizeof key, url, sizeof url));
   CHECK_STR(url, MEDIA_URL("a1", "&variant=thumbnail"));
   CHECK_STR(key, "did%3Aplc%3Aa a1 thumbnail");
   CHECK(murmur_media_source(&a, "timeline", key, sizeof key, url, sizeof url));
   CHECK_STR(key, "did%3Aplc%3Aa a1 timeline");

   /* Not resizable: fetched as served, never with a variant. */
   a.preview[0] = '\0';
   CHECK(murmur_media_source(&a, "thumbnail", key, sizeof key, url, sizeof url));
   CHECK_STR(url, MEDIA_URL("a1", ""));
   CHECK_STR(key, "did%3Aplc%3Aa a1 as-served");

   static murmur_message msg;
   memset(&msg, 0, sizeof msg);
   msg.attachment_count = 3;
   msg.attachments[0] = a;
   msg.attachments[1] = a;
   msg.attachments[1].kind = MURMUR_MEDIA_FILE;
   msg.attachments[2] = a;
   msg.attachments[2].kind = MURMUR_MEDIA_GIF;
   CHECK(murmur_imageview_count(&msg) == 2);
   static murmur_imageview view;
   murmur_imageview_open(&view, &msg);
   CHECK(view.open && view.image_count == 2);
   CHECK(view.images[1].kind == MURMUR_MEDIA_GIF);
   murmur_imageview_close(&view);
   CHECK(!view.open);
   msg.attachments[0].url[0] = msg.attachments[2].url[0] = '\0';
   CHECK(murmur_imageview_count(&msg) == 0);
   murmur_imageview_open(&view, &msg);
   CHECK(!view.open);
}

static void
test_colibri_grouping(void)
{
   begin("colibri message grouping");
   /* 2026-12-03 12:00:00 UTC */
   const int64_t noon = INT64_C(1796299200);
   murmur_message a, b;
   memset(&a, 0, sizeof a);
   memset(&b, 0, sizeof b);
   snprintf(a.author_did, sizeof a.author_did, "did:plc:kes");
   snprintf(b.author_did, sizeof b.author_did, "did:plc:kes");

   a.created = noon;
   b.created = noon + 4 * 60 + 59;
   CHECK(murmur_colibri_message_joins(&a, &b));
   /* The window is exclusive, as Colibri's `>= windowMs` breaks the group. */
   b.created = noon + 5 * 60;
   CHECK(!murmur_colibri_message_joins(&a, &b));
   b.created = noon + 60;
   snprintf(b.author_did, sizeof b.author_did, "did:plc:wren");
   CHECK(!murmur_colibri_message_joins(&a, &b));
   snprintf(b.author_did, sizeof b.author_did, "did:plc:kes");

   /* Two minutes apart across midnight is two days, not one group. */
   const int64_t midnight = INT64_C(1796342400); /* 2026-12-04 00:00:00 UTC */
   a.created = midnight - 60;
   b.created = midnight + 60;
   CHECK(!murmur_colibri_message_joins(&a, &b));
   CHECK(murmur_colibri_new_day(&a, &b));

   /* An unknown time never joins and never starts a day. */
   a.created = 0;
   b.created = noon;
   CHECK(!murmur_colibri_message_joins(&a, &b));
   CHECK(!murmur_colibri_new_day(&a, &b));
   CHECK(!murmur_colibri_message_joins(NULL, &b));

   a.created = noon;
   b.created = noon + 3600;
   CHECK(!murmur_colibri_new_day(&a, &b));

   char label[32];
   murmur_colibri_day_label(noon - 3600, noon, label, sizeof label);
   CHECK_STR(label, "Today");
   murmur_colibri_day_label(noon - 86400, noon, label, sizeof label);
   CHECK_STR(label, "Yesterday");
   murmur_colibri_day_label(noon - 2 * 86400, noon, label, sizeof label);
   CHECK_STR(label, "1 December 2026");
   murmur_colibri_day_label(INT64_C(951782400), noon, label, sizeof label);
   CHECK_STR(label, "29 February 2000");
   murmur_colibri_day_label(0, noon, label, sizeof label);
   CHECK_STR(label, "");
}

static void
test_colibri_send_body(void)
{
   begin("Colibri: message bodies");
   CHECK(murmur_colibri_text_valid("hi"));
   CHECK(!murmur_colibri_text_valid(""));
   CHECK(!murmur_colibri_text_valid(" \n\t"));
   CHECK(!murmur_colibri_text_valid(NULL));
   char big[MURMUR_MESSAGE_TEXT_MAX + 1];
   memset(big, 'a', sizeof big - 1);
   big[sizeof big - 1] = '\0';
   CHECK(!murmur_colibri_text_valid(big));
   big[MURMUR_MESSAGE_TEXT_MAX - 1] = '\0';
   CHECK(murmur_colibri_text_valid(big));

   const char *when = "2026-12-03T10:00:00.000Z";
   char *body = murmur_colibri_send_body(true, CH_CANON, "did:plc:me", "3kabc", "hello", when);
   CHECK(body != NULL);
   cJSON *root = body ? cJSON_Parse(body) : NULL;
   CHECK(root != NULL);
   if (root) {
      CHECK_STR(cJSON_GetObjectItem(root, "space")->valuestring, CH_CANON);
      CHECK_STR(cJSON_GetObjectItem(root, "repo")->valuestring, "did:plc:me");
      CHECK_STR(cJSON_GetObjectItem(root, "rkey")->valuestring, "3kabc");
      CHECK_STR(cJSON_GetObjectItem(root, "collection")->valuestring, "social.colibri.beta.message");
      const cJSON *rec = cJSON_GetObjectItem(root, "record");
      CHECK_STR(cJSON_GetObjectItem(rec, "$type")->valuestring, "social.colibri.beta.message");
      CHECK_STR(cJSON_GetObjectItem(rec, "text")->valuestring, "hello");
      CHECK_STR(cJSON_GetObjectItem(rec, "createdAt")->valuestring, when);
      cJSON_Delete(root);
   }
   free(body);

   body = murmur_colibri_send_body(false, CH_CANON, NULL, "3kabc", "hello", when);
   root = body ? cJSON_Parse(body) : NULL;
   CHECK(root != NULL);
   if (root) {
      CHECK(cJSON_GetObjectItem(root, "repo") == NULL);
      const cJSON *w = cJSON_GetArrayItem(cJSON_GetObjectItem(root, "writes"), 0);
      CHECK_STR(cJSON_GetObjectItem(w, "$type")->valuestring,
                "social.colibri.beta.polyfill.applyWrites#create");
      CHECK_STR(cJSON_GetObjectItem(w, "rkey")->valuestring, "3kabc");
      CHECK_STR(cJSON_GetObjectItem(cJSON_GetObjectItem(w, "value"), "text")->valuestring, "hello");
      cJSON_Delete(root);
   }
   free(body);

   /* A PDS write names its repo; refusing beats a body the server rejects. */
   CHECK(murmur_colibri_send_body(true, CH_CANON, "", "3kabc", "hello", when) == NULL);
   CHECK(murmur_colibri_send_body(false, CH_CANON, NULL, "", "hello", when) == NULL);
   CHECK(murmur_colibri_send_body(false, CH_CANON, NULL, "3kabc", "  ", when) == NULL);
}

static void
test_colibri_cache(void)
{
   begin("Colibri: SD card cache");
   murmur_colibri_cache_clear();

   murmur_space_list spaces, spaces_in;
   murmur_space_list_reset(&spaces);
   spaces.count = 1;
   snprintf(spaces.items[0].did, sizeof spaces.items[0].did, "did:plc:a");
   snprintf(spaces.items[0].name, sizeof spaces.items[0].name, "Alpha");
   CHECK(murmur_colibri_cache_save_spaces("did:plc:me", &spaces));
   CHECK(murmur_colibri_cache_load_spaces("did:plc:me", &spaces_in));
   CHECK(spaces_in.count == 1);
   CHECK_STR(spaces_in.items[0].name, "Alpha");
   /* Another account's cache is a miss, never someone else's Spaces. */
   CHECK(!murmur_colibri_cache_load_spaces("did:plc:other", &spaces_in));

   murmur_channel_list ch, ch_in;
   murmur_channel_list_reset(&ch);
   snprintf(ch.community, sizeof ch.community, "did:plc:a");
   ch.count = 1;
   snprintf(ch.items[0].space, sizeof ch.items[0].space, CH_CANON);
   snprintf(ch.items[0].name, sizeof ch.items[0].name, "general");
   ch.items[0].text = true;
   ch.items[0].unread = true;
   ch.items[0].mentions = 4;
   snprintf(ch.items[0].category, sizeof ch.items[0].category, "Talk");
   snprintf(ch.items[0].category_rkey, sizeof ch.items[0].category_rkey, "talk");
   CHECK(murmur_colibri_cache_save_channels("did:plc:me", &ch));
   CHECK(murmur_colibri_cache_load_channels("did:plc:me", "did:plc:a", &ch_in));
   CHECK(ch_in.count == 1 && ch_in.items[0].text);
   CHECK(ch_in.items[0].unread && ch_in.items[0].mentions == 4);
   CHECK_STR(ch_in.items[0].space, CH_CANON);
   CHECK_STR(ch_in.items[0].category, "Talk");
   CHECK_STR(ch_in.items[0].category_rkey, "talk");
   CHECK(!murmur_colibri_cache_load_channels("did:plc:me", "did:plc:b", &ch_in));

   static murmur_message_list msgs, msgs_in;
   const char *json =
      "{\"messages\":[{\"uri\":\"u1\",\"createdAt\":\"2026-12-03T09:00:00.000Z\",\"text\":\"hi\","
      "\"author\":{\"did\":\"did:plc:y\",\"handle\":\"y.test\"}}]}";
   CHECK(murmur_colibri_parse_messages(json, strlen(json), CH_CANON, 1796292000, &msgs));
   CHECK(murmur_colibri_cache_save_messages("did:plc:me", &msgs));
   CHECK(murmur_colibri_cache_load_messages("did:plc:me", CH_CANON, 1796295600, &msgs_in));
   CHECK(msgs_in.count == 1);
   CHECK_STR(msgs_in.items[0].text, "hi");
   CHECK_STR(msgs_in.items[0].author_handle, "y.test");
   CHECK(msgs_in.items[0].age[0] != '\0');

   /* The placement survives the cache; a file without one gives no cursor. */
   snprintf(msgs.items[0].placement, sizeof msgs.items[0].placement, "3kbbbbbbbbbbb");
   CHECK(murmur_colibri_cache_save_messages("did:plc:me", &msgs));
   CHECK(murmur_colibri_cache_load_messages("did:plc:me", CH_CANON, 1796295600, &msgs_in));
   CHECK_STR(murmur_colibri_message_placement(&msgs_in.items[0]), "3kbbbbbbbbbbb");
   char old_path[512];
   snprintf(old_path, sizeof old_path, "%s/colibri-msg-%08x.json", murmur_data_root(),
            (unsigned) murmur_colibri_cache_hash(CH_CANON));
   FILE *old_file = fopen(old_path, "wb");
   CHECK(old_file != NULL);
   if (old_file) {
      fprintf(old_file, "{\"v\":%d,\"account\":\"did:plc:me\",\"key\":\"%s\",\"messages\":"
                        "[{\"uri\":\"u\",\"rkey\":\"3kaaaaaaaaaaa\"}]}",
              MURMUR_COLIBRI_CACHE_VERSION, CH_CANON);
      fclose(old_file);
      CHECK(murmur_colibri_cache_load_messages("did:plc:me", CH_CANON, 0, &msgs_in));
      CHECK_STR(murmur_colibri_message_placement(&msgs_in.items[0]), "");
   }

   /* Media is cached without its signed links, which expire within the hour. */
   const char *media =
      "{\"messages\":[{\"uri\":\"u1\",\"createdAt\":\"2026-12-03T09:00:00.000Z\",\"text\":\"\","
      "\"author\":{\"did\":\"did:plc:y\"},"
      "\"attachments\":[{\"url\":\"" MEDIA_URL("a1", "") "\",\"previewUrl\":\"" MEDIA_URL("a1", "&variant=timeline") "\","
      "\"mimeType\":\"image/webp\",\"name\":\"n.webp\",\"size\":9,\"width\":4,\"height\":3,"
      "\"spoiler\":true,\"alt\":\"Alt\"}],"
      "\"embeds\":[{\"uri\":\"https://e.test/\",\"title\":\"T\",\"siteName\":\"S\","
      "\"image\":{\"url\":\"https://api.colibri.test/img?sig=s\"}}],"
      "\"forward\":{\"sourceName\":\"g\",\"text\":\"ft\",\"createdAt\":\"2026-12-02T10:00:00.000Z\","
      "\"attachments\":[]}}]}";
   CHECK(murmur_colibri_parse_messages(media, strlen(media), CH_CANON, 1796292000, &msgs));
   CHECK(murmur_colibri_cache_save_messages("did:plc:me", &msgs));
   char file[512];
   snprintf(file, sizeof file, "%s/colibri-msg-%08x.json", murmur_data_root(),
            (unsigned) murmur_colibri_cache_hash(CH_CANON));
   FILE *fp = fopen(file, "rb");
   char body[8192] = {0};
   if (fp) {
      fread(body, 1, sizeof body - 1, fp);
      fclose(fp);
   }
   CHECK(body[0] != '\0');
   CHECK(strstr(body, "sig=") == NULL);
   CHECK(strstr(body, "exp=") == NULL);
   CHECK(murmur_colibri_cache_load_messages("did:plc:me", CH_CANON, 1796295600, &msgs_in));
   const murmur_message *cm = &msgs_in.items[0];
   CHECK(cm->attachment_count == 1 && cm->attachment_total == 1);
   CHECK(cm->attachments[0].url[0] == '\0' && cm->attachments[0].preview[0] == '\0');
   CHECK_STR(cm->attachments[0].key, "did%3Aplc%3Aa a1");
   CHECK(cm->attachments[0].kind == MURMUR_MEDIA_IMAGE);
   CHECK_STR(cm->attachments[0].name, "n.webp");
   CHECK(cm->attachments[0].size == 9 && cm->attachments[0].width == 4 && cm->attachments[0].height == 3);
   CHECK(cm->attachments[0].spoiler);
   CHECK_STR(cm->attachments[0].alt, "Alt");
   CHECK(cm->has_embed && cm->embed.image[0] == '\0');
   CHECK_STR(cm->embed.title, "T");
   CHECK_STR(cm->embed.site, "S");
   CHECK(cm->forwarded);
   CHECK_STR(cm->forward_source, "g");
   CHECK_STR(cm->forward_text, "ft");
   CHECK(cm->has_extra);

   /* Sign-out clears it. */
   murmur_colibri_cache_clear();
   CHECK(!murmur_colibri_cache_load_spaces("did:plc:me", &spaces_in));
   CHECK(!murmur_colibri_cache_load_messages("did:plc:me", CH_CANON, 0, &msgs_in));
   CHECK(murmur_colibri_cache_hash("a") != murmur_colibri_cache_hash("b"));
}

/* A file of `size` bytes in the data root, stamped `written` (epoch seconds),
 * so eviction order can be set exactly. Parent folders must already exist. */
static void
cache_fixture(const char *name, size_t size, long written)
{
   char path[512];
   snprintf(path, sizeof path, "%s/%s", murmur_data_root(), name);
   FILE *f = fopen(path, "wb");
   CHECK(f != NULL);
   if (!f) {
      return;
   }
   static const char filler[4096] = {0};
   size_t left = size;
   bool wrote = true;
   while (left > 0) {
      const size_t chunk = left < sizeof filler ? left : sizeof filler;
      wrote = fwrite(filler, 1, chunk, f) == chunk && wrote;
      left -= chunk;
   }
   CHECK(wrote);
   CHECK(fclose(f) == 0);
   const struct utimbuf stamp = { .actime = written, .modtime = written };
   CHECK(utime(path, &stamp) == 0);
}

static bool
cache_fixture_exists(const char *name)
{
   char path[512];
   snprintf(path, sizeof path, "%s/%s", murmur_data_root(), name);
   struct stat st;
   return stat(path, &st) == 0;
}

static void
cache_fixture_remove(const char *name)
{
   char path[512];
   snprintf(path, sizeof path, "%s/%s", murmur_data_root(), name);
   remove(path);
}

static void
test_colibri_cache_budget(const char *root)
{
   begin("Colibri: SD card cache budget and eviction");

   /* A data root of its own: the protected fixtures below use the real
    * sign-in and seed names, which must not be the suite's own files. */
   char dir[512];
   snprintf(dir, sizeof dir, "%s/cache-budget", root);
   char cmd[600];
   snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
   CHECK(system(cmd) == 0);
   murmur_test_set_root(dir);
   CHECK(MURMUR_COLIBRI_CACHE_BUDGET_BYTES == 4u * 1024u * 1024u);

   /* Under the budget, nothing goes. */
   cache_fixture("colibri-msg-00000001.json", 300, 1000);
   cache_fixture("colibri-msg-00000002.json", 300, 2000);
   cache_fixture("colibri-msg-00000003.json", 300, 3000);
   CHECK(murmur_colibri_cache_enforce_budget(1000) == 0);
   CHECK(cache_fixture_exists("colibri-msg-00000001.json"));

   /* Over it, the least recently written goes first, one at a time until
    * the total fits. */
   CHECK(murmur_colibri_cache_enforce_budget(600) == 1);
   CHECK(!cache_fixture_exists("colibri-msg-00000001.json"));
   CHECK(cache_fixture_exists("colibri-msg-00000002.json"));
   CHECK(cache_fixture_exists("colibri-msg-00000003.json"));
   CHECK(murmur_colibri_cache_enforce_budget(300) == 1);
   CHECK(!cache_fixture_exists("colibri-msg-00000002.json"));
   CHECK(cache_fixture_exists("colibri-msg-00000003.json"));
   murmur_colibri_cache_clear();

   /* Equal stamps (FAT writes two seconds apart at finest) break by name,
    * so the order is deterministic. */
   cache_fixture("colibri-ch-0000000b.json", 300, 5000);
   cache_fixture("colibri-ch-0000000a.json", 300, 5000);
   CHECK(murmur_colibri_cache_enforce_budget(300) == 1);
   CHECK(!cache_fixture_exists("colibri-ch-0000000a.json"));
   CHECK(cache_fixture_exists("colibri-ch-0000000b.json"));
   murmur_colibri_cache_clear();

   /* A save interrupted by a power cut leaves a .tmp; it is cache, counts
    * towards the budget and evicts like the rest. */
   cache_fixture("colibri-msg-00000004.json.tmp", 300, 1000);
   cache_fixture("colibri-msg-00000005.json", 300, 2000);
   CHECK(murmur_colibri_cache_enforce_budget(300) == 1);
   CHECK(!cache_fixture_exists("colibri-msg-00000004.json.tmp"));
   CHECK(cache_fixture_exists("colibri-msg-00000005.json"));
   murmur_colibri_cache_clear();

   /*
    * The protected neighbours: sign-in files, users/ and the entropy seed
    * share the data root and are older and larger than any cache file here.
    * Even a zero budget must leave every one of them, and anything that is
    * not exactly a cache name, untouched.
    */
   static const char *const protected_names[] = {
      "session.dat", "device.key", "entropy.bin",
      "oauth.dat",   "oauth.tmp",  "oauth.key",
      "murmur.log",
      /* Near misses: cache-shaped, but not names this module writes. */
      "colibri-notes.json",
      "colibri-msg-zzzzzzzz.json",
      "colibri-msg-1234567.json",
      "colibri-msg-123456789.json",
      "colibri-spaces.json.bak",
   };
   for (size_t i = 0; i < sizeof protected_names / sizeof protected_names[0]; i++) {
      cache_fixture(protected_names[i], 5000, 100);
   }
   char users_dir[512];
   snprintf(users_dir, sizeof users_dir, "%s/users", murmur_data_root());
   CHECK(mkdir(users_dir, 0777) == 0);
   char user_dir[512];
   snprintf(user_dir, sizeof user_dir, "%s/users/1", murmur_data_root());
   CHECK(mkdir(user_dir, 0777) == 0);
   cache_fixture("users/1/session.dat", 5000, 100);
   cache_fixture("users/1/device.key", 5000, 100);
   /* A directory wearing a cache name is not a file and is not removed. */
   char dir_name[512];
   snprintf(dir_name, sizeof dir_name, "%s/colibri-msg-abcdef12.json", murmur_data_root());
   CHECK(mkdir(dir_name, 0777) == 0);

   cache_fixture("colibri-spaces.json", 300, 1000);
   cache_fixture("colibri-msg-00000006.json", 300, 2000);
   CHECK(murmur_colibri_cache_enforce_budget(0) == 2);
   CHECK(!cache_fixture_exists("colibri-spaces.json"));
   CHECK(!cache_fixture_exists("colibri-msg-00000006.json"));
   for (size_t i = 0; i < sizeof protected_names / sizeof protected_names[0]; i++) {
      CHECK(cache_fixture_exists(protected_names[i]));
   }
   CHECK(cache_fixture_exists("users/1/session.dat"));
   CHECK(cache_fixture_exists("users/1/device.key"));
   CHECK(cache_fixture_exists("colibri-msg-abcdef12.json"));
   for (size_t i = 0; i < sizeof protected_names / sizeof protected_names[0]; i++) {
      cache_fixture_remove(protected_names[i]);
   }
   cache_fixture_remove("users/1/session.dat");
   cache_fixture_remove("users/1/device.key");
   rmdir(user_dir);
   rmdir(users_dir);
   rmdir(dir_name);

   /*
    * A save trims to the real budget and never evicts the file it just
    * wrote: nine files at the 512 KiB per-file limit are already over
    * 4 MiB, so saving the Spaces list evicts the two oldest and keeps the
    * rest, newest included.
    */
   char name[64];
   for (int i = 0; i < 9; i++) {
      snprintf(name, sizeof name, "colibri-msg-%08x.json", 0x100 + i);
      cache_fixture(name, 512u * 1024u, 1000 + i * 1000);
   }
   murmur_space_list spaces, spaces_in;
   murmur_space_list_reset(&spaces);
   spaces.count = 1;
   snprintf(spaces.items[0].did, sizeof spaces.items[0].did, "did:plc:a");
   snprintf(spaces.items[0].name, sizeof spaces.items[0].name, "Alpha");
   CHECK(murmur_colibri_cache_save_spaces("did:plc:me", &spaces));
   CHECK(!cache_fixture_exists("colibri-msg-00000100.json"));
   CHECK(!cache_fixture_exists("colibri-msg-00000101.json"));
   CHECK(cache_fixture_exists("colibri-msg-00000102.json"));
   CHECK(cache_fixture_exists("colibri-msg-00000108.json"));
   CHECK(murmur_colibri_cache_load_spaces("did:plc:me", &spaces_in));
   CHECK(spaces_in.count == 1);
   murmur_colibri_cache_clear();

   /*
    * A window with every field at its cap serialises past the 512 KiB read
    * limit. It is refused, not written unreadable, and no file appears.
    */
   static murmur_message_list big;
   murmur_message_list_reset(&big);
   snprintf(big.channel, sizeof big.channel, "%s", CH_CANON);
   big.count = MURMUR_MESSAGES_MAX;
   for (int i = 0; i < big.count; i++) {
      murmur_message *m = &big.items[i];
      memset(m, 0, sizeof *m);
      memset(m->uri, 'u', sizeof m->uri - 1);
      memset(m->rkey, 'r', sizeof m->rkey - 1);
      memset(m->placement, 'p', sizeof m->placement - 1);
      memset(m->text, 'a', sizeof m->text - 1);
      memset(m->author_did, 'd', sizeof m->author_did - 1);
      memset(m->author_handle, 'h', sizeof m->author_handle - 1);
      memset(m->author_name, 'n', sizeof m->author_name - 1);
      memset(m->created_at, 't', sizeof m->created_at - 1);
      m->attachment_count = MURMUR_ATTACHMENTS_MAX;
      m->attachment_total = MURMUR_ATTACHMENTS_MAX;
      for (int a = 0; a < m->attachment_count; a++) {
         memset(m->attachments[a].alt, 'x', sizeof m->attachments[a].alt - 1);
         memset(m->attachments[a].key, 'k', sizeof m->attachments[a].key - 1);
         memset(m->attachments[a].name, 'n', sizeof m->attachments[a].name - 1);
         memset(m->attachments[a].mime, 'm', sizeof m->attachments[a].mime - 1);
      }
      m->has_embed = true;
      memset(m->embed.uri, 'e', sizeof m->embed.uri - 1);
      memset(m->embed.title, 't', sizeof m->embed.title - 1);
      memset(m->embed.site, 's', sizeof m->embed.site - 1);
      memset(m->embed.description, 'd', sizeof m->embed.description - 1);
      m->forwarded = true;
      memset(m->forward_source, 's', sizeof m->forward_source - 1);
      memset(m->forward_text, 'f', sizeof m->forward_text - 1);
   }
   CHECK(!murmur_colibri_cache_save_messages("did:plc:me", &big));
   static murmur_message_list big_in;
   CHECK(!murmur_colibri_cache_load_messages("did:plc:me", CH_CANON, 0, &big_in));
   murmur_colibri_cache_clear();

   /* Back to the directory and user the other tests use. */
   murmur_test_set_root(root);
   CHECK(murmur_userdata_init(TEST_USER) == MURMUR_USERDATA_READY);
}

static void
test_memreport(void)
{
   s_current = "memory report";
   const size_t mib = 1024u * 1024u;

   murmur_mem_sample s;
   char line[160];
   murmur_test_set_heap(NULL);
   CHECK(!murmur_mem_sample_now(&s));
   CHECK(murmur_mem_sample_cached(1000u) == NULL);
   murmur_mem_format(NULL, line, sizeof(line));
   CHECK(strcmp(line, "unavailable") == 0);

   murmur_heap_numbers n;
   memset(&n, 0, sizeof(n));
   n.capacity = 512u * mib;
   n.claimed = 64u * mib;
   n.in_use = 48u * mib + mib / 2;
   n.free_in_claimed = 15u * mib + mib / 2;
   n.top_chunk = 4u * mib;
   murmur_test_set_heap(&n);
   CHECK(murmur_mem_sample_now(&s));
   CHECK(s.used == n.in_use);
   CHECK(s.free == n.capacity - n.in_use);
   /* What malloc has not claimed is the larger run; the two do not add. */
   CHECK(s.block == n.capacity - n.claimed - 8u * 1024u);
   murmur_mem_format(&s, line, sizeof(line));
   CHECK(strcmp(line, "used 48.5, free 463.5, block >= 447.9, peak 48.5 MiB") == 0);

   /* The peak stays when use falls. */
   n.in_use = 8u * mib;
   murmur_test_set_heap(&n);
   CHECK(murmur_mem_sample_now(&s));
   CHECK(s.peak_used == 48u * mib + mib / 2);

   /* Nearly all claimed: the free run at the end is the larger one. */
   n.claimed = 500u * mib;
   n.top_chunk = 200u * mib;
   murmur_test_set_heap(&n);
   CHECK(murmur_mem_sample_now(&s));
   CHECK(s.block == n.top_chunk - 8u * 1024u);

   /* With no arena size, only what malloc holds can be spoken for. */
   n.capacity = 0;
   n.top_chunk = 0;
   murmur_test_set_heap(&n);
   CHECK(murmur_mem_sample_now(&s));
   CHECK(s.capacity == 0);
   CHECK(s.free == n.free_in_claimed);
   CHECK(s.block == 0);
   murmur_mem_format(&s, line, sizeof(line));
   CHECK(strstr(line, "(claimed only)") != NULL);

   /* A nonsense size is treated as unknown rather than wrapping round. */
   n.capacity = mib;
   murmur_test_set_heap(&n);
   CHECK(murmur_mem_sample_now(&s));
   CHECK(s.capacity == 0);

   /* The cache holds for a second, then looks again. */
   const murmur_mem_sample *c = murmur_mem_sample_cached(5000u);
   CHECK(c && c->used == 8u * mib);
   n.in_use = 9u * mib;
   murmur_test_set_heap(&n);
   c = murmur_mem_sample_cached(5999u);
   CHECK(c && c->used == 8u * mib);
   c = murmur_mem_sample_cached(6000u);
   CHECK(c && c->used == 9u * mib);

   murmur_test_set_heap(NULL);
}

/* --- per-user storage ---------------------------------------------------- */

static const char *s_refuse_name = NULL;

static int
refusing_rename(const char *from, const char *to)
{
   const size_t n = strlen(from);
   const size_t m = strlen(s_refuse_name);
   if (n >= m && strcmp(from + n - m, s_refuse_name) == 0) {
      return -1;
   }
   return rename(from, to);
}

/* An empty data directory of its own for one scenario. */
static void
fresh_userdata_root(const char *root, const char *name, char *out, size_t cap)
{
   char cmd[1024];
   snprintf(out, cap, "%s/userdata-%s", root, name);
   snprintf(cmd, sizeof(cmd), "rm -rf '%s'", out);
   CHECK(system(cmd) == 0);
   murmur_test_set_root(out);
}

static void
put_file(const char *dir, const char *rel, const char *text)
{
   char path[512];
   snprintf(path, sizeof(path), "%s/%s", dir, rel);
   FILE *f = fopen(path, "wb");
   CHECK(f != NULL);
   if (f) {
      fputs(text, f);
      fclose(f);
   }
}

static bool
have_file(const char *dir, const char *rel)
{
   char path[512];
   snprintf(path, sizeof(path), "%s/%s", dir, rel);
   return file_size(path) >= 0;
}

/* A sign-in as an older build left it: session.dat and device.key directly in
 * the data directory. */
static void
make_older_signin(const char *dir, const char *handle)
{
   murmur_stored_session s;
   fill_session(&s);
   snprintf(s.handle, sizeof(s.handle), "%s", handle);
   CHECK(murmur_userdata_init(TEST_USER) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_store_save(&s));

   const char *const names[] = { "device.key", "session.dat" };
   for (int i = 0; i < 2; i++) {
      char from[512];
      char to[512];
      snprintf(from, sizeof(from), "%s/users/0/%s", dir, names[i]);
      snprintf(to, sizeof(to), "%s/%s", dir, names[i]);
      CHECK(rename(from, to) == 0);
   }
   char cmd[1024];
   snprintf(cmd, sizeof(cmd), "rm -rf '%s/users'", dir);
   CHECK(system(cmd) == 0);
}

static bool
signed_in_as(const char *handle)
{
   murmur_stored_session s;
   return murmur_session_store_load(&s) && strcmp(s.handle, handle) == 0;
}

static void
test_userdata_users_are_separate(const char *root)
{
   s_current = ("per-user storage: two users do not share");
   char dir[512];
   fresh_userdata_root(root, "separate", dir, sizeof(dir));

   murmur_stored_session s;
   fill_session(&s);

   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_profile() == 0);
   snprintf(s.handle, sizeof(s.handle), "alice.test");
   CHECK(murmur_session_store_save(&s));

   CHECK(murmur_userdata_init(TEST_USER_B) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_profile() == 1);
   CHECK(!murmur_session_store_exists());
   snprintf(s.handle, sizeof(s.handle), "bob.test");
   CHECK(murmur_session_store_save(&s));
   CHECK(have_file(dir, "users/0/device.key"));
   CHECK(have_file(dir, "users/1/device.key"));
   CHECK(!have_file(dir, "session.dat"));

   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_profile() == 0);
   CHECK(signed_in_as("alice.test"));

   /* One signing out leaves the other signed in. */
   CHECK(murmur_userdata_init(TEST_USER_B) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_store_clear());
   CHECK(!murmur_session_store_exists());
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(signed_in_as("alice.test"));
}

static void
test_userdata_adopts_once(const char *root)
{
   s_current = ("per-user storage: the first user adopts the older files");
   char dir[512];
   fresh_userdata_root(root, "adopt", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   put_file(dir, "entropy.bin", "seed");

   murmur_test_log_capture_start();
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(signed_in_as("older.test"));
   const char *log = murmur_test_log_capture_stop();
   /* The ID is in neither form in anything logged. */
   CHECK(strstr(log, "moved session.dat into profile 0") != NULL);
   CHECK(strstr(log, "8000abcd") == NULL);
   CHECK(strstr(log, "8000ABCD") == NULL);
   CHECK(strstr(log, "2147527629") == NULL);
   CHECK(murmur_userdata_legacy_sign_out() == MURMUR_LEGACY_LEAVE);

   CHECK(have_file(dir, "users/0/session.dat"));
   CHECK(have_file(dir, "users/0/device.key"));
   CHECK(!have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "device.key"));
   /* The seed belongs to the installation and stays where it is. */
   CHECK(have_file(dir, "entropy.bin"));

   /* Once done it stays done, whoever turns up and whatever appears later. */
   put_file(dir, "session.dat", "downgrade leftover");
   CHECK(murmur_userdata_init(TEST_USER_B) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(!have_file(dir, "users/1/session.dat"));
   CHECK(have_file(dir, "session.dat"));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(have_file(dir, "session.dat"));
   CHECK(signed_in_as("older.test"));
}

static void
test_userdata_fresh_install_claims(const char *root)
{
   s_current = ("per-user storage: files that appear after the first run stay put");
   char dir[512];
   fresh_userdata_root(root, "fresh", dir, sizeof(dir));

   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   put_file(dir, "session.dat", "appeared later");
   CHECK(murmur_userdata_init(TEST_USER_B) == MURMUR_USERDATA_READY);
   CHECK(!have_file(dir, "users/1/session.dat"));
   CHECK(have_file(dir, "session.dat"));
}

static void
test_userdata_interrupted_adoption(const char *root)
{
   s_current = ("per-user storage: an interrupted adoption resumes for its owner only");
   char dir[512];
   fresh_userdata_root(root, "interrupted", dir, sizeof(dir));
   make_older_signin(dir, "older.test");

   /* The key will not move: the session must stay with it. */
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_userdata_legacy_held());
   CHECK(have_file(dir, "device.key"));
   CHECK(have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "users/0/session.dat"));
   CHECK(!murmur_session_store_exists());

   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_B) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_sign_out() == MURMUR_LEGACY_LEAVE);
   CHECK(!murmur_session_store_exists());
   CHECK(have_file(dir, "session.dat"));
   CHECK(have_file(dir, "device.key"));
   /* B signing out must not touch what is waiting for A. */
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(have_file(dir, "session.dat"));
   CHECK(have_file(dir, "device.key"));

   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_sign_out() == MURMUR_LEGACY_LEAVE);
   CHECK(signed_in_as("older.test"));

   /* A key made by a sign-in that never saved does not strand the older one. */
   fresh_userdata_root(root, "strandedkey", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   put_file(dir, "users/0/device.key", "a key that sealed nothing");
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_sign_out() == MURMUR_LEGACY_LEAVE);
   CHECK(signed_in_as("older.test"));

   /* Power lost between the two moves: the key is in, the session is not. */
   fresh_userdata_root(root, "halfway", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "session.dat";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(have_file(dir, "users/0/device.key"));
   CHECK(have_file(dir, "session.dat"));
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(signed_in_as("older.test"));
}

static void
test_userdata_signout_while_pending(const char *root)
{
   s_current = ("per-user storage: signing out wipes the copy still waiting to move");
   char dir[512];
   fresh_userdata_root(root, "signout", dir, sizeof(dir));
   make_older_signin(dir, "older.test");

   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_stored_session s;
   fill_session(&s);
   CHECK(murmur_session_store_save(&s));
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "device.key"));

   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());

   /* The same, with a restart between signing in again and signing out. */
   fresh_userdata_root(root, "signout-later", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_store_save(&s));
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_sign_out() == MURMUR_LEGACY_OWNED);
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "device.key"));
}

static void
test_userdata_unknown_user(const char *root)
{
   s_current = ("per-user storage: an unidentified user reads and writes nothing");
   char dir[512];
   fresh_userdata_root(root, "unknown", dir, sizeof(dir));
   make_older_signin(dir, "older.test");

   CHECK(murmur_userdata_init(0) == MURMUR_USERDATA_NO_USER);
   CHECK(murmur_userdata_profile() == -1);
   char path[512];
   CHECK(!murmur_user_path(path, sizeof(path), "session.dat"));
   /* Asked every frame by Diagnostics, so it must not log. */
   murmur_test_log_capture_start();
   CHECK(!murmur_session_store_exists());
   CHECK(murmur_test_log_capture_stop()[0] == '\0');
   murmur_stored_session s;
   CHECK(!murmur_session_store_load(&s));
   fill_session(&s);
   CHECK(!murmur_session_store_save(&s));
   (void) murmur_session_store_clear();
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);

   CHECK(have_file(dir, "session.dat"));
   CHECK(have_file(dir, "device.key"));
   CHECK(!have_file(dir, "users/legacy-claim"));
}

static void
test_userdata_does_not_take_another_directory(const char *root)
{
   s_current = ("per-user storage: a directory that may be someone's is left alone");
   char dir[512];
   fresh_userdata_root(root, "occupied", dir, sizeof(dir));
   char path[1024];
   snprintf(path, sizeof(path), "%s/users", dir);
   CHECK(mkdir(path, 0777) == 0);
   /* A damaged owner file, files with no owner, and an empty leftover. */
   for (int i = 0; i < 3; i++) {
      snprintf(path, sizeof(path), "%s/users/%d", dir, i);
      CHECK(mkdir(path, 0777) == 0);
   }
   put_file(dir, "users/0/owner", "murmur-owner 1 nonsense\n");
   put_file(dir, "users/1/session.dat", "somebody's");

   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_profile() == 2);
   CHECK(!murmur_session_store_exists());

   /* A damaged claim means nobody adopts. */
   fresh_userdata_root(root, "badclaim", dir, sizeof(dir));
   snprintf(path, sizeof(path), "%s/users", dir);
   CHECK(mkdir(path, 0777) == 0);
   put_file(dir, "users/legacy-claim", "garbage");
   put_file(dir, "session.dat", "older");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "users/0/session.dat"));
}

static void
make_dir(const char *dir, const char *rel)
{
   char path[1024];
   snprintf(path, sizeof(path), "%s/%s", dir, rel);
   CHECK(mkdir(path, 0777) == 0);
}

static void
remove_dir(const char *dir, const char *rel)
{
   char path[1024];
   snprintf(path, sizeof(path), "%s/%s", dir, rel);
   CHECK(rmdir(path) == 0);
}

static void
move_within(const char *dir, const char *from_rel, const char *to_rel)
{
   char from[1024];
   char to[1024];
   snprintf(from, sizeof(from), "%s/%s", dir, from_rel);
   snprintf(to, sizeof(to), "%s/%s", dir, to_rel);
   CHECK(rename(from, to) == 0);
}

static bool
older_intact(const char *dir)
{
   return have_file(dir, "session.dat") && have_file(dir, "device.key");
}

static void
sign_in(const char *handle)
{
   murmur_stored_session s;
   fill_session(&s);
   snprintf(s.handle, sizeof(s.handle), "%s", handle);
   CHECK(murmur_session_store_save(&s));
}

/* A claim that cannot be read or written: the older sign-in is neither wiped
 * nor adopted, for anyone, until the marks are removed by hand. */
static void
test_userdata_unverified_signin(const char *root)
{
   s_current = ("per-user storage: an unverified older sign-in is held");
   char dir[512];

   /* A damaged claim. */
   fresh_userdata_root(root, "held-bad", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   make_dir(dir, "users");
   put_file(dir, "users/legacy-claim", "garbage");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_held());
   CHECK(!murmur_session_store_exists());
   sign_in("fresh.test");
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(!murmur_session_store_exists());
   CHECK(older_intact(dir));

   /* A claim that reads well later does not bring it back by itself. */
   char claim[1024];
   snprintf(claim, sizeof(claim), "%s/users/legacy-claim", dir);
   CHECK(remove(claim) == 0);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_held());
   CHECK(!murmur_session_store_exists());
   CHECK(older_intact(dir));
   CHECK(!have_file(dir, "users/legacy-claim"));

   /* Recovery by hand: remove the marks. */
   remove_dir(dir, "users/legacy-quarantine");
   remove_dir(dir, "users/0/legacy-refused");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_userdata_legacy_held());
   CHECK(signed_in_as("older.test"));

   /* A claim that cannot be written. */
   fresh_userdata_root(root, "held-unwritten", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   make_dir(dir, "users");
   make_dir(dir, "users/legacy-claim.tmp");
   CHECK(murmur_userdata_init(TEST_USER_B) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_held());
   CHECK(!murmur_session_store_exists());
   sign_in("fresh.test");
   CHECK(murmur_session_store_clear());
   CHECK(older_intact(dir));
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(older_intact(dir));
   /* Nor is it handed to the next person once the card writes again. */
   remove_dir(dir, "users/legacy-claim.tmp");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_held());
   CHECK(!murmur_session_store_exists());
   CHECK(!have_file(dir, "users/legacy-claim"));
   CHECK(older_intact(dir));

   /* Unreadable only at the moment of signing out: its owner does not get it
    * back automatically, but can still wipe it. */
   fresh_userdata_root(root, "held-transient", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
   move_within(dir, "users/legacy-claim", "users/claim.kept");
   put_file(dir, "users/legacy-claim", "garbage");
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   snprintf(claim, sizeof(claim), "%s/users/legacy-claim", dir);
   CHECK(remove(claim) == 0);
   move_within(dir, "users/claim.kept", "users/legacy-claim");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_held());
   CHECK(!murmur_session_store_exists());
   CHECK(older_intact(dir));
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "device.key"));
   CHECK(!murmur_userdata_legacy_held());

   /* The marks cannot be written either: said, and still not wiped. */
   fresh_userdata_root(root, "held-unmarked", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   make_dir(dir, "users");
   put_file(dir, "users/legacy-claim", "garbage");
   murmur_userdata_set_marks_fail_for_test(true);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_UNSAFE);
   CHECK(older_intact(dir));
   murmur_userdata_set_marks_fail_for_test(false);
}

static void
test_userdata_automatic_failure_leaves_older(const char *root)
{
   s_current = ("per-user storage: an automatic clear never touches the older sign-in");
   char dir[512];

   /* Proven this user's and still waiting: kept by a failed sign-in. */
   fresh_userdata_root(root, "auto-owned", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_store_clear());
   CHECK(older_intact(dir));
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(signed_in_as("older.test"));

   /* Half moved: the profile's key is all that opens the older session. */
   fresh_userdata_root(root, "auto-halfway", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "session.dat";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   sign_in("fresh.test");
   murmur_userdata_supersede_legacy(); /* as a successful sign-in does */
   CHECK(murmur_session_store_clear());
   CHECK(have_file(dir, "session.dat"));
   CHECK(have_file(dir, "users/0/device.key"));
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(murmur_userdata_legacy_held());
   CHECK(have_file(dir, "session.dat"));
   /* Still this user's to wipe, with the key that opens it. */
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "users/0/device.key"));

   /* Someone else signing out leaves it, and is told nothing about it. */
   fresh_userdata_root(root, "auto-other", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_B) == MURMUR_USERDATA_READY);
   CHECK(!murmur_userdata_legacy_held());
   sign_in("bob.test");
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(older_intact(dir));

   /* Reading a sign-in never replaces a damaged key. */
   fresh_userdata_root(root, "shortkey", dir, sizeof(dir));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   sign_in("fresh.test");
   put_file(dir, "users/0/device.key", "short");
   murmur_stored_session s;
   CHECK(!murmur_session_store_load(&s));
   char path[1024];
   snprintf(path, sizeof(path), "%s/users/0/device.key", dir);
   struct stat st;
   CHECK(stat(path, &st) == 0 && st.st_size == 5);
}

static void
make_older_signin_done(const char *dir)
{
   put_file(dir, "users/legacy-done", "murmur-claim 1 8000abcd\n");
}

static void
test_userdata_signout_cannot_resurrect(const char *root)
{
   s_current = ("per-user storage: nothing brings a signed-out sign-in back");
   char dir[512];
   char path[1024];

   /* Power lost after the verdict and before anything was wiped. */
   fresh_userdata_root(root, "powercut", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_sign_out() == MURMUR_LEGACY_OWNED);
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(older_intact(dir));

   /* A file that will not open is reported, and not adopted afterwards. */
   fresh_userdata_root(root, "readonly", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
   snprintf(path, sizeof(path), "%s/session.dat", dir);
   CHECK(chmod(path, 0400) == 0);
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_FAILED);
   CHECK(have_file(dir, "session.dat"));
   CHECK(chmod(path, 0600) == 0);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());

   /* The card will not say whether adoption finished. */
   fresh_userdata_root(root, "nodone", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
   snprintf(path, sizeof(path), "%s/users/legacy-done", dir);
   CHECK(symlink("legacy-done", path) == 0);
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(remove(path) == 0);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(older_intact(dir));

   /* A leftover temporary file after adoption finished keeps no key alive. */
   fresh_userdata_root(root, "leftover", dir, sizeof(dir));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   make_older_signin_done(dir);
   sign_in("fresh.test");
   put_file(dir, "session.dat.tmp", "left by an old save");
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "users/0/device.key"));

   /* An unfinished save of this user's own goes too. */
   sign_in("fresh.test");
   put_file(dir, "users/0/session.dat.tmp", "an unfinished save");
   CHECK(murmur_session_store_clear());
   CHECK(!have_file(dir, "users/0/session.dat.tmp"));
}

static void
test_userdata_signout_older_only(const char *root)
{
   s_current = ("per-user storage: the older sign-in can be wiped on its own");
   char dir[512];
   fresh_userdata_root(root, "olderonly", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
   sign_in("other.test");
   CHECK(murmur_session_store_sign_out_older() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "device.key"));
   CHECK(signed_in_as("other.test"));
}

static void
half_moved(const char *root, const char *name, char *dir, size_t dir_size)
{
   fresh_userdata_root(root, name, dir, dir_size);
   make_older_signin(dir, "older.test");
   s_refuse_name = "session.dat";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
}

static void
test_userdata_takeover_ends(const char *root)
{
   s_current = ("per-user storage: the sign-in take-over happens once");
   char dir[512];
   char path[1024];

   /* A sign-in that failed, and was cleared, replaces nothing. */
   half_moved(root, "failed-signin", dir, sizeof(dir));
   sign_in("rejected.test");
   CHECK(murmur_session_store_clear());
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(signed_in_as("older.test"));

   /* One still saved at the next start does, even if nothing said so. */
   half_moved(root, "found-signin", dir, sizeof(dir));
   sign_in("fresh.test");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_store_clear());
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(have_file(dir, "session.dat"));

   /* Wiped by its owner: what an older build writes later is not theirs. */
   half_moved(root, "after-wipe", dir, sizeof(dir));
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   murmur_userdata_set_rename_for_test(NULL);
   put_file(dir, "session.dat", "another user's, from an older build");
   put_file(dir, "device.key", "their key");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_userdata_legacy_held());
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(older_intact(dir));

   /* Whether it finished cannot be read at start-up: held, and said. */
   fresh_userdata_root(root, "nodone-start", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
   snprintf(path, sizeof(path), "%s/users/legacy-done", dir);
   CHECK(symlink("legacy-done", path) == 0);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_held());
   CHECK(!murmur_session_store_exists());
   CHECK(remove(path) == 0);
}

static void
test_userdata_oauth_session(const char *root)
{
   s_current = ("per-user storage: an OAuth session counts as this user's sign-in");
   char dir[512];

   /* One already saved stands: the older app password does not move in. */
   fresh_userdata_root(root, "oauth-own", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   s_refuse_name = "device.key";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
   put_file(dir, "users/0/oauth.dat", "a saved session");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(have_file(dir, "session.dat"));

   /* A first save cut short is not one. */
   fresh_userdata_root(root, "oauth-half", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
   put_file(dir, "users/0/oauth.tmp", "half a session");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(signed_in_as("older.test"));

   /* A folder holding only an OAuth session is not handed to someone else. */
   const char *const names[] = { "oauth.dat", "oauth.tmp", "oauth.key" };
   for (int i = 0; i < 3; i++) {
      fresh_userdata_root(root, names[i], dir, sizeof(dir));
      char path[1024];
      snprintf(path, sizeof(path), "%s/users", dir);
      CHECK(mkdir(path, 0777) == 0);
      snprintf(path, sizeof(path), "%s/users/0", dir);
      CHECK(mkdir(path, 0777) == 0);
      char rel[64];
      snprintf(rel, sizeof(rel), "users/0/%s", names[i]);
      put_file(dir, rel, "somebody's");
      CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
      CHECK(murmur_userdata_profile() == 1);
   }
}

static void
test_userdata_no_user_is_quiet(const char *root)
{
   s_current = ("per-user storage: no user is not warned about on every request");
   char dir[512];
   fresh_userdata_root(root, "quiet", dir, sizeof(dir));
   CHECK(murmur_userdata_init(0) == MURMUR_USERDATA_NO_USER);
   murmur_stored_session s;
   fill_session(&s);
   murmur_test_log_capture_start();
   CHECK(!murmur_session_store_save(&s));
   CHECK(!murmur_session_store_load(&s));
   (void) murmur_session_store_clear();
   const char *log = murmur_test_log_capture_stop();
   CHECK(strstr(log, "no per-user storage") == NULL);
}

static void
half_taken(const char *root, const char *name, const char *stuck, char *dir,
           size_t dir_size)
{
   fresh_userdata_root(root, name, dir, dir_size);
   make_older_signin(dir, "older.test");
   s_refuse_name = stuck;
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   murmur_userdata_set_rename_for_test(NULL);
}

static long
read_back(const char *dir, const char *rel, char *out, size_t size)
{
   char path[1024];
   snprintf(path, sizeof(path), "%s/%s", dir, rel);
   FILE *f = fopen(path, "rb");
   if (!f) {
      return -1;
   }
   const size_t n = fread(out, 1, size - 1, f);
   fclose(f);
   out[n] = '\0';
   return (long) n;
}

static bool
reads_as(const char *dir, const char *rel, const char *text)
{
   char got[256];
   return read_back(dir, rel, got, sizeof(got)) >= 0 && strcmp(got, text) == 0;
}

/* The claim says who took the older files over, not who wrote them: one written
 * since is neither taken nor wiped. */
static void
test_userdata_rewritten_after_claim(const char *root)
{
   s_current = ("per-user storage: an older sign-in written since the claim is left alone");
   char dir[512];
   char path[1024];

   /* Whichever file was stuck, and whether or not the marks can be written. */
   const char *const stuck[] = { "device.key", "session.dat" };
   for (int i = 0; i < 4; i++) {
      char name[32];
      snprintf(name, sizeof(name), "rewritten-%d", i);
      half_taken(root, name, stuck[i % 2], dir, sizeof(dir));
      put_file(dir, "session.dat", "another user's session");
      if (i % 2 == 0) {
         put_file(dir, "device.key", "their key");
      }
      murmur_userdata_set_marks_fail_for_test(i >= 2);
      CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
      CHECK(murmur_userdata_legacy_held());
      CHECK(!murmur_session_store_exists());
      CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
      CHECK(reads_as(dir, "session.dat", "another user's session"));
      if (i % 2 == 0) {
         CHECK(reads_as(dir, "device.key", "their key"));
      }
      murmur_userdata_set_marks_fail_for_test(false);
   }

   /* Rewritten between start-up and signing out. */
   half_taken(root, "rewritten-later", "device.key", dir, sizeof(dir));
   put_file(dir, "session.dat", "another user's session");
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(reads_as(dir, "session.dat", "another user's session"));
   CHECK(have_file(dir, "device.key"));

   /* A temporary file that was not there when claimed. */
   half_taken(root, "added-tmp", "device.key", dir, sizeof(dir));
   put_file(dir, "session.dat.tmp", "written since");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(have_file(dir, "session.dat.tmp"));
   CHECK(have_file(dir, "session.dat"));

   /* A new key alone is enough, and stays enough once the session has gone:
    * it is neither moved into the profile nor wiped. */
   half_taken(root, "new-key", "session.dat", dir, sizeof(dir));
   put_file(dir, "device.key", "their key");
   snprintf(path, sizeof(path), "%s/session.dat", dir);
   CHECK(remove(path) == 0);
   for (int i = 0; i < 2; i++) {
      CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
      CHECK(reads_as(dir, "device.key", "their key"));
      CHECK(murmur_userdata_legacy_held());
   }
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(reads_as(dir, "device.key", "their key"));

   /* Beside the claimed session, it does not replace the profile's own key. */
   half_taken(root, "new-key-beside", "session.dat", dir, sizeof(dir));
   put_file(dir, "device.key", "their key");
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(reads_as(dir, "device.key", "their key"));
   CHECK(have_file(dir, "session.dat"));
   CHECK(have_file(dir, "users/0/device.key"));

   /* A claim from before files were recorded proves nothing about them. */
   half_taken(root, "unprinted", "device.key", dir, sizeof(dir));
   char claim[64];
   snprintf(claim, sizeof(claim), "murmur-claim 1 %08x\n", (unsigned) TEST_USER_A);
   put_file(dir, "users/legacy-claim", claim);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_held());
   CHECK(!murmur_session_store_exists());
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(older_intact(dir));

   /* The files cannot be read now. */
   half_taken(root, "unreadable", "device.key", dir, sizeof(dir));
   snprintf(path, sizeof(path), "%s/session.dat", dir);
   CHECK(chmod(path, 0000) == 0);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_held());
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(chmod(path, 0600) == 0);
   CHECK(older_intact(dir));

   /* Nor when the claim is made: nobody is named, and nothing moves. */
   fresh_userdata_root(root, "unreadable-claim", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   snprintf(path, sizeof(path), "%s/session.dat", dir);
   CHECK(chmod(path, 0000) == 0);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(chmod(path, 0600) == 0);
   CHECK(!have_file(dir, "users/legacy-claim"));
   CHECK(murmur_userdata_legacy_held());
   CHECK(older_intact(dir));
   /* A later start, with the card reading again, does not take it over. */
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(murmur_userdata_legacy_held());
   CHECK(older_intact(dir));
}

/* Marks that will not write, on a sign-in proven to be this user's. */
static void
test_userdata_unwritable_marks(const char *root)
{
   s_current = ("per-user storage: a mark that cannot be written");
   char dir[512];

   /* Signing out still wipes it, and nothing comes back. */
   half_taken(root, "nomark-wipe", "device.key", dir, sizeof(dir));
   murmur_userdata_set_marks_fail_for_test(true);
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "device.key"));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());

   /* If the wipe fails too, that is what is reported. */
   half_taken(root, "nomark-stuck", "device.key", dir, sizeof(dir));
   char path[1024];
   snprintf(path, sizeof(path), "%s/session.dat", dir);
   murmur_userdata_set_marks_fail_for_test(true);
   CHECK(chmod(path, 0400) == 0);
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_FAILED);
   CHECK(chmod(path, 0600) == 0);
   murmur_userdata_set_marks_fail_for_test(false);

   /* A newer sign-in that cannot be recorded as replacing it is said. */
   half_taken(root, "nomark-replace", "session.dat", dir, sizeof(dir));
   CHECK(!murmur_userdata_legacy_may_return());
   murmur_userdata_set_marks_fail_for_test(true);
   sign_in("fresh.test");
   murmur_userdata_supersede_legacy();
   CHECK(murmur_userdata_legacy_may_return());
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_legacy_may_return()); /* found again at start-up */
   /* A mark the card will not report on does not end the warning. */
   char mark[1024];
   snprintf(mark, sizeof(mark), "%s/users/0/legacy-refused", dir);
   CHECK(symlink("legacy-refused", mark) == 0);
   murmur_userdata_refresh_held();
   CHECK(murmur_userdata_legacy_may_return());
   CHECK(remove(mark) == 0);

   /* Once the mark can be written after all, it cannot come back. */
   murmur_userdata_set_marks_fail_for_test(false);
   murmur_userdata_supersede_legacy();
   CHECK(!murmur_userdata_legacy_may_return());
   CHECK(murmur_userdata_legacy_held());

   half_taken(root, "nomark-wipe", "session.dat", dir, sizeof(dir));
   murmur_userdata_set_marks_fail_for_test(true);
   sign_in("fresh.test");
   murmur_userdata_supersede_legacy();
   CHECK(murmur_userdata_legacy_may_return());
   /* Signing out wipes it, and the warning goes with it. */
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!murmur_userdata_legacy_may_return());
   murmur_userdata_set_marks_fail_for_test(false);

   /* A wipe that got part way can be finished. */
   for (int i = 0; i < 2; i++) {
      half_taken(root, i ? "emptied" : "zeroed", "device.key", dir, sizeof(dir));
      char blank[1024];
      snprintf(blank, sizeof(blank), "%s/%s", dir, "session.dat");
      FILE *f = fopen(blank, "r+b");
      CHECK(f != NULL);
      static const char zeros[16];
      CHECK(f && fwrite(zeros, 1, sizeof(zeros), f) == sizeof(zeros));
      if (f) {
         fclose(f);
      }
      if (i) {
         CHECK(remove(blank) == 0);
         put_file(dir, "session.dat", "");
      }
      CHECK(murmur_session_store_sign_out() ==
            (i ? MURMUR_SIGN_OUT_LEGACY_HELD : MURMUR_SIGN_OUT_DONE));
      CHECK(have_file(dir, "session.dat") == (i != 0));
   }

   /* An OAuth session of this user's own stands even if unmarkable. */
   half_taken(root, "nomark-oauth", "device.key", dir, sizeof(dir));
   put_file(dir, "users/0/oauth.dat", "a saved session");
   murmur_userdata_set_marks_fail_for_test(true);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_session_store_exists());
   CHECK(older_intact(dir));
   CHECK(murmur_userdata_legacy_may_return());
   murmur_userdata_set_marks_fail_for_test(false);
}

#define SLURP_MAX (64 * 1024)

static long
slurp(const char *dir, const char *rel, char out[SLURP_MAX])
{
   char path[1024];
   snprintf(path, sizeof(path), "%s/%s", dir, rel);
   FILE *f = fopen(path, "rb");
   if (!f) {
      return -1;
   }
   const size_t n = fread(out, 1, SLURP_MAX, f);
   fclose(f);
   return n < SLURP_MAX ? (long) n : -1; /* -1: did not fit */
}

static void
spill(const char *dir, const char *rel, const char *bytes, long n)
{
   char path[1024];
   snprintf(path, sizeof(path), "%s/%s", dir, rel);
   FILE *f = fopen(path, "wb");
   CHECK(f != NULL);
   if (f) {
      CHECK(n > 0 && fwrite(bytes, 1, (size_t) n, f) == (size_t) n);
      fclose(f);
   }
}

/* The good key is in the profile, and somebody else's is in the data directory
 * beside the older session. */
static void
test_userdata_keeps_sealing_key(const char *root)
{
   s_current = ("per-user storage: the key that opens a waiting session is kept");
   char dir[512];
   char path[1024];
   half_taken(root, "sealing-key", "session.dat", dir, sizeof(dir));
   put_file(dir, "device.key", "their key");

   /* A sign-in that fails and is cleared, then a sign-out, both keep it. */
   sign_in("rejected.test");
   CHECK(murmur_session_store_clear());
   CHECK(have_file(dir, "users/0/device.key"));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_LEGACY_HELD);
   CHECK(have_file(dir, "users/0/device.key"));
   CHECK(have_file(dir, "session.dat"));

   /* The documented recovery: the first try picks up the other key. */
   static char keep_session[SLURP_MAX];
   static char keep_key[SLURP_MAX];
   const long session_size = slurp(dir, "session.dat", keep_session);
   const long key_size = slurp(dir, "users/0/device.key", keep_key);
   CHECK(session_size > 0 && key_size > 0);
   snprintf(path, sizeof(path), "%s/users/legacy-claim", dir);
   CHECK(remove(path) == 0);
   snprintf(path, sizeof(path), "%s/users/legacy-quarantine", dir);
   (void) rmdir(path);
   snprintf(path, sizeof(path), "%s/users/0/legacy-refused", dir);
   (void) rmdir(path);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!signed_in_as("older.test"));
   CHECK(murmur_session_store_clear());

   /* Then the pair, put straight into the profile from the copy. */
   spill(dir, "users/0/session.dat", keep_session, session_size);
   spill(dir, "users/0/device.key", keep_key, key_size);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(signed_in_as("older.test"));

   /* A zeroed key that may be all that opens a waiting session stays too. */
   half_taken(root, "sealing-zeros", "session.dat", dir, sizeof(dir));
   static const char ZEROS[32];
   spill(dir, "users/0/device.key", ZEROS, sizeof(ZEROS));
   sign_in("rejected.test");
   static char now_key[SLURP_MAX];
   CHECK(slurp(dir, "users/0/device.key", now_key) == (long) sizeof(ZEROS) &&
         memcmp(now_key, ZEROS, sizeof(ZEROS)) == 0);
}

static bool
same_bytes(const char *dir, const char *rel, const char *bytes, long n)
{
   static char now[SLURP_MAX];
   return n > 0 && slurp(dir, rel, now) == n && memcmp(now, bytes, (size_t) n) == 0;
}

/* The unfinished save will not move, and the session will not move back. */
static int
refusing_return(const char *from, const char *to)
{
   const size_t n = strlen(from);
   static const char *const REFUSED[] = { "session.dat.tmp", "kept-0/session.dat" };
   for (int i = 0; i < 2; i++) {
      const size_t m = strlen(REFUSED[i]);
      if (n >= m && strcmp(from + n - m, REFUSED[i]) == 0) {
         return -1;
      }
   }
   return rename(from, to);
}

/* A recovery that picks up the wrong key: nothing it moved may be erased. */
static void
test_userdata_keeps_unreadable(const char *root)
{
   s_current = ("per-user storage: a session that cannot be read is kept, not erased");
   char dir[512];
   char path[1024];
   static char session[SLURP_MAX];
   static char key[SLURP_MAX];
   half_taken(root, "kept", "session.dat", dir, sizeof(dir));
   put_file(dir, "device.key", "their key");
   const long session_size = slurp(dir, "session.dat", session);
   const long key_size = slurp(dir, "users/0/device.key", key);
   snprintf(path, sizeof(path), "%s/users/legacy-claim", dir);
   CHECK(remove(path) == 0);
   snprintf(path, sizeof(path), "%s/users/legacy-changed", dir);
   (void) rmdir(path);
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(same_bytes(dir, "users/0/kept-0/device.key", key, key_size));

   /* The automatic clear that follows a failed resume. */
   CHECK(!signed_in_as("older.test"));
   CHECK(murmur_session_store_clear());
   CHECK(!murmur_session_store_exists());
   CHECK(reads_as(dir, "users/0/kept-1/device.key", "their key"));
   CHECK(same_bytes(dir, "users/0/kept-1/session.dat", session, session_size));
   CHECK(same_bytes(dir, "users/0/kept-0/device.key", key, key_size));

   /* Signing out leaves what was kept, and says something was left. */
   sign_in("fresh.test");
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_KEPT);
   CHECK(!murmur_session_store_exists());
   CHECK(have_file(dir, "users/0/kept-1/session.dat"));

   /* A sign-in that can be read is still erased. */
   fresh_userdata_root(root, "kept-none", dir, sizeof(dir));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   sign_in("fresh.test");
   CHECK(murmur_session_store_clear());
   CHECK(!have_file(dir, "users/0/session.dat"));
   CHECK(!have_file(dir, "users/0/device.key"));
   CHECK(!have_file(dir, "users/0/kept-0/session.dat"));

   /* With no folder left to keep it in, it stays where it is. */
   for (int i = 0; i < 9; i++) {
      put_file(dir, "users/0/session.dat", "cannot be read");
      CHECK(murmur_session_store_clear() == (i < 8));
   }
   CHECK(reads_as(dir, "users/0/session.dat", "cannot be read"));
   /* Nor does a new sign-in write over it. */
   murmur_stored_session next;
   fill_session(&next);
   CHECK(!murmur_session_store_save(&next));
   CHECK(reads_as(dir, "users/0/session.dat", "cannot be read"));

   /* A sign-in over one that cannot be read keeps it first. */
   fresh_userdata_root(root, "kept-save", dir, sizeof(dir));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   put_file(dir, "users/0/session.dat", "cannot be read");
   sign_in("fresh.test");
   CHECK(reads_as(dir, "users/0/kept-0/session.dat", "cannot be read"));
   CHECK(signed_in_as("fresh.test"));

   /* A key that must stay for an older session is copied beside it too. */
   half_taken(root, "kept-shared", "session.dat", dir, sizeof(dir));
   const long shared_size = slurp(dir, "users/0/device.key", key);
   put_file(dir, "users/0/session.dat", "cannot be read");
   CHECK(murmur_session_store_clear());
   CHECK(same_bytes(dir, "users/0/device.key", key, shared_size));
   CHECK(same_bytes(dir, "users/0/kept-0/device.key", key, shared_size));
   CHECK(reads_as(dir, "users/0/kept-0/session.dat", "cannot be read"));

   /* A move that fails puts back what had moved, and uses no folder. */
   fresh_userdata_root(root, "kept-fail", dir, sizeof(dir));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   put_file(dir, "users/0/session.dat", "cannot be read");
   put_file(dir, "users/0/device.key", "a key");
   put_file(dir, "users/0/session.dat.tmp", "nor this");
   snprintf(path, sizeof(path), "%s/users/0/session.dat.tmp", dir);
   CHECK(chmod(path, 0000) == 0);
   s_refuse_name = "session.dat.tmp";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(!murmur_session_store_clear());
   CHECK(reads_as(dir, "users/0/session.dat", "cannot be read"));
   CHECK(reads_as(dir, "users/0/device.key", "a key"));
   struct stat st;
   CHECK(stat(path, &st) == 0); /* unreadable, so not have_file() */
   snprintf(path, sizeof(path), "%s/users/0/kept-0", dir);
   CHECK(stat(path, &st) != 0);

   /* One that cannot be read is still moved where the card will rename it. */
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(murmur_session_store_clear());
   snprintf(path, sizeof(path), "%s/users/0/kept-0/session.dat.tmp", dir);
   CHECK(stat(path, &st) == 0);
   CHECK(reads_as(dir, "users/0/kept-0/device.key", "a key"));

   /* And a card that will not rename has it copied. */
   put_file(dir, "users/0/session.dat", "cannot be read either");
   put_file(dir, "users/0/device.key", "another key");
   s_refuse_name = "session.dat";
   murmur_userdata_set_rename_for_test(refusing_rename);
   CHECK(murmur_session_store_clear());
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(reads_as(dir, "users/0/kept-1/session.dat", "cannot be read either"));
   CHECK(reads_as(dir, "users/0/kept-1/device.key", "another key"));
   CHECK(!have_file(dir, "users/0/session.dat"));

   /* A restore that fails stops there: the key does not go back without its
    * session, for a later sign-out to erase. */
   fresh_userdata_root(root, "kept-stuck", dir, sizeof(dir));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   put_file(dir, "users/0/session.dat", "cannot be read");
   put_file(dir, "users/0/device.key", "a key");
   put_file(dir, "users/0/session.dat.tmp", "nor this");
   char stuck[1024];
   snprintf(stuck, sizeof(stuck), "%s/users/0/session.dat", dir);
   CHECK(chmod(stuck, 0000) == 0);
   snprintf(path, sizeof(path), "%s/users/0/session.dat.tmp", dir);
   CHECK(chmod(path, 0000) == 0);
   murmur_userdata_set_rename_for_test(refusing_return);
   CHECK(!murmur_session_store_clear());
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(!have_file(dir, "users/0/device.key"));
   CHECK(reads_as(dir, "users/0/kept-0/device.key", "a key"));
   snprintf(path, sizeof(path), "%s/users/0/kept-0/session.dat", dir);
   CHECK(stat(path, &st) == 0);

   /* A folder holding only what was kept is still somebody's. */
   snprintf(path, sizeof(path), "%s/users/0/session.dat.tmp", dir);
   CHECK(chmod(path, 0600) == 0 && remove(path) == 0);
   snprintf(path, sizeof(path), "%s/users/0/owner", dir);
   CHECK(remove(path) == 0);
   CHECK(murmur_userdata_init(TEST_USER_B) == MURMUR_USERDATA_READY);
   CHECK(murmur_userdata_profile() == 1);
}

/* A wipe that was cut short leaves zeros. That is no sign-in to move in. */
static void
test_userdata_leaves_wiped(const char *root)
{
   s_current = ("per-user storage: a part-wiped session is not moved in");
   char dir[512];
   static const char zeros[64];
   fresh_userdata_root(root, "wiped", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   spill(dir, "session.dat", zeros, sizeof(zeros));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(have_file(dir, "session.dat"));
   CHECK(!have_file(dir, "users/0/session.dat"));
   CHECK(!murmur_session_store_exists());
   /* Signing out finishes the wipe. */
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "session.dat"));

   /* Nor is it an older sign-in that a newer one replaces, or one held. */
   fresh_userdata_root(root, "wiped-own", dir, sizeof(dir));
   make_older_signin(dir, "older.test");
   spill(dir, "session.dat", zeros, sizeof(zeros));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   sign_in("fresh.test");
   murmur_userdata_supersede_legacy();
   CHECK(!murmur_userdata_legacy_held());
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   CHECK(!murmur_userdata_legacy_held());
   char mark[1024];
   struct stat st;
   snprintf(mark, sizeof(mark), "%s/users/0/legacy-refused", dir);
   CHECK(stat(mark, &st) != 0);
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_DONE);
   CHECK(!have_file(dir, "session.dat"));
}

/* A card that will not rename, and a save cut short. */
static void
test_userdata_leftovers(const char *root)
{
   s_current = ("per-user storage: what cards and power cuts leave behind");
   char dir[512];
   char path[1024];
   char shadow[1024];

   /* Where the card will not rename, keeping one aside copies it and removes
    * the original: the original is never written over. */
   fresh_userdata_root(root, "no-rename", dir, sizeof(dir));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   put_file(dir, "users/0/session.dat", "cannot be read");
   snprintf(path, sizeof(path), "%s/users/0/session.dat", dir);
   snprintf(shadow, sizeof(shadow), "%s/shadow", dir);
   CHECK(link(path, shadow) == 0); /* a second name for the same bytes */
   s_refuse_name = "session.dat";
   murmur_userdata_set_rename_for_test(refusing_rename);
   sign_in("fresh.test");
   murmur_userdata_set_rename_for_test(NULL);
   CHECK(reads_as(dir, "users/0/kept-0/session.dat", "cannot be read"));
   CHECK(reads_as(dir, "shadow", "cannot be read"));
   CHECK(signed_in_as("fresh.test"));

   /* An unfinished save with no session is kept, and sign-out says so. */
   fresh_userdata_root(root, "tmp-only", dir, sizeof(dir));
   CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
   put_file(dir, "users/0/session.dat.tmp", "half a save");
   sign_in("fresh.test");
   CHECK(reads_as(dir, "users/0/kept-0/session.dat.tmp", "half a save"));
   CHECK(murmur_session_store_sign_out() == MURMUR_SIGN_OUT_KEPT);
   CHECK(have_file(dir, "users/0/kept-0/session.dat.tmp"));
}

/* Keeping one through a sign-out would leave the user not signed out. */
static void
test_userdata_signout_erases_unreadable(const char *root)
{
   s_current = ("per-user storage: signing out erases an unreadable session");
   char dir[512];
   /* With room to keep it, and with none. */
   for (int full = 0; full < 2; full++) {
      fresh_userdata_root(root, full ? "out-full" : "out", dir, sizeof(dir));
      CHECK(murmur_userdata_init(TEST_USER_A) == MURMUR_USERDATA_READY);
      for (int i = 0; full && i < 8; i++) {
         put_file(dir, "users/0/session.dat", "kept earlier");
         CHECK(murmur_session_store_clear());
      }
      put_file(dir, "users/0/session.dat", "cannot be read");
      put_file(dir, "users/0/session.dat.tmp", "nor this");
      put_file(dir, "users/0/device.key", "a key");
      CHECK(murmur_session_store_sign_out() ==
            (full ? MURMUR_SIGN_OUT_KEPT : MURMUR_SIGN_OUT_DONE));
      CHECK(!have_file(dir, "users/0/session.dat"));
      CHECK(!have_file(dir, "users/0/session.dat.tmp"));
      CHECK(!have_file(dir, "users/0/device.key"));
      /* What was kept earlier is not touched. */
      CHECK(have_file(dir, "users/0/kept-0/session.dat") == (full != 0));
      CHECK(have_file(dir, "users/0/kept-7/session.dat") == (full != 0));
   }
}

static void
test_userdata(const char *root)
{
   test_userdata_users_are_separate(root);
   test_userdata_adopts_once(root);
   test_userdata_fresh_install_claims(root);
   test_userdata_interrupted_adoption(root);
   test_userdata_signout_while_pending(root);
   test_userdata_unknown_user(root);
   test_userdata_does_not_take_another_directory(root);
   test_userdata_unverified_signin(root);
   test_userdata_automatic_failure_leaves_older(root);
   test_userdata_signout_cannot_resurrect(root);
   test_userdata_takeover_ends(root);
   test_userdata_rewritten_after_claim(root);
   test_userdata_unwritable_marks(root);
   test_userdata_keeps_sealing_key(root);
   test_userdata_keeps_unreadable(root);
   test_userdata_leaves_wiped(root);
   test_userdata_leftovers(root);
   test_userdata_signout_erases_unreadable(root);
   test_userdata_oauth_session(root);
   test_userdata_no_user_is_quiet(root);
   test_userdata_signout_older_only(root);

   /* Back to the directory and user the other tests use. */
   murmur_test_set_root(root);
   CHECK(murmur_userdata_init(TEST_USER) == MURMUR_USERDATA_READY);
}

/* The OAuth store names its key files after the console's user ID. */
static void
test_key_path_is_not_logged(const char *root)
{
   s_current = "a key file's path is not logged";
   char path[512];
   snprintf(path, sizeof(path), "%s/oauth-8000abcd.key", root);
   put_file(root, "oauth-8000abcd.key", "short");
   unsigned char key[32];
   murmur_test_log_capture_start();
   CHECK(!murmur_store_key(path, key, false, false));
   const char *log = murmur_test_log_capture_stop();
   CHECK(strstr(log, "is not a usable 32-byte key") != NULL);
   CHECK(strstr(log, "8000abcd") == NULL);
   remove(path);
}

int
main(int argc, char **argv)
{
   const char *root = (argc > 1) ? argv[1] : "build-test-scratch";

   if (getenv("MURMUR_TEST_VERBOSE")) {
      murmur_test_log_verbose(1);
   }
   murmur_test_set_root(root);

   /* Start from a clean slate so a previous run cannot mask a failure. */
   char path[512];
   snprintf(path, sizeof(path), "%s/users/0/session.dat", root);
   remove(path);
   snprintf(path, sizeof(path), "%s/users/0/device.key", root);
   remove(path);
   char cmd[1024];
   snprintf(cmd, sizeof(cmd), "rm -rf '%s/users'", root);
   CHECK(system(cmd) == 0);
   CHECK(murmur_userdata_init(TEST_USER) == MURMUR_USERDATA_READY);

   printf("murmur host tests\n");

   test_palette_contrast();
   test_normalise_service();
   test_rng();
   test_session_store_roundtrip(root);
   test_session_store_zeroed_key(root);
   test_session_store_clear(root);
   test_session_store_rejects_damage(root);
   test_session_store_needs_entropy();
   test_keyboard_typing();
   test_keyboard_multiline();
   test_keyboard_bounds();
   test_keyboard_multibyte();
   test_keyboard_display();
   test_entropy_gather(root);
   test_entropy_boot_seed(root);
   test_entropy_provisioning(root);
   test_listnav();
   test_selection_survives_a_shrinking_list();
   test_session_request_handshake();
   test_signin_validation();
   test_colibri_spaces();
   test_colibri_channels();
   test_colibri_categories();
   test_colibri_unread();
   test_colibri_keep_unread();
   test_colibri_messages();
   test_colibri_read_cursors();
   test_readmark();
   test_readqueue();
   test_colibri_media();
   test_colibri_send_retry();
   test_media_drawing_helpers();
   test_colibri_grouping();
   test_colibri_send_body();
   test_colibri_cache();
   test_colibri_cache_budget(root);
   test_memreport();
   test_userdata(root);
   test_key_path_is_not_logged(root);
   murmur_test_oauth(root, &s_checks, &s_failures);

   printf("\n%d checks, %d failures\n", s_checks, s_failures);
   return s_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
