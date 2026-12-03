#pragma once

/*
 * One Space's channels, as a flat list (community.listChannels; categories
 * are not drawn in v0.1). A opens a text channel. Voice channels are listed
 * so the Space reads as it does in Colibri, but cannot be opened: voice is
 * out of scope.
 */

#include "atproto/colibri.h"
#include "input/input.h"
#include "ui/listnav.h"
#include "ui/render.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
   MURMUR_CHANNELS_STAY = 0,
   MURMUR_CHANNELS_BACK,
   MURMUR_CHANNELS_OPEN,     /* view->chosen is the channel to open */
   MURMUR_CHANNELS_REFRESH,
} murmur_channels_action;

typedef struct {
   murmur_listnav nav;
   char space_name[MURMUR_NAME_MAX];
   char space_did[MURMUR_ACTOR_DID_MAX];
   murmur_channel chosen;
} murmur_channels_view;

void murmur_channels_view_init(murmur_channels_view *view);
/* Start showing `space` from the top. */
void murmur_channels_view_open(murmur_channels_view *view, const murmur_space *space);

murmur_channels_action murmur_channels_view_update(murmur_channels_view *view,
                                                   const murmur_channel_list *list,
                                                   const murmur_input *in);
void murmur_channels_view_draw(murmur_channels_view *view, const murmur_channel_list *list,
                               murmur_render *r, murmur_surface_id surface);

#ifdef __cplusplus
}
#endif
