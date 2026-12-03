#pragma once

/*
 * The Spaces list: every Colibri Space the account has joined, in the order
 * the person keeps them in Colibri's sidebar. A opens a Space's channels,
 * + refreshes. A Space whose AppView did not answer is listed, dimmed, and
 * cannot be opened.
 */

#include "atproto/colibri.h"
#include "input/input.h"
#include "ui/listnav.h"
#include "ui/render.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
   MURMUR_SPACES_STAY = 0,
   MURMUR_SPACES_BACK,
   MURMUR_SPACES_OPEN,      /* view->chosen is the Space to open */
   MURMUR_SPACES_REFRESH,
} murmur_spaces_action;

typedef struct {
   murmur_listnav nav;
   murmur_space chosen;
} murmur_spaces_view;

void murmur_spaces_view_init(murmur_spaces_view *view);
void murmur_spaces_view_rewind(murmur_spaces_view *view);

/* `list` is the session's, read under the session lock. */
murmur_spaces_action murmur_spaces_view_update(murmur_spaces_view *view,
                                               const murmur_space_list *list,
                                               const murmur_input *in);
void murmur_spaces_view_draw(murmur_spaces_view *view, const murmur_space_list *list,
                             murmur_render *r, murmur_surface_id surface);

#ifdef __cplusplus
}
#endif
