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

   /* A rounded badge at the left of the row, the way the Wii U Menu gives
    * every tile an icon. `badge_icon` is a MURMUR_ICON_* glyph; without one
    * the first character of `name` is drawn instead. `badge_seed` picks a
    * stable tint (a Space's DID), so a column of Spaces is not one colour;
    * NULL uses the quiet chip colour. No badge is drawn when `badge` is false. */
   bool badge;
   const char *badge_icon;
   const char *badge_seed;

   /* A heading the row sits under (a channel's category), or NULL/"" for
    * none. It is drawn above the first row of a run with the same heading,
    * and above the first row on screen, so a scrolled list still says which
    * section it is in. Rows with one heading must be adjacent. */
   const char *section;

   /* A marker at the row's right edge: a dot for unread messages, and a
    * count of unread mentions in a chip. Both use the text colours, never
    * the accent, which means selected. Nothing is drawn when neither is set. */
   bool unread;
   int mentions;
} murmur_row;

typedef void (*murmur_row_fn)(int index, murmur_row *out, void *userdata);

void murmur_rowlist_draw(murmur_render *r, murmur_surface_id surface, murmur_listnav *nav,
                         int count, murmur_row_fn row, void *userdata, bool busy,
                         const char *empty, const char *empty_detail, const char *hint,
                         const char *empty_hint);

#ifdef __cplusplus
}
#endif
