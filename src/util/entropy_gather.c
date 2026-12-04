#include "util/entropy_gather.h"

#include <string.h>

static int
cells_wide(void)
{
   return MURMUR_GATHER_PANEL_W / MURMUR_GATHER_CELL + 1;
}

void
murmur_gather_init(murmur_gather *g, const void *extra, size_t extra_len)
{
   memset(g, 0, sizeof(*g));
   wf_sha384_init(&g->hash);
   /* A domain tag, so this hash cannot be confused with any other use. v2: the
    * seed moved from SHA-256 to SHA-384 (issue #22), so a v1 transcript never
    * derives a v2 seed. */
   wf_sha384_update(&g->hash, "murmur-seed-v2", 14);
   if (extra && extra_len) {
      wf_sha384_update(&g->hash, extra, extra_len);
   }
}

bool
murmur_gather_add(murmur_gather *g, int x, int y, uint32_t tick)
{
   if (x < 0 || y < 0 || x >= MURMUR_GATHER_PANEL_W || y >= MURMUR_GATHER_PANEL_H) {
      return false;
   }
   if (g->have_last) {
      const int dx = x > g->last_x ? x - g->last_x : g->last_x - x;
      const int dy = y > g->last_y ? y - g->last_y : g->last_y - y;
      if (dx < MURMUR_GATHER_MIN_MOVE && dy < MURMUR_GATHER_MIN_MOVE) {
         return false; /* resting finger: not a new sample */
      }
   }
   g->have_last = true;
   g->last_x = x;
   g->last_y = y;

   /* Everything is hashed, even past the target; only the count is capped. */
   unsigned char rec[12];
   rec[0] = (unsigned char) (x >> 8);
   rec[1] = (unsigned char) x;
   rec[2] = (unsigned char) (y >> 8);
   rec[3] = (unsigned char) y;
   rec[4] = (unsigned char) (tick >> 24);
   rec[5] = (unsigned char) (tick >> 16);
   rec[6] = (unsigned char) (tick >> 8);
   rec[7] = (unsigned char) tick;
   rec[8] = (unsigned char) (g->accepted >> 8);
   rec[9] = (unsigned char) g->accepted;
   rec[10] = 0;
   rec[11] = 0;
   wf_sha384_update(&g->hash, rec, sizeof(rec));

   const int cell = (y / MURMUR_GATHER_CELL) * cells_wide() + (x / MURMUR_GATHER_CELL);
   if (!g->seen[cell]) {
      g->seen[cell] = 1;
      g->cells++;
   }
   if (g->accepted < MURMUR_GATHER_SAMPLES) {
      g->accepted++;
   }
   return true;
}

int
murmur_gather_percent(const murmur_gather *g)
{
   const int a = g->accepted * 100 / MURMUR_GATHER_SAMPLES;
   const int c = (g->cells > MURMUR_GATHER_CELLS ? MURMUR_GATHER_CELLS : g->cells) * 100 /
                 MURMUR_GATHER_CELLS;
   const int p = a < c ? a : c;
   return p > 100 ? 100 : p;
}

bool
murmur_gather_done(const murmur_gather *g)
{
   return g->accepted >= MURMUR_GATHER_SAMPLES && g->cells >= MURMUR_GATHER_CELLS;
}

bool
murmur_gather_finish(murmur_gather *g, unsigned char seed[MURMUR_ENTROPY_SEED_SIZE])
{
   unsigned char digest[WF_SHA384_DIGEST_LEN];
   unsigned char half[WF_SHA384_DIGEST_LEN];
   wf_sha384 a, b;
   const bool done = murmur_gather_done(g);

   if (!done) {
      memset(seed, 0, MURMUR_ENTROPY_SEED_SIZE);
      memset(g, 0, sizeof(*g));
      return false;
   }
   wf_sha384_final(&g->hash, digest);
   /* The 64 seed bytes: 48 from one domain-separated SHA-384 of the transcript,
    * then 16 from another. Both are SHA-384, so the seed is CNSA-approved end to
    * end; the first 48 bytes carry the full digest strength. */
   wf_sha384_init(&a);
   wf_sha384_update(&a, digest, WF_SHA384_DIGEST_LEN);
   wf_sha384_update(&a, "\x00", 1);
   wf_sha384_final(&a, seed);
   wf_sha384_init(&b);
   wf_sha384_update(&b, digest, WF_SHA384_DIGEST_LEN);
   wf_sha384_update(&b, "\x01", 1);
   wf_sha384_final(&b, half);
   memcpy(seed + WF_SHA384_DIGEST_LEN, half, MURMUR_ENTROPY_SEED_SIZE - WF_SHA384_DIGEST_LEN);
   memset(digest, 0, sizeof(digest));
   memset(half, 0, sizeof(half));
   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   memset(g, 0, sizeof(*g));
   return true;
}
