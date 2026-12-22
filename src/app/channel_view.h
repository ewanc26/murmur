#pragma once

/*
 * One text channel: its messages, newest at the bottom, each with its
 * author's name and handle and how long ago it was sent, and under the text
 * its media as Colibri lays it out: a forward's source and text, pictures in
 * a grid, a chip for each other file, and a link preview card. Up and Down
 * move back through the messages held. A opens the keyboard on the draft; Y
 * sends it, and a draft that fails to send stays to try again. X, or a tap on
 * a picture, opens the viewer on the lowest message on screen that has
 * pictures. + refreshes.
 *
 * Cobalt's direct-message conversation screen (app/chat_thread.c) is the
 * model, cut down: no groups, no join requests, and everyone's messages on
 * the left, because a channel is many people rather than two.
 */

#include "app/readmark.h"
#include "atproto/colibri.h"
#include "input/input.h"
#include "ui/keyboard.h"
#include "ui/render.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
   MURMUR_CHANNEL_STAY = 0,
   MURMUR_CHANNEL_BACK,
   MURMUR_CHANNEL_SEND,      /* view->draft is ready to go to view->channel */
   MURMUR_CHANNEL_REFRESH,
   MURMUR_CHANNEL_VIEW,      /* open the viewer on list->items[view->view_index] */
} murmur_channel_action;

/* Picture tiles the GamePad remembers for touch, a screen's worth. */
#define MURMUR_CHANNEL_HITS_MAX 16

typedef struct {
   char channel[MURMUR_SPACE_REF_MAX];
   char title[MURMUR_NAME_MAX + 1];  /* "#general" */
   char subtitle[MURMUR_NAME_MAX];   /* the Space */
   int offset;    /* messages skipped from the newest end; 0 shows the newest */

   /* The message being written. It survives a failed send, and is cleared
    * only once Colibri has taken it. */
   char draft[MURMUR_MESSAGE_TEXT_MAX];
   murmur_keyboard kb;
   bool typing;

   /* The lowest message drawn with pictures, which X opens; -1 for none.
    * Set by the last draw, so it is what is on screen. */
   int view_index;
   /* The placement of the newest message the last TV draw showed, taken by the
    * app each frame, and how long it has been there. */
   char seen[MURMUR_RKEY_MAX];
   murmur_readmark read;
   /* Picture tiles drawn on the GamePad, for a tap to open, and which
    * message each belongs to. */
   SDL_Rect hits[MURMUR_CHANNEL_HITS_MAX];
   int hit_index[MURMUR_CHANNEL_HITS_MAX];
   int hit_count;
} murmur_channel_view;

/* One line naming what a message carries ("2 pictures, 1 file"), for where
 * the media itself is not drawn. Empty when it carries nothing. */
void murmur_channel_media_summary(const murmur_message *msg, char *out, size_t cap);

void murmur_channel_view_init(murmur_channel_view *view);

/* Start showing a channel from its newest messages. A draft written for
 * another channel is dropped, so it can only go where it was written. */
void murmur_channel_view_open(murmur_channel_view *view, const murmur_channel *channel,
                              const char *space_name);

/* The draft went out: clear it. */
void murmur_channel_view_sent(murmur_channel_view *view);

/* `list` is the session's, read under the session lock. `me` is the
 * signed-in account's DID, so its own messages can be marked. */
murmur_channel_action murmur_channel_view_update(murmur_channel_view *view,
                                                 const murmur_message_list *list,
                                                 const murmur_input *in, bool busy);
void murmur_channel_view_draw(murmur_channel_view *view, const murmur_message_list *list,
                              const char *me, murmur_render *r, murmur_surface_id surface);

#ifdef __cplusplus
}
#endif
