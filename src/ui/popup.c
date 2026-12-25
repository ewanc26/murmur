#include "ui/popup.h"
#include "ui/theme.h"

#include <stdio.h>
#include <string.h>

static void
copy_utf8(char *out, size_t size, const char *src)
{
   if (!src) {
      src = "";
   }
   size_t len = strlen(src);
   if (len >= size) {
      len = size - 1;
      while (len > 0 && ((unsigned char) src[len] & 0xC0) == 0x80) {
         len--;
      }
   }
   memcpy(out, src, len);
   out[len] = '\0';
}

void
murmur_popup_open(murmur_popup *p, const char *title)
{
   memset(p, 0, sizeof(*p));
   p->open = true;
   copy_utf8(p->title, sizeof(p->title), title);
}

void
murmur_popup_add(murmur_popup *p, murmur_popup_kind kind, const char *label,
                 const char *arg)
{
   if (p->count >= MURMUR_POPUP_MAX) {
      return;
   }
   murmur_popup_item *it = &p->items[p->count++];
   it->kind = kind;
   copy_utf8(it->label, sizeof(it->label), label);
   copy_utf8(it->arg, sizeof(it->arg), arg);
}

void
murmur_popup_close(murmur_popup *p)
{
   p->open = false;
   p->hit_valid = false;
}

int
murmur_popup_update(murmur_popup *p, const murmur_input *in)
{
   if (!p->open) {
      return -1;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
      murmur_popup_close(p);
      return -2;
   }
   if (p->count == 0) {
      return -1;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_DOWN) && p->selected < p->count - 1) {
      p->selected++;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_UP) && p->selected > 0) {
      p->selected--;
   }
   if (p->hit_valid && in->touch_ended) {
      for (int i = 0; i < p->count; i++) {
         if (murmur_input_tapped(in, &p->hit[i])) {
            p->selected = i;
            return i;
         }
      }
      if (!murmur_input_tapped(in, &p->panel)) {
         murmur_popup_close(p);
         return -2;
      }
   }
   if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM)) {
      return p->selected;
   }
   return -1;
}

static const char *
icon_for(murmur_popup_kind kind)
{
   switch (kind) {
      case MURMUR_POPUP_SIGN_OUT: return MURMUR_ICON_USER;
      case MURMUR_POPUP_REFRESH:  return MURMUR_ICON_HOUSE;
      case MURMUR_POPUP_CANCEL:   return MURMUR_ICON_BACK;
      case MURMUR_POPUP_DISCARD_OAUTH: return MURMUR_ICON_USER;
   }
   return MURMUR_ICON_LIST;
}

void
murmur_popup_draw(murmur_popup *p, murmur_render *r, murmur_surface_id surface)
{
   if (!p->open) {
      return;
   }
   const bool touchable = (surface == MURMUR_SURFACE_DRC);
   const murmur_metrics *m = murmur_render_metrics(r);

   const SDL_Rect all = { 0, 0, m->width, m->height };
   const SDL_Color scrim = { 0x10, 0x18, 0x28, 0xB4 };
   murmur_fill_rect(r, &all, scrim);

   const int title_h = murmur_font_line_height(r, MURMUR_FONT_HEADING);
   int row_h = murmur_font_line_height(r, MURMUR_FONT_BODY) + m->pad_tile;
   /* Every row is a touch target, so on the pad each is at least a fingertip
    * tall — 40 was two pixels short of the rest of the controls. */
   if (touchable && row_h < 44) {
      row_h = 44;
   }
   const int pill_h = murmur_pill_height(r);
   const int pad = m->pad_tile;

   const int w = m->width * 3 / 4;
   int rows = p->count;
   int max_h = m->height - 2 * m->pad_edge;
   int fixed = pad + title_h + pad + pad + pill_h + pad;
   int max_rows = (max_h - fixed) / row_h;
   if (max_rows < 1) {
      max_rows = 1;
   }
   int shown = rows < max_rows ? rows : max_rows;
   int first = 0;
   if (p->selected >= shown) {
      first = p->selected - shown + 1;
   }
   const int h = fixed + shown * row_h;
   p->panel = (SDL_Rect) { (m->width - w) / 2, (m->height - h) / 2, w, h };
   murmur_draw_tile(r, &p->panel, 0.0f);

   int y = p->panel.y + pad;
   murmur_draw_text_fitted(r, MURMUR_FONT_HEADING, p->title, p->panel.x + pad, y,
                           w - 2 * pad, MURMUR_COLOUR_TEXT_DIM);
   y += title_h + pad;

   if (touchable) {
      p->hit_valid = false;
   }
   const int line = murmur_font_line_height(r, MURMUR_FONT_BODY);
   for (int i = first; i < p->count && i < first + shown; i++) {
      const int text_y = y + (row_h - line) / 2;
      SDL_Rect row = { p->panel.x + pad / 2, y, w - pad, row_h };
      if (i == p->selected) {
         SDL_Color sel = MURMUR_COLOUR_ACCENT;
         sel.a = 40;
         murmur_fill_rect(r, &row, sel);
      }
      const int icon_w = murmur_draw_text(
         r, MURMUR_FONT_ICON, icon_for(p->items[i].kind), row.x + pad,
         text_y, i == p->selected ? MURMUR_COLOUR_ACCENT : MURMUR_COLOUR_TEXT_DIM);
      const int label_x = row.x + pad + icon_w + pad;
      murmur_draw_text_fitted(r, MURMUR_FONT_BODY, p->items[i].label, label_x,
                              text_y, row.x + row.w - label_x,
                              MURMUR_COLOUR_TEXT);
      if (touchable) {
         p->hit[i] = row;
         p->hit_valid = true;
      }
      y += row_h;
   }

   const int py = p->panel.y + h - pad - pill_h;
   int px = p->panel.x + pad;
   murmur_draw_pill(r, "A", "Select", px, py);
   px += murmur_pill_width(r, "A", "Select") + 16;
   murmur_draw_pill(r, "B", "Close", px, py);
}
