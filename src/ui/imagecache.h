#pragma once

/*
 * Images, fetched and decoded off the frame loop. Carried over from Cobalt's
 * ui/imagecache, which drew avatars and post thumbnails; here it draws
 * Colibri's attachments and link-preview images.
 *
 * The split matters and is not merely cautious. SDL's Wii U render and video
 * backends contain no locking of any kind — no mutex, no spinlock, nothing —
 * so a texture created from a worker thread would be writing into the same GX2
 * command buffer the frame is being built in. That is corruption, not tearing.
 * So:
 *
 *   - Loader threads do the HTTPS GET, the JPEG/PNG decode and the downscale.
 *     All three are slow — a decode alone is tens of milliseconds on a 1.24 GHz
 *     in-order CPU — and all three are pure CPU work on an SDL_Surface, which
 *     touches no renderer.
 *   - The **main thread** turns finished surfaces into textures, during
 *     murmur_imagecache_pump(), and is the only thread that ever destroys one.
 *
 * Nothing here blocks. murmur_imagecache_get() returns NULL until the image has
 * arrived, and callers draw a placeholder in the meantime rather than waiting.
 *
 * Images are downscaled before upload. A full-size image can be 1000x1000, which
 * is 4 MB as ARGB8888 — twenty-four of those would be 96 MB, far past what this
 * console will give an app. Scaling on the loader thread bounds the texture
 * budget by construction rather than by hoping.
 */

#include "ui/render.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Entries and loader threads. Twenty-four covers a screen of cards several
 * times over, so scrolling back does not refetch. Three loaders because each
 * image is a separate TLS handshake to the CDN and the cost is almost all
 * round-trip latency — serially, a screen of eight avatars is several seconds —
 * but kept to three rather than more because the app runs *two* of these caches,
 * one per surface, and every thread here is a thread the session worker and the
 * frame loop are competing with on three cores.
 */
#define MURMUR_IMAGECACHE_ENTRIES 24
#define MURMUR_IMAGECACHE_LOADERS 3

/*
 * The viewer's cache: a full-size image is looked at one at a time, so two
 * entries cover paging left and right through a post's pictures without a
 * refetch, and one loader is enough — the viewer is opened deliberately, not
 * scrolled past, so a moment's wait for the one image being looked at is the
 * expected experience rather than a regression.
 */
#define MURMUR_IMAGECACHE_VIEWER_ENTRIES 2
#define MURMUR_IMAGECACHE_VIEWER_LOADERS 1

/* Colibri's signed media links run to about 600 bytes. */
#define MURMUR_IMAGECACHE_URL_MAX 1024

typedef enum {
   /* Preserve aspect ratio; the longest edge becomes max_dimension. */
   MURMUR_IMAGE_FIT_CONTAIN = 0,
   /* Centre-crop to a square, then mask to a circle — how avatars are drawn. */
   MURMUR_IMAGE_FIT_CIRCLE,
} murmur_image_fit;

typedef struct murmur_imagecache murmur_imagecache;

/*
 * Bring up the decoders and the HTTP client this module needs, once, before any
 * cache is created. `ca_path` is the bundled trust store — the same one the
 * session uses, since an avatar fetch is as much a TLS connection as an XRPC
 * call is.
 *
 * Returns false when images cannot work at all. Not fatal: the app runs without
 * them and every card falls back to its lettered placeholder.
 */
bool murmur_images_init(const char *ca_path);
void murmur_images_shutdown(void);

/*
 * `max_dimension` is the longest edge an image is scaled to before upload.
 * 64 suits avatars; a thumbnail strip would want more. Images already smaller
 * than it are left alone rather than upscaled.
 *
 * Returns NULL if no loader thread could start — callers should treat that as
 * "no images" rather than as fatal, exactly as the app already does for the
 * other optional pieces.
 */
murmur_imagecache *murmur_imagecache_create(int max_dimension,
                                            murmur_image_fit fit);

/*
 * As murmur_imagecache_create, with the slot and loader counts set by the
 * caller. The counts are capped at MURMUR_IMAGECACHE_ENTRIES and
 * MURMUR_IMAGECACHE_LOADERS; the fixed arrays are sized by those constants
 * and a cache that claimed more would write past them.
 */
murmur_imagecache *murmur_imagecache_create_sized(int max_dimension,
                                                  murmur_image_fit fit,
                                                  int entries, int loaders);
