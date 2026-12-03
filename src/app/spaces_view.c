#include "app/spaces_view.h"

#include "atproto/session.h"
#include "ui/rowlist.h"
#include "util/log.h"

#include <stdio.h>
#include <string.h>

void
murmur_spaces_view_init(murmur_spaces_view *view)
{
   if (view) {
      memset(view, 0, sizeof(*view));
      murmur_listnav_init(&view->nav);
   }
}

void
murmur_spaces_view_rewind(murmur_spaces_view *view)
{
   if (view) {
      murmur_listnav_rewind(&view->nav);
   }
}

murmur_spaces_action
murmur_spaces_view_update(murmur_spaces_view *view, const murmur_space_list *list,
                          const murmur_input *in)
{
   if (!view || !list || !in) {
      return MURMUR_SPACES_STAY;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
      return MURMUR_SPACES_BACK;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_MENU)) {
      return MURMUR_SPACES_REFRESH;
   }

   murmur_listnav_move(&view->nav, in, list->count);
   murmur_listnav_follow(&view->nav);

   /* A tap only selects, as on every list screen; A opens. */
   if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM) && view->nav.selected >= 0 &&
       view->nav.selected < list->count) {
      const murmur_space *space = &list->items[view->nav.selected];
      if (space->unavailable) {
         MURMUR_LOGI("spaces: %s is unreachable, not opening", space->did);
         return MURMUR_SPACES_STAY;
      }
      view->chosen = *space;
      return MURMUR_SPACES_OPEN;
   }
   return MURMUR_SPACES_STAY;
}

static void
space_row(int index, murmur_row *out, void *userdata)
{
   const murmur_space_list *list = (const murmur_space_list *) userdata;
   const murmur_space *s = &list->items[index];
   out->name = s->name;
   out->tag = s->handle[0] ? s->handle : "";
   out->caption = s->unavailable ? "Its server did not answer. Try again later." : "";
   out->dim = s->unavailable;
   /* The Space's initial on a tint of its own, so a list of them reads as
    * different places at a glance. */
   out->badge = true;
   out->badge_seed = s->did;
}

void
murmur_spaces_view_draw(murmur_spaces_view *view, const murmur_space_list *list,
                        murmur_render *r, murmur_surface_id surface)
{
   if (!view || !list || !r) {
      return;
   }
   char subtitle[96];
   if (list->count > 0) {
      snprintf(subtitle, sizeof subtitle, "%d Space%s", list->count,
               list->count == 1 ? "" : "s");
   } else {
      snprintf(subtitle, sizeof subtitle, "%s", murmur_session_handle());
   }
   murmur_draw_page_title(r, "Spaces", subtitle);

   murmur_rowlist_draw(r, surface, &view->nav, list->count, space_row, (void *) list,
                       murmur_session_busy(), "No Spaces yet",
                       "Join a Space in Colibri, then press + to refresh.",
                       "A: open   +: refresh", "+: refresh");
}
