#include "ui/rowlist.h"

#include "ui/theme.h"

#include <string.h>

/* Every row is the same height: a name line and a caption line. A list whose
 * rows changed height with their content would jump as it scrolled. */
static int
row_height(murmur_render *r, const murmur_metrics *m)
{
   return m->pad_tile + murmur_font_line_height(r, MURMUR_FONT_BODY) + m->line_gap +
          murmur_font_line_height(r, MURMUR_FONT_CAPTION) + m->pad_tile;
}

static void
draw_row(murmur_render *r, const murmur_row *row, const SDL_Rect *rect, bool focused,
         const murmur_metrics *m)
{
   murmur_draw_tile(r, rect, focused ? 1.0f : 0.0f);

   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int left = rect->x + m->pad_tile;
   const int right = rect->x + rect->w - m->pad_tile;
   const bool has_caption = row->caption && row->caption[0];
   const int content_h = body_h + (has_caption ? caption_h + m->line_gap : 0);
   int y = rect->y + (rect->h - content_h) / 2;
   const SDL_Color text = row->dim ? MURMUR_COLOUR_TEXT_DIM : MURMUR_COLOUR_TEXT;

   /* The tag is measured first so the name is fitted to the room it leaves. */
   const char *tag = row->tag ? row->tag : "";
   int tag_w = 0;
   if (tag[0]) {
      murmur_text_size(r, MURMUR_FONT_CAPTION, tag, &tag_w, NULL);
   }
   const int name_room = (right - left) - (tag[0] ? tag_w + m->pad_tile / 2 : 0);
   const int name_w = murmur_draw_text_fitted(r, MURMUR_FONT_BODY, row->name ? row->name : "",
                                              left, y, name_room, text);
   if (tag[0]) {
      const int tag_x = left + name_w + m->pad_tile / 2;
      if (tag_x + tag_w < right) {
         murmur_draw_text(r, MURMUR_FONT_CAPTION, tag, tag_x, y + (body_h - caption_h) / 2,
                          MURMUR_COLOUR_TEXT_DIM);
      }
   }
   y += body_h + m->line_gap;

   if (has_caption) {
      murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, row->caption, left, y, right - left, 1,
                               MURMUR_COLOUR_TEXT_DIM);
   }
}

void
murmur_rowlist_draw(murmur_render *r, murmur_surface_id surface, murmur_listnav *nav, int count,
                    murmur_row_fn row_fn, void *userdata, bool busy, const char *empty,
                    const char *empty_detail, const char *hint)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   const int top = murmur_content_top(r);
   const int bottom = murmur_content_bottom(r);
   const bool touchable = (surface == MURMUR_SURFACE_DRC);

   murmur_listnav_draw_begin(nav, touchable);

   if (count <= 0) {
      murmur_draw_empty_state(r, top, bottom, busy ? "Loading..." : empty,
                              busy ? "" : empty_detail);
      murmur_listnav_draw_empty(nav, touchable);
      murmur_draw_hints(r, busy ? "Working..." : hint);
      return;
   }

   const int gap = m->gap / 2;
   const int h = row_height(r, m);
   int y = top;
   int last_fitted = nav->scroll;

   for (int i = nav->scroll; i < count; i++) {
      if (y + h > bottom && i > nav->scroll) {
         break;
      }
      murmur_row row;
      memset(&row, 0, sizeof row);
      row_fn(i, &row, userdata);

      SDL_Rect rect = { m->pad_edge, y, m->width - 2 * m->pad_edge, h };
      draw_row(r, &row, &rect, i == nav->selected, m);
      murmur_listnav_draw_add(nav, touchable, &rect, i);

      last_fitted = i;
      y += h + gap;
   }

   murmur_listnav_draw_end(nav, touchable, last_fitted);
   murmur_draw_hints(r, busy ? "Working..." : hint);
}
