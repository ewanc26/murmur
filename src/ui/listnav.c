#include "ui/listnav.h"

#include <string.h>

void
murmur_list_clamp(int *selected, int *scroll, int count)
{
   if (!selected || !scroll) {
      return;
   }

   if (count <= 0) {
      *selected = -1;
      *scroll = 0;
      return;
   }

   if (*selected >= count) {
      *selected = count - 1;
   }
   if (*selected < 0) {
      *selected = 0;
   }

   /* Scrolled past the end: go back to the top rather than to the last row.
    * Landing mid-list after a refresh would be more disorienting than
    * starting again from the beginning of new content. */
   if (*scroll >= count || *scroll < 0) {
      *scroll = 0;
   }
   if (*scroll > *selected) {
      *scroll = *selected;
   }
}

void
murmur_listnav_init(murmur_listnav *nav)
{
   if (!nav) {
      return;
   }
   memset(nav, 0, sizeof(*nav));
   nav->last_visible = -1;
}

void
murmur_listnav_rewind(murmur_listnav *nav)
{
   if (!nav) {
      return;
   }
   nav->selected = 0;
   nav->scroll = 0;
   nav->last_visible = -1;
}

void
murmur_listnav_restore(murmur_listnav *nav, int selected, int scroll)
{
   if (!nav) {
      return;
   }
   if (selected < 0) {
      selected = 0;
   }
   if (scroll < 0) {
      scroll = 0;
   }
   if (scroll > selected) {
      scroll = selected;
   }
   nav->selected = selected;
   nav->scroll = scroll;
   nav->last_visible = -1;
}

int
murmur_listnav_move(murmur_listnav *nav, const murmur_input *in, int count)
{
   int tapped = -1;

   if (!nav || !in || count <= 0) {
      return -1;
   }

   murmur_list_clamp(&nav->selected, &nav->scroll, count);
   murmur_input_drag_list(in, &nav->selected, count, nav->hit_valid ? nav->hit : NULL,
                          nav->hit_count);

   if (murmur_input_pressed(in, MURMUR_BTN_DOWN) && nav->selected < count - 1) {
      nav->selected++;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_UP) && nav->selected > 0) {
      nav->selected--;
   }

   if (nav->hit_valid && in->touch_ended) {
      for (int i = 0; i < nav->hit_count; i++) {
         if (murmur_input_tapped(in, &nav->hit[i])) {
            nav->selected = nav->hit_index[i];
            tapped = nav->hit_index[i];
            break;
         }
      }
   }
   return tapped;
}

void
murmur_listnav_follow(murmur_listnav *nav)
{
   if (!nav) {
      return;
   }
   if (nav->selected < nav->scroll) {
      nav->scroll = nav->selected;
   } else if (nav->last_visible >= 0 && nav->selected > nav->last_visible) {
      nav->scroll += nav->selected - nav->last_visible;
   }
   if (nav->scroll > nav->selected) {
      nav->scroll = nav->selected;
   }
   if (nav->scroll < 0) {
      nav->scroll = 0;
   }
}

void
murmur_listnav_draw_begin(murmur_listnav *nav, bool touchable)
{
   if (nav && touchable) {
      nav->hit_count = 0;
   }
}

void
murmur_listnav_draw_add(murmur_listnav *nav, bool touchable, const SDL_Rect *rect, int index)
{
   if (nav && touchable && rect && nav->hit_count < MURMUR_LISTNAV_MAX) {
      nav->hit[nav->hit_count] = *rect;
      nav->hit_index[nav->hit_count] = index;
      nav->hit_count++;
   }
}

void
murmur_listnav_draw_end(murmur_listnav *nav, bool touchable, int last_fitted)
{
   if (nav && touchable) {
      nav->hit_valid = true;
      nav->last_visible = last_fitted;
   }
}

void
murmur_listnav_draw_empty(murmur_listnav *nav, bool touchable)
{
   if (nav && touchable) {
      nav->last_visible = -1;
   }
}