void murmur_imagecache_destroy(murmur_imagecache *cache);

/*
 * The texture for the image `key` names, or NULL if it is not ready — which
 * covers "never asked", "still loading" and "failed". Requests a load from
 * `url` on a miss.
 *
 * `key` is what the image is and `url` where to fetch it today. They differ
 * for Colibri media: the AppView re-signs a link every 15 minutes, so the url
 * changes while the image does not, and a cache keyed on the url would fetch
 * the same picture again after every refresh. Pass the url as the key when
 * there is nothing better. A failed entry is tried again only when it is asked
 * for under a different url (a freshly signed link after an expired one), so a
 * dead link is never retried in a loop.
 *
 * `renderer_owner` is the render context the texture belongs to. A texture
 * cannot be shared between the TV and GamePad renderers, so a cache serves one
 * surface; asking with a different one is a programming error and is refused.
 *
 * Main thread only.
 */
SDL_Texture *murmur_imagecache_get(murmur_imagecache *cache,
                                   murmur_render *renderer_owner, const char *key,
                                   const char *url, int *out_w, int *out_h);

/* Hand the cache an image already decoded, as if a loader had fetched it:
 * it becomes a texture on the next pump. Takes `surface` (ARGB8888) whatever
 * the outcome. For the mockup harness and tests, which have no network.
 * Main thread only. */
bool murmur_imagecache_put(murmur_imagecache *cache, const char *key, SDL_Surface *surface);

/* Whether the image `key` names failed to load under the url it was last
 * asked for. Lets a caller show "could not load" instead of a frame that
 * waits forever. Main thread only. */
bool murmur_imagecache_failed(murmur_imagecache *cache, const char *key);

/*
 * Upload whatever the loaders finished. Call once per frame before drawing.
 * Bounded per call so a burst of arrivals cannot spike a frame.
 *
 * Main thread only.
 */
void murmur_imagecache_pump(murmur_imagecache *cache, murmur_render *owner);

/*
 * Drop every texture and abandon every load in flight. Required when the app
 * loses the foreground: textures do not survive a GX2 context release
 * (AGENTS.md §10), so anything cached against the old one has to go.
 *
 * Main thread only.
 */
void murmur_imagecache_flush(murmur_imagecache *cache);

/* Counters for the diagnostics line. Any out pointer may be NULL. */
void murmur_imagecache_stats(murmur_imagecache *cache, int *out_ready,
                             int *out_loading, int *out_failed);

/*
 * False on a build without SDL2_image, where decoding is compiled out and every
 * load fails. Lets a caller skip the avatar column entirely rather than show a
 * screen of placeholders that will never resolve.
 */
bool murmur_imagecache_supported(void);

/* --- scaling, exposed so it can be tested --- */

/* The largest `src_w` x `src_h` rectangle that fits `box_w` x `box_h`, ratio
 * kept, at least 1 x 1. Zeros when any input is not positive. */
void murmur_image_contain_fit(int box_w, int box_h, int src_w, int src_h, int *out_w, int *out_h);

/* The centred part of a `src_w` x `src_h` image with the box's ratio, which
 * drawn into the box fills it (CSS object-fit: cover, as Colibri's grid
 * cells are). All zeros when any input is not positive. */
void murmur_image_cover_crop(int box_w, int box_h, int src_w, int src_h, SDL_Rect *out_src);

/*
 * Work out the source crop and the destination size for `fit`. Split out
 * because it is all the arithmetic that can be wrong without being obviously
 * wrong: an off-by-one crop or a truncated aspect ratio looks plausible on a
 * screenshot and is only visible when you check the numbers.
 *
 * Never upscales: a source already inside `max_dimension` comes back at its
 * own size.
 */
void murmur_image_fit_rects(murmur_image_fit fit, int max_dimension, int src_w,
                            int src_h, SDL_Rect *out_src, int *out_dst_w,
                            int *out_dst_h);

/*
 * Crop, area-average downscale and (for CIRCLE) alpha-mask `src` into a new
 * ARGB8888 surface. Does not take ownership; returns NULL on failure.
 *
 * Runs on a loader thread in normal use — it touches no renderer.
 */
SDL_Surface *murmur_image_resample(SDL_Surface *src, int max_dimension,
                                   murmur_image_fit fit);

#ifdef __cplusplus
}
#endif
