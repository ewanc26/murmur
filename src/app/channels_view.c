#include "app/channels_view.h"

#include "atproto/session.h"
#include "ui/rowlist.h"
#include "util/log.h"

#include <stdio.h>
#include <string.h>

void
murmur_channels_view_init(murmur_channels_view *view)
{
   if (view) {
      memset(view, 0, sizeof(*view));
      murmur_listnav_init(&view->nav);
   }
}

void
murmur_channels_view_open(murmur_channels_view *view, const murmur_space *space)
{
   if (!view || !space) {
      return;
   }
   murmur_listnav_rewind(&view->nav);
   snprintf(view->space_name, sizeof view->space_name, "%s", space->name);
   snprintf(view->space_did, sizeof view->space_did, "%s", space->did);
}

/* The list on screen is this Space's, not a cached one still being replaced. */
static int
visible_count(const murmur_channels_view *view, const murmur_channel_list *list)
{
   return strcmp(list->community, view->space_did) == 0 ? list->count : 0;
}

murmur_channels_action
murmur_channels_view_update(murmur_channels_view *view, const murmur_channel_list *list,
                            const murmur_input *in)
{
   if (!view || !list || !in) {
      return MURMUR_CHANNELS_STAY;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
      return MURMUR_CHANNELS_BACK;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_MENU)) {
      return MURMUR_CHANNELS_REFRESH;
   }

   const int count = visible_count(view, list);
   murmur_listnav_move(&view->nav, in, count);
   murmur_listnav_follow(&view->nav);

   if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM) && view->nav.selected >= 0 &&
       view->nav.selected < count) {
      const murmur_channel *channel = &list->items[view->nav.selected];
      if (!channel->text) {
         MURMUR_LOGI("channels: %s is not a text channel", channel->name);
         return MURMUR_CHANNELS_STAY;
      }
      view->chosen = *channel;
      return MURMUR_CHANNELS_OPEN;
   }
   return MURMUR_CHANNELS_STAY;
}

static void
channel_row(int index, murmur_row *out, void *userdata)
{
   const murmur_channel_list *list = (const murmur_channel_list *) userdata;
   const murmur_channel *c = &list->items[index];
   out->name = c->name;
   /* A voice channel is named as such; an unread text channel is marked New.
    * Amber stays for selection, so the mark is plain text. */
   out->tag = !c->text ? "Voice" : (c->unread ? "New" : "");
   out->caption = c->text ? c->topic : "Voice channels are not supported yet.";
   out->dim = !c->text;
   out->badge = true;
   out->badge_icon = c->text ? MURMUR_ICON_HASH : MURMUR_ICON_USERS;
   out->section = c->category;
}

void
murmur_channels_view_draw(murmur_channels_view *view, const murmur_channel_list *list,
                          murmur_render *r, murmur_surface_id surface)
{
   if (!view || !list || !r) {
      return;
   }
   murmur_draw_page_title(r, view->space_name[0] ? view->space_name : "Channels", "Channels");
   murmur_rowlist_draw(r, surface, &view->nav, visible_count(view, list), channel_row,
                       (void *) list, murmur_session_busy(), "No channels",
                       "This Space has no channels you can see.", "A: open   +: refresh",
                       "+: refresh");
}
