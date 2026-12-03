#pragma once

/*
 * A list of tiles, each a name with an optional caption under it: what the
 * Spaces and channel screens both draw. The rows come from a callback so the
 * screens keep their own data; the listnav keeps selection, scroll and touch,
 * as it does for every Cobalt list screen.
 *
 * Draw-only. A screen calls murmur_listnav_move/follow in its update as usual
 * and this in its draw, between the page title and nothing else -- it draws
 * the footer hints itself, from `hint`.
 */

#include "ui/listnav.h"
#include "ui/render.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   const char *name;     /* body face, one line */
   const char *tag;      /* caption face after the name, or "" */
   const char *caption;  /* caption face under the name, or "" */
   bool dim;             /* drawn as unavailable */
} murmur_row;

typedef void (*murmur_row_fn)(int index, murmur_row *out, void *userdata);

void murmur_rowlist_draw(murmur_render *r, murmur_surface_id surface, murmur_listnav *nav,
                         int count, murmur_row_fn row, void *userdata, bool busy,
                         const char *empty, const char *empty_detail, const char *hint);

#ifdef __cplusplus
}
#endif
