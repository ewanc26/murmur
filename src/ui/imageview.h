#pragma once

/*
 * The full-size image viewer: an overlay drawn over whatever screen opened
 * it, on both surfaces. Carried over from Cobalt's ui/imageview.
 *
 * It holds a copy of the message's pictures rather than a pointer into the
 * worker's message list, so a refresh cannot rewrite them out from under the
 * person looking at them; the copy carries the links signed when the list
 * was fetched. Opening the viewer is also the reveal step Colibri gives a
 * spoiler: what the person asked to see is shown.
 *
 * The image is drawn contain-fitted into the surface, centred, at the ratio
 * the AppView declared until the texture arrives. The author's alt text is
 * drawn beneath it; "2 of 4" sits in the corner when there are several.
 */

#include "atproto/colibri.h"
#include "input/input.h"
#include "ui/render.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   bool open;

   /* Copied at open time; see the file comment. Images and GIFs only. */
   murmur_attachment images[MURMUR_ATTACHMENTS_MAX];
   int image_count;
   int index;

   /* Touch: any tap closes, as in Cobalt. Left/Right on the D-pad cycle. */
   SDL_Rect hit_close;
   bool hit_valid;
} murmur_imageview;

/* The pictures among a message's attachments (images and GIFs, with a link). */
int murmur_imageview_count(const murmur_message *msg);

/* Opens on the message's first picture. A no-op when it has none, so callers
 * do not each have to check. */
void murmur_imageview_open(murmur_imageview *view, const murmur_message *msg);
void murmur_imageview_close(murmur_imageview *view);

/* Returns true when the viewer consumed the input this frame; the screen
 * underneath must not also act on it. */
bool murmur_imageview_update(murmur_imageview *view, const murmur_input *in);

void murmur_imageview_draw(murmur_imageview *view, murmur_render *r);

/* The cache key and the link for a picture's rendition `variant`
 * ("thumbnail" inline, "timeline" in the viewer). False when it has no link
 * (loaded from the SD cache, so the fetch has not brought one yet). */
bool murmur_media_source(const murmur_attachment *a, const char *variant, char *key,
                         size_t key_cap, char *url, size_t url_cap);

#ifdef __cplusplus
}
#endif
