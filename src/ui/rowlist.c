#include "ui/rowlist.h"

#include "ui/theme.h"

#include <stdio.h>
#include <string.h>

/* Every row is the same height: a name line and a caption line. A list whose
 * rows changed height with their content would jump as it scrolled. */
static int
row_height(murmur_render *r, const murmur_metrics *m)
{
   return m->pad_tile + murmur_font_line_height(r, MURMUR_FONT_BODY) + m->line_gap +
          murmur_font_line_height(r, MURMUR_FONT_CAPTION) + m->pad_tile;
}

/* Six muted hues, as Cobalt tints its avatar placeholders: distinct enough to
 * tell rows apart, never brighter than the palette around them. */
static SDL_Color
badge_tint(const char *seed)
{
   /* No seed (a channel): the quiet chip colour, not the accent, which
    * means "selected" and would make every row look half chosen. */
   if (!seed || !seed[0]) {
      return MURMUR_COLOUR_CHIP;
   }
   uint32_t h = 2166136261u;
   for (const char *p = seed; *p; p++) {
      h ^= (unsigned char) *p;
      h *= 16777619u;
   }
   return MURMUR_BADGE_TINTS[h % MURMUR_BADGE_TINT_COUNT];
}

/* The first UTF-8 character of `s`, so a name starting with an accented
 * letter or a CJK character is not cut mid-sequence. */
static bool
first_char(const char *s, char *out, size_t cap)
{
   if (!s || !s[0] || cap < 5) {
      return false;
   }
   const unsigned char c = (unsigned char) s[0];
   size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
   for (size_t i = 1; i < n; i++) {
      if (((unsigned char) s[i] & 0xC0) != 0x80) {
         n = 1;
         break;
      }
   }
   memcpy(out, s, n);
   out[n] = '\0';
   if (n == 1 && out[0] >= 'a' && out[0] <= 'z') {
      out[0] = (char) (out[0] - 'a' + 'A');
   }
   return true;
}

/* Returns the width taken, badge plus the space after it. */
static int
draw_badge(murmur_render *r, const murmur_row *row, const SDL_Rect *rect, const murmur_metrics *m)
{
   const int side = rect->h - 2 * m->pad_tile;
   if (!row->badge || side < 16) {
      return 0;
   }
   const SDL_Rect box = { rect->x + m->pad_tile, rect->y + m->pad_tile, side, side };
   SDL_Color tint = badge_tint(row->badge_seed);
   if (row->dim) {
      tint.a = 0x70;
   }
   /* The tile radius, which is what the corner texture is built at: a larger
    * one would stretch it, and the edge would step. */
   murmur_fill_rounded_rect(r, &box, m->tile_radius, tint);

   const SDL_Color ink = (row->badge_seed && row->badge_seed[0]) ? MURMUR_COLOUR_BADGE_INK
                                                                 : MURMUR_COLOUR_TEXT_DIM;
   char letter[8];
   const char *glyph = row->badge_icon;
   murmur_font_id font = MURMUR_FONT_ICON_MEDIUM;
   if (!glyph) {
      if (!first_char(row->name, letter, sizeof letter)) {
         return side + m->pad_tile;
      }
      glyph = letter;
      font = side >= 2 * murmur_font_line_height(r, MURMUR_FONT_BODY) ? MURMUR_FONT_HEADING
                                                                      : MURMUR_FONT_BODY;
   }
   int w = 0, h = 0;
   murmur_text_size(r, font, glyph, &w, &h);
   murmur_draw_text(r, font, glyph, box.x + (side - w) / 2, box.y + (side - h) / 2, ink);
   return side + m->pad_tile;
}

/* Draws the unread marker at the right edge and returns the width it took,
 * gap included, or 0 when there is none. */
static int
draw_marker(murmur_render *r, const murmur_row *row, const SDL_Rect *rect,
            const murmur_metrics *m, int caption_h)
{
   if (!row->unread && row->mentions <= 0) {
      return 0;
   }
   const int cy = rect->y + rect->h / 2;
   const int right = rect->x + rect->w - m->pad_tile;
   if (row->mentions > 0) {
      char count[8];
      snprintf(count, sizeof count, "%d", row->mentions > 99 ? 99 : row->mentions);
      int text_w = 0;
      murmur_text_size(r, MURMUR_FONT_CAPTION, count, &text_w, NULL);
      const int h = caption_h + m->line_gap;
      const int w = text_w + h / 2 > h ? text_w + h / 2 : h;
      const SDL_Rect chip = { right - w, cy - h / 2, w, h };
      murmur_fill_rounded_rect(r, &chip, h / 2, MURMUR_COLOUR_TEXT);
      murmur_draw_text(r, MURMUR_FONT_CAPTION, count, chip.x + (w - text_w) / 2,
                       chip.y + (h - caption_h) / 2, MURMUR_COLOUR_TILE);
      return w + m->pad_tile / 2;
   }
   const int d = caption_h / 2 > 6 ? caption_h / 2 : 6;
   const SDL_Rect dot = { right - d, cy - d / 2, d, d };
   murmur_fill_rounded_rect(r, &dot, d / 2, MURMUR_COLOUR_TEXT);
   return d + m->pad_tile / 2;
}

static void
draw_row(murmur_render *r, const murmur_row *row, const SDL_Rect *rect, bool focused,
         const murmur_metrics *m)
{
   murmur_draw_tile(r, rect, focused ? 1.0f : 0.0f);

   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int left = rect->x + m->pad_tile + draw_badge(r, row, rect, m);
   const int right = rect->x + rect->w - m->pad_tile -
                     draw_marker(r, row, rect, m, caption_h);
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
                    const char *empty_detail, const char *hint, const char *empty_hint)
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
      /* An empty list offers only what still works on it: "A: open" with
       * nothing to open is a prompt that does nothing. */
      murmur_draw_hints(r, busy ? "Working..." : empty_hint);
      return;
   }

   const int gap = m->gap / 2;
   const int h = row_height(r, m);
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int heading_h = caption_h + gap;
   int y = top;
   int last_fitted = nav->scroll;

   /* The heading of the row above the first on screen, so a heading is drawn
    * where a section starts and at the top, not above every row. */
   const char *above = NULL;
   if (nav->scroll > 0) {
      murmur_row prev;
      memset(&prev, 0, sizeof prev);
      row_fn(nav->scroll - 1, &prev, userdata);
      above = prev.section;
   }

   for (int i = nav->scroll; i < count; i++) {
      murmur_row row;
      memset(&row, 0, sizeof row);
      row_fn(i, &row, userdata);

      const bool has_section = row.section && row.section[0];
      const bool heading = has_section &&
                           (i == nav->scroll || !above || strcmp(above, row.section) != 0);
      const int need = (heading ? heading_h : 0) + h;
      if (y + need > bottom && i > nav->scroll) {
         break;
      }
      above = row.section;
      if (heading) {
         murmur_draw_text_fitted(r, MURMUR_FONT_CAPTION, row.section, m->pad_edge + m->pad_tile,
                                 y, m->width - 2 * (m->pad_edge + m->pad_tile),
                                 MURMUR_COLOUR_TEXT_DIM);
         y += heading_h;
      }

      SDL_Rect rect = { m->pad_edge, y, m->width - 2 * m->pad_edge, h };
      draw_row(r, &row, &rect, i == nav->selected, m);
      murmur_listnav_draw_add(nav, touchable, &rect, i);

      last_fitted = i;
      y += h + gap;
   }

   murmur_listnav_draw_end(nav, touchable, last_fitted);
   murmur_draw_hints(r, busy ? "Working..." : hint);
}
