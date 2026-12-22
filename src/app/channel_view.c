#include "app/channel_view.h"

#include "atproto/session.h"
#include "ui/imagecache.h"
#include "ui/imageview.h"
#include "ui/theme.h"
#include "util/clock.h"
#include "util/log.h"

#include <stdio.h>
#include <string.h>

/* A message never takes more lines than this, so one long message cannot push
 * the rest of the channel off the screen. The wrapper cuts it with an
 * ellipsis, as Cobalt's bubbles do. */
#define MESSAGE_LINES_MAX 6

/* Colibri's single-picture bounds (packages/ui/src/components/Attachments/
 * MediaGrid.tsx): a ratio kept between 1:2 and 5:2, 4:3 when none is given,
 * and pictures sharing a message laid out in rows by its GROUPS table. The
 * pixel limits are the surface's, not the browser's. */
#define MEDIA_MIN_ASPECT 0.5f
#define MEDIA_MAX_ASPECT 2.5f
static const int MEDIA_GROUPS[MURMUR_ATTACHMENTS_MAX + 1][3] = {
   {0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {1, 2, 0}, {2, 2, 0},
};

void
murmur_channel_view_init(murmur_channel_view *view)
{
   if (view) {
      memset(view, 0, sizeof(*view));
      view->view_index = -1;
   }
}

static bool
is_picture(const murmur_attachment *a)
{
   return a->kind == MURMUR_MEDIA_IMAGE || a->kind == MURMUR_MEDIA_GIF;
}

static void
append(char *out, size_t cap, const char *what)
{
   size_t used = strlen(out);
   if (used < cap) {
      snprintf(out + used, cap - used, "%s%s", used ? ", " : "", what);
   }
}

void
murmur_channel_media_summary(const murmur_message *msg, char *out, size_t cap)
{
   if (!out || cap == 0) {
      return;
   }
   out[0] = '\0';
   if (!msg) {
      return;
   }
   int pictures = 0, videos = 0, audio = 0, files = 0;
   for (int i = 0; i < msg->attachment_count; i++) {
      switch (msg->attachments[i].kind) {
         case MURMUR_MEDIA_IMAGE:
         case MURMUR_MEDIA_GIF: pictures++; break;
         case MURMUR_MEDIA_VIDEO: videos++; break;
         case MURMUR_MEDIA_AUDIO: audio++; break;
         case MURMUR_MEDIA_FILE:
         default: files++; break;
      }
   }
   char part[64];
   if (msg->forwarded) {
      append(out, cap, "forwarded");
   }
   if (pictures) {
      snprintf(part, sizeof part, "%d picture%s", pictures, pictures == 1 ? "" : "s");
      append(out, cap, part);
   }
   if (videos) {
      snprintf(part, sizeof part, "%d video%s", videos, videos == 1 ? "" : "s");
      append(out, cap, part);
   }
   if (audio) {
      snprintf(part, sizeof part, "%d audio file%s", audio, audio == 1 ? "" : "s");
      append(out, cap, part);
   }
   if (files) {
      snprintf(part, sizeof part, "%d file%s", files, files == 1 ? "" : "s");
      append(out, cap, part);
   }
   if (msg->attachment_total > msg->attachment_count) {
      snprintf(part, sizeof part, "%d more", msg->attachment_total - msg->attachment_count);
      append(out, cap, part);
   }
   if (msg->has_embed) {
      snprintf(part, sizeof part, "link: %.48s", msg->embed.site[0] ? msg->embed.site : "preview");
      append(out, cap, part);
   }
   if (out[0] >= 'a' && out[0] <= 'z') {
      out[0] = (char) (out[0] - 'a' + 'A');
   }
}

void
murmur_channel_view_open(murmur_channel_view *view, const murmur_channel *channel,
                         const char *space_name)
{
   if (!view || !channel) {
      return;
   }
   if (strcmp(view->channel, channel->space) != 0) {
      view->draft[0] = '\0';
   }
   snprintf(view->channel, sizeof view->channel, "%s", channel->space);
   snprintf(view->title, sizeof view->title, "#%s", channel->name);
   snprintf(view->subtitle, sizeof view->subtitle, "%s", space_name ? space_name : "");
   view->offset = 0;
   view->typing = false;
   view->view_index = -1;
   view->hit_count = 0;
   view->seen[0] = '\0';
   murmur_readmark_reset(&view->read);
}

void
murmur_channel_view_sent(murmur_channel_view *view)
{
   if (view) {
      view->draft[0] = '\0';
      view->offset = 0;
   }
}

/* The list on screen is this channel's, not one still being replaced. */
static int
visible_count(const murmur_channel_view *view, const murmur_message_list *list)
{
   return murmur_message_list_same_channel(list, view->channel) ? list->count : 0;
}

murmur_channel_action
murmur_channel_view_update(murmur_channel_view *view, const murmur_message_list *list,
                           const murmur_input *in, bool busy)
{
   if (!view || !list || !in) {
      return MURMUR_CHANNEL_STAY;
   }

   /* While the keyboard is up it owns the input; its Cancel key closes it. */
   if (view->typing) {
      switch (murmur_keyboard_update(&view->kb, in)) {
         case MURMUR_KB_ACCEPTED:
         case MURMUR_KB_CANCELLED:
            view->typing = false;
            break;
         case MURMUR_KB_IDLE:
         default:
            break;
      }
      return MURMUR_CHANNEL_STAY;
   }

   if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
      return MURMUR_CHANNEL_BACK;
   }

   if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM) && !busy) {
      view->typing = true;
      /* Multiline: a message is chat, but a line break in one is ordinary. */
      murmur_keyboard_open(&view->kb, view->draft, sizeof(view->draft), false, true);
      return MURMUR_CHANNEL_STAY;
   }

   if (murmur_input_pressed(in, MURMUR_BTN_ALT_Y) && !busy) {
      if (murmur_colibri_text_valid(view->draft)) {
         MURMUR_LOGI("channel: sending a message");
         return MURMUR_CHANNEL_SEND;
      }
      return MURMUR_CHANNEL_STAY;
   }

   if (murmur_input_pressed(in, MURMUR_BTN_MENU) && !busy) {
      view->offset = 0;
      return MURMUR_CHANNEL_REFRESH;
   }

   const int held = visible_count(view, list);
   if (murmur_input_pressed(in, MURMUR_BTN_ALT_X) && view->view_index >= 0 &&
       view->view_index < held) {
      return MURMUR_CHANNEL_VIEW;
   }
   for (int i = 0; in->touch_ended && i < view->hit_count; i++) {
      if (murmur_input_tapped(in, &view->hits[i]) && view->hit_index[i] < held) {
         view->view_index = view->hit_index[i];
         return MURMUR_CHANNEL_VIEW;
      }
   }

   const int count = visible_count(view, list);
   /* Up goes back in time, one message at a time, until the oldest held. */
   if (murmur_input_pressed(in, MURMUR_BTN_UP) && count > 0 && view->offset < count - 1) {
      view->offset++;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_DOWN) && view->offset > 0) {
      view->offset--;
   }

   /* Touch: dragging the channel does what Up and Down do. `shown` is the
    * message at the bottom of the screen counted from the oldest, which is
    * the direction a list drag already means. */
   if (count > 0) {
      int shown = count - 1 - view->offset;
      murmur_input_drag_list(in, &shown, count, NULL, 0);
      view->offset = count - 1 - shown;
      if (view->offset < 0) {
         view->offset = 0;
      }
   }
   return MURMUR_CHANNEL_STAY;
}

/* --- drawing --- */

/* Text lines a card's body takes: its own text, plus one for the summary
 * line when it carries media that is not drawn. At least one, at most
 * MESSAGE_LINES_MAX. */
static int
message_lines(murmur_render *r, const murmur_message *msg, int inner_w, bool media_drawn)
{
   /* As a remote, the GamePad is the index of the channel the TV shows, so
    * each message is one line there. */
   if (murmur_render_remote(r)) {
      return 1;
   }
   int lines = msg->text[0] ? murmur_text_wrapped_lines(r, MURMUR_FONT_BODY, msg->text, inner_w) : 0;
   if (msg->has_extra && !media_drawn) {
      lines++;
   }
   if (lines < 1 && !media_drawn) {
      lines = 1;
   }
   return lines > MESSAGE_LINES_MAX ? MESSAGE_LINES_MAX : lines;
}

/* --- media --- */

static void
format_size(int64_t bytes, char *out, size_t cap)
{
   if (bytes <= 0) {
      out[0] = '\0';
   } else if (bytes >= 1024 * 1024) {
      snprintf(out, cap, "%.1f MB", (double) bytes / (1024.0 * 1024.0));
   } else if (bytes >= 1024) {
      snprintf(out, cap, "%d KB", (int) ((bytes + 1023) / 1024));
   } else {
      snprintf(out, cap, "%d bytes", (int) bytes);
   }
}

typedef struct {
   murmur_channel_view *view;
   murmur_render *r;
   const murmur_metrics *m;
   int index;        /* the message's place in the list, for touch */
   bool draw;        /* false: measure only */
   bool record_hits; /* the GamePad's own layout, which touch reads */
} media_ctx;

/* One picture tile: the thumbnail rendition contain-fitted on a chip, or
 * what is happening to it. A spoiler is not fetched at all until it is
 * opened in the viewer, which is Murmur's reveal step. */
static void
draw_picture(media_ctx *c, const murmur_attachment *a, const SDL_Rect *tile)
{
   murmur_render *r = c->r;
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   murmur_fill_rounded_rect(r, tile, c->m->tile_radius, MURMUR_COLOUR_CHIP);

   const char *note = NULL;
   if (a->spoiler) {
      note = "Spoiler";
   } else {
      char key[MURMUR_IMAGECACHE_URL_MAX], url[MURMUR_IMAGECACHE_URL_MAX];
      murmur_imagecache *thumbs = murmur_render_thumbs(r);
      const bool linked = murmur_media_source(a, "thumbnail", key, sizeof key, url, sizeof url);
      int tw = 0, th = 0;
      SDL_Texture *tex = (thumbs && linked) ? murmur_imagecache_get(thumbs, r, key, url, &tw, &th)
                                            : NULL;
      if (tex) {
         /* Filled, as Colibri's grid cells are; a single picture's tile
          * already has the picture's ratio, so nothing is lost there. */
         SDL_Rect src;
         murmur_image_cover_crop(tile->w, tile->h, tw, th, &src);
         murmur_draw_texture_part(r, tex, &src, tile);
      } else if (thumbs && linked && murmur_imagecache_failed(thumbs, key)) {
         note = a->name[0] ? a->name : "Could not load this picture";
      } else {
         note = thumbs ? "Loading..." : (a->name[0] ? a->name : "Picture");
      }
   }
   if (note && tile->h >= caption_h) {
      murmur_draw_text_fitted(r, MURMUR_FONT_CAPTION, note, tile->x + c->m->pad_tile / 2,
                              tile->y + (tile->h - caption_h) / 2, tile->w - c->m->pad_tile,
                              MURMUR_COLOUR_TEXT_DIM);
   }
   if (a->kind == MURMUR_MEDIA_GIF && tile->h >= 2 * caption_h) {
      int gw = 0;
      murmur_text_size(r, MURMUR_FONT_CAPTION, "GIF", &gw, NULL);
      const SDL_Rect pill = {tile->x + 4, tile->y + 4, gw + 8, caption_h};
      murmur_fill_rounded_rect(r, &pill, caption_h / 2, MURMUR_COLOUR_PILL);
      murmur_draw_text(r, MURMUR_FONT_CAPTION, "GIF", pill.x + 4, pill.y, MURMUR_COLOUR_TEXT);
   }
   if (c->record_hits && c->view->hit_count < MURMUR_CHANNEL_HITS_MAX) {
      c->view->hits[c->view->hit_count] = *tile;
      c->view->hit_index[c->view->hit_count] = c->index;
      c->view->hit_count++;
   }
}

/* The pictures, in Colibri's rows. Returns the height used. */
static int
picture_grid(media_ctx *c, const murmur_message *msg, int x, int y, int w)
{
   const murmur_attachment *pics[MURMUR_ATTACHMENTS_MAX];
   int n = 0;
   for (int i = 0; i < msg->attachment_count; i++) {
      if (is_picture(&msg->attachments[i])) {
         pics[n++] = &msg->attachments[i];
      }
   }
   if (n == 0) {
      return 0;
   }
   const int max_h = c->m->height / 3;
   const int grid_w = w * 2 / 3;
   const int g = 4;

   if (n == 1) {
      float aspect = (pics[0]->width && pics[0]->height)
                        ? (float) pics[0]->width / (float) pics[0]->height : 4.0f / 3.0f;
      if (aspect < MEDIA_MIN_ASPECT) aspect = MEDIA_MIN_ASPECT;
      if (aspect > MEDIA_MAX_ASPECT) aspect = MEDIA_MAX_ASPECT;
      int th = max_h, tw = (int) ((float) th * aspect + 0.5f);
      if (tw > grid_w) {
         tw = grid_w;
         th = (int) ((float) tw / aspect + 0.5f);
      }
      if (c->draw) {
         const SDL_Rect tile = {x, y, tw, th};
         draw_picture(c, pics[0], &tile);
      }
      return th;
   }

   int used = 0, taken = 0;
   for (int row = 0; row < 3 && MEDIA_GROUPS[n][row] > 0; row++) {
      const int k = MEDIA_GROUPS[n][row];
      const int cell_w = (grid_w - (k - 1) * g) / k;
      int cell_h = cell_w * 2 / 3; /* Colibri's 3:2 frame */
      if (cell_h > max_h / 2) {
         cell_h = max_h / 2;
      }
      for (int j = 0; j < k && taken < n; j++, taken++) {
         if (c->draw) {
            const SDL_Rect tile = {x + j * (cell_w + g), y + used, cell_w, cell_h};
            draw_picture(c, pics[taken], &tile);
         }
      }
      used += cell_h + g;
   }
   return used - g;
}

/* A file Murmur cannot show: what it is, its name and its size, on a chip. */
static int
file_chip(media_ctx *c, const murmur_attachment *a, int x, int y, int w)
{
   const int caption_h = murmur_font_line_height(c->r, MURMUR_FONT_CAPTION);
   const int h = caption_h + c->m->pad_tile / 2;
   if (c->draw) {
      const char *kind = a->kind == MURMUR_MEDIA_VIDEO ? "Video"
                         : a->kind == MURMUR_MEDIA_AUDIO ? "Audio" : "File";
      char size[24], line[MURMUR_MEDIA_NAME_MAX + 64];
      format_size(a->size, size, sizeof size);
      if (a->spoiler) {
         snprintf(line, sizeof line, "%s (spoiler)", kind);
      } else {
         snprintf(line, sizeof line, "%s  %s%s%s", kind, a->name[0] ? a->name : a->mime,
                  size[0] ? "  " : "", size);
      }
      const SDL_Rect chip = {x, y, w, h};
      murmur_fill_rounded_rect(c->r, &chip, c->m->tile_radius, MURMUR_COLOUR_CHIP);
      murmur_draw_text_fitted(c->r, MURMUR_FONT_CAPTION, line, x + c->m->pad_tile / 2,
                              y + (h - caption_h) / 2, w - c->m->pad_tile, MURMUR_COLOUR_TEXT);
   }
   return h;
}

/* A link preview: site, then title, with the preview image on the right when
 * there is one. Drawn on a chip so it reads as part of the message. */
static int
link_card(media_ctx *c, const murmur_link_embed *e, int x, int y, int w)
{
   murmur_render *r = c->r;
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int pad = c->m->pad_tile / 2;
   const int h = pad + caption_h + body_h + (e->description[0] ? caption_h : 0) + pad;
   if (!c->draw) {
      return h;
   }
   const SDL_Rect card = {x, y, w, h};
   murmur_fill_rounded_rect(r, &card, c->m->tile_radius, MURMUR_COLOUR_CHIP);
   int text_w = w - 2 * pad;
   murmur_imagecache *thumbs = murmur_render_thumbs(r);
   if (e->image[0] && thumbs) {
      const int side = h - 2 * pad;
      int tw = 0, th = 0;
      SDL_Texture *tex = murmur_imagecache_get(thumbs, r, e->image, e->image, &tw, &th);
      const SDL_Rect box = {x + w - pad - side, y + pad, side, side};
      if (tex) {
         int dw = 0, dh = 0;
         murmur_image_contain_fit(side, side, tw, th, &dw, &dh);
         const SDL_Rect dst = {box.x + (side - dw) / 2, box.y + (side - dh) / 2, dw, dh};
         murmur_draw_texture(r, tex, &dst);
      } else {
         murmur_fill_rounded_rect(r, &box, c->m->tile_radius, MURMUR_COLOUR_TILE);
      }
      text_w -= side + pad;
   }
   murmur_draw_text_fitted(r, MURMUR_FONT_CAPTION, e->site[0] ? e->site : e->uri, x + pad, y + pad,
                           text_w, MURMUR_COLOUR_TEXT_DIM);
   murmur_draw_text_fitted(r, MURMUR_FONT_BODY, e->title[0] ? e->title : e->uri, x + pad,
                           y + pad + caption_h, text_w, MURMUR_COLOUR_ACCENT_TEXT);
   if (e->description[0]) {
      murmur_draw_text_fitted(r, MURMUR_FONT_CAPTION, e->description, x + pad,
                              y + pad + caption_h + body_h, text_w, MURMUR_COLOUR_TEXT_DIM);
   }
   return h;
}

/* Everything under a message's text, in Colibri's order: the forward, the
 * pictures, the other files, how many more there are, the link preview.
 * Measures when c->draw is false and draws the same layout when it is true,
 * so the bottom-up layout and the drawing cannot disagree. 0 when there is
 * nothing to show. */
static int
media_block(media_ctx *c, const murmur_message *msg, int x, int y, int w)
{
   murmur_render *r = c->r;
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int g = c->m->gap / 2;
   int used = 0;

#define STACK(h)                 \
   do {                          \
      const int h_ = (h);        \
      if (h_ > 0) {              \
         used += (used ? g : 0); \
         used += h_;             \
      }                          \
   } while (0)
#define AT (y + used + (used ? g : 0))

   if (msg->forwarded) {
      const int bar = 3;
      const int fx = x + bar + c->m->pad_tile / 2;
      const int fw = w - (fx - x);
      int lines = msg->forward_text[0]
                     ? murmur_text_wrapped_lines(r, MURMUR_FONT_BODY, msg->forward_text, fw) : 0;
      if (lines > 3) {
         lines = 3;
      }
      const int h = caption_h + lines * body_h;
      if (c->draw) {
         const int top = AT;
         const SDL_Rect rule = {x, top, bar, h};
         murmur_fill_rounded_rect(r, &rule, 1, MURMUR_COLOUR_TILE_EDGE);
         char from[MURMUR_NAME_MAX + 24];
         if (msg->forward_source[0]) {
            snprintf(from, sizeof from, "Forwarded from #%s", msg->forward_source);
         } else {
            snprintf(from, sizeof from, "Forwarded");
         }
         murmur_draw_text_fitted(r, MURMUR_FONT_CAPTION, from, fx, top, fw, MURMUR_COLOUR_TEXT_DIM);
         if (lines > 0) {
            murmur_draw_text_wrapped(r, MURMUR_FONT_BODY, msg->forward_text, fx, top + caption_h,
                                     fw, lines, MURMUR_COLOUR_TEXT);
         }
      }
      STACK(h);
   }

   STACK(picture_grid(c, msg, x, AT, w));

   for (int i = 0; i < msg->attachment_count; i++) {
      if (!is_picture(&msg->attachments[i])) {
         STACK(file_chip(c, &msg->attachments[i], x, AT, w * 2 / 3));
      }
   }

   if (msg->attachment_total > msg->attachment_count) {
      if (c->draw) {
         char more[64];
         const int extra = msg->attachment_total - msg->attachment_count;
         snprintf(more, sizeof more, "+%d more, open in Colibri to see %s", extra,
                  extra == 1 ? "it" : "them");
         murmur_draw_text(r, MURMUR_FONT_CAPTION, more, x, AT, MURMUR_COLOUR_TEXT_DIM);
      }
      STACK(caption_h);
   }

   if (msg->has_embed) {
      STACK(link_card(c, &msg->embed, x, AT, w * 2 / 3 > 0 ? w * 2 / 3 : w));
   }
#undef AT
#undef STACK
   return used;
}

/* The box the draft is typed into while the keyboard is up, directly above
 * the keyboard. */
static SDL_Rect
draft_field(const murmur_metrics *m, murmur_surface_id surface, int body_h)
{
   const int h = body_h + m->pad_tile;
   const SDL_Rect box = { m->pad_edge, m->height - murmur_keyboard_height(surface) - h - m->gap,
                          m->width - 2 * m->pad_edge, h };
   return box;
}

static void
draw_messages(murmur_channel_view *view, const murmur_message_list *list, const char *me,
              murmur_render *r, const murmur_metrics *m, murmur_surface_id surface)
{
   const int count = visible_count(view, list);
   const int top = murmur_content_top(r);
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const bool reader = murmur_render_reader(r);
   const SDL_Rect draft = draft_field(m, surface, body_h);
   const int keys_top = m->height - murmur_keyboard_height(surface);
   const int typing_top = reader ? keys_top : draft.y;
   const int bottom = view->typing ? typing_top - m->gap : murmur_content_bottom(r) - m->gap / 2;

   if (count == 0) {
      const bool busy = murmur_session_busy();
      murmur_draw_empty_state(r, top, bottom, busy ? "Loading..." : "No messages yet",
                              busy ? "" : "Press A to write the first one.");
      return;
   }

   const int newest = count - 1 - view->offset;
   const int content_w = m->width - 2 * m->pad_edge;
   /* While typing on the GamePad there is room for a line or two at most;
    * the messages give up their padding so that line stays on screen. */
   const bool compact = view->typing && !reader;
   const int pad = compact ? m->pad_tile / 2 : m->pad_tile;
   const int head_h = caption_h;
   const int inner_w = content_w - 2 * pad;
   /* A run by one author is drawn as cards that almost touch; separate runs
    * keep the usual gap. A day divider is a caption line with air round it. */
   const int run_gap = 2;
   const int gap = m->gap / 2;
   const int divider_h = caption_h + m->gap;
   const bool remote = murmur_render_remote(r);
   const int64_t now = murmur_time_now();
   int edited_w = 0;
   murmur_text_size(r, MURMUR_FONT_CAPTION, "(edited)", &edited_w, NULL);

   /* Media sits under a card's text, a little apart from it. The GamePad as a
    * remote and a card squeezed while typing give it a summary line instead. */
   const int media_gap = m->gap / 2;
   const bool media_room = !remote && !compact;
   media_ctx mc = { view, r, m, 0, false, surface == MURMUR_SURFACE_DRC };
   if (mc.record_hits) {
      view->hit_count = 0;
   }

   /* Pass one lays the messages out from the bottom up; pass two draws them.
    * Two passes because whether the topmost card has a header is only known
    * once the next one up is known not to fit. */
   struct slot {
      int index;
      int y, h, lines;
      int wrap_w; /* narrower for an edited continuation, beside its note */
      int media_h; /* 0 when the media is summarised or absent */
      bool header;
      bool divider; /* a day divider sits directly above this card */
      bool cut;     /* lines dropped for want of room on this surface */
   } slots[MURMUR_MESSAGES_MAX];
   int n = 0;
   int y = bottom;

   for (int i = newest; i >= 0 && n < MURMUR_MESSAGES_MAX; i--) {
      const murmur_message *msg = &list->items[i];
      const murmur_message *prev = i > 0 ? &list->items[i - 1] : NULL;
      /* The GamePad as a remote shows one line per message, so it keeps every
       * handle: a line with no author is no use there. */
      const bool header = remote || !murmur_colibri_message_joins(prev, msg);
      /* A continuation has no header to carry "(edited)", so the note sits
       * beside the text and the text wraps short of it. */
      const int wrap_w = (!header && msg->edited) ? inner_w - edited_w - pad : inner_w;

      mc.index = i;
      mc.draw = false;
      int media_h = media_room ? media_block(&mc, msg, 0, 0, inner_w) : 0;
      int lines = message_lines(r, msg, wrap_w, media_h > 0);
      int extra = media_h > 0 ? media_h + (lines > 0 ? media_gap : 0) : 0;
      int h = pad + (header ? head_h : 0) + lines * body_h + extra + pad;

      bool last = false;
      /* Room this card has if it turns out to be the topmost, when it must
       * carry a header whatever the grouping says. */
      int top_h = pad + head_h + lines * body_h + extra + pad;
      if (y - top_h < top && media_h > 0) {
         /* Too tall to show whole: the topmost card summarises its media. */
         media_h = 0;
         extra = 0;
         lines = message_lines(r, msg, wrap_w, false);
         h = pad + (header ? head_h : 0) + lines * body_h + pad;
         top_h = pad + head_h + lines * body_h + pad;
      }
      if (y - top_h < top) {
         const int fit = (y - top - 2 * pad - head_h) / body_h;
         if (fit < 1) {
            break;
         }
         lines = fit;
         h = pad + head_h + lines * body_h + pad;
         last = true;
      }
      y -= h;
      slots[n].index = i;
      slots[n].y = y;
      slots[n].h = h;
      slots[n].lines = lines;
      slots[n].media_h = media_h;
      slots[n].wrap_w = (header || last) ? inner_w : wrap_w;
      slots[n].header = header || last;
      slots[n].divider = false;
      slots[n].cut = last;
      n++;
      if (last) {
         break;
      }

      if (prev && murmur_colibri_new_day(prev, msg)) {
         if (y - divider_h - gap < top) {
            break;
         }
         slots[n - 1].divider = true;
         y -= divider_h;
      }
      y -= (prev && !header) ? run_gap : gap;
   }

   /* The topmost card shown starts what is on screen, so it names its author
    * even when it continues a run that has scrolled off the top. */
   if (n > 0 && !slots[n - 1].header) {
      struct slot *s = &slots[n - 1];
      s->header = true;
      s->wrap_w = inner_w;
      s->h += head_h;
      s->y -= head_h;
      if (s->y < top && s->media_h > 0) {
         /* No room for its media with a header as well: summarise it. */
         const murmur_message *msg = &list->items[s->index];
         const int bottom_edge = s->y + s->h;
         s->media_h = 0;
         s->lines = message_lines(r, msg, inner_w, false);
         s->h = pad + head_h + s->lines * body_h + pad;
         s->y = bottom_edge - s->h;
      }
      if (s->y < top) {
         const int over = top - s->y;
         const int drop = (over + body_h - 1) / body_h;
         s->lines -= drop;
         s->cut = true;
         s->h -= drop * body_h;
         s->y += drop * body_h;
         if (s->lines < 1) {
            n--;
         }
      }
   }

   if (!remote) {
      view->view_index = -1;
   }
   /* The bottom card is the newest on screen. Only the TV's counts: Off-TV
    * Play never gets here for the TV. */
   if (surface == MURMUR_SURFACE_TV && n > 0 && !slots[0].cut) {
      snprintf(view->seen, sizeof view->seen, "%s",
               murmur_colibri_message_placement(&list->items[slots[0].index]));
   }
   for (int k = 0; k < n; k++) {
      const struct slot *s = &slots[k];
      const murmur_message *msg = &list->items[s->index];
      const int lines = s->lines;
      const int text_top = s->y + pad + (s->header ? head_h : 0);


      const bool mine = me && me[0] && strcmp(msg->author_did, me) == 0;
      SDL_Rect rect = { m->pad_edge, s->y, content_w, s->h };
      /* The account's own messages carry a dim bar where a selected card has
       * its amber one, so they can be found when scrolling back without
       * looking selected; nothing is selectable in a channel. */
      murmur_draw_tile(r, &rect, 0.0f);
      if (mine && !compact && rect.h > 2 * m->tile_radius) {
         const int w = m->pad_tile / 3 > 3 ? m->pad_tile / 3 : 3;
         const SDL_Rect bar = { rect.x + w, rect.y + m->tile_radius, w,
                                rect.h - 2 * m->tile_radius };
         murmur_fill_rounded_rect(r, &bar, w / 2, MURMUR_COLOUR_TEXT_DIM);
      }

      if (s->header) {
         /* Who and when, on one caption line: "Name  @handle", age on the right. */
         char who[MURMUR_NAME_MAX + MURMUR_ACTOR_HANDLE_MAX + 8];
         if (msg->author_handle[0] && strcmp(msg->author_name, msg->author_handle) != 0) {
            snprintf(who, sizeof who, "%s  @%s", msg->author_name, msg->author_handle);
         } else {
            snprintf(who, sizeof who, "@%s",
                     msg->author_handle[0] ? msg->author_handle : msg->author_did);
         }
         char when[MURMUR_AGE_MAX + 12];
         snprintf(when, sizeof when, "%s%s", msg->age, msg->edited ? " (edited)" : "");
         int when_w = 0;
         if (when[0]) {
            murmur_text_size(r, MURMUR_FONT_CAPTION, when, &when_w, NULL);
            murmur_draw_text(r, MURMUR_FONT_CAPTION, when, rect.x + rect.w - pad - when_w,
                             rect.y + pad, MURMUR_COLOUR_TEXT_DIM);
         }
         murmur_draw_text_fitted(r, MURMUR_FONT_CAPTION, who, rect.x + pad, rect.y + pad,
                                 inner_w - when_w - pad, MURMUR_COLOUR_ACCENT_TEXT);
      } else if (msg->edited) {
         /* A continuation has no header line to say so; the note goes where
          * the age would be, level with the text, which wraps short of it. */
         murmur_draw_text(r, MURMUR_FONT_CAPTION, "(edited)", rect.x + rect.w - pad - edited_w,
                          text_top, MURMUR_COLOUR_TEXT_DIM);
      }

      /* Media not drawn takes the card's last line as a summary. */
      const bool summary = msg->has_extra && s->media_h == 0;
      int text_lines = lines;
      if (summary && msg->text[0] && lines > 1) {
         text_lines--;
      }
      if (msg->text[0]) {
         murmur_draw_text_wrapped(r, MURMUR_FONT_BODY, msg->text, rect.x + pad, text_top,
                                  s->wrap_w, text_lines, MURMUR_COLOUR_TEXT);
      }
      /* X opens the lowest message on screen whose pictures, or the summary
       * line naming them, can be seen; a card cut down to its text does not
       * offer what it does not show. */
      const bool summary_shown = summary && (lines > text_lines || !msg->text[0]);
      if (!remote && view->view_index < 0 && murmur_imageview_count(msg) > 0 &&
          (s->media_h > 0 || summary_shown)) {
         view->view_index = s->index;
      }
      if (summary_shown && !remote) {
         char what[160];
         murmur_channel_media_summary(msg, what, sizeof what);
         const int marker_y = text_top + (msg->text[0] ? text_lines : 0) * body_h;
         murmur_draw_text_fitted(r, MURMUR_FONT_CAPTION, what, rect.x + pad, marker_y, inner_w,
                                 MURMUR_COLOUR_TEXT_DIM);
      } else if (summary && remote && !msg->text[0]) {
         char what[160];
         murmur_channel_media_summary(msg, what, sizeof what);
         murmur_draw_text_fitted(r, MURMUR_FONT_CAPTION, what, rect.x + pad, text_top, inner_w,
                                 MURMUR_COLOUR_TEXT_DIM);
      }
      if (s->media_h > 0) {
         mc.index = s->index;
         mc.draw = true;
         const int media_y = text_top + lines * body_h + (lines > 0 ? media_gap : 0);
         media_block(&mc, msg, rect.x + pad, media_y, inner_w);
      }

      if (s->divider) {
         char label[32];
         murmur_colibri_day_label(msg->created, now, label, sizeof label);
         const int dy = s->y - gap - divider_h;
         const int mid = dy + divider_h / 2;
         int lw = 0;
         murmur_text_size(r, MURMUR_FONT_CAPTION, label, &lw, NULL);
         const int cx = m->width / 2;
         SDL_Color rule = MURMUR_COLOUR_TILE_EDGE;
         const SDL_Rect left = { m->pad_edge, mid, cx - lw / 2 - m->gap - m->pad_edge, 1 };
         const SDL_Rect right = { cx + lw / 2 + m->gap, mid,
                                  m->width - m->pad_edge - (cx + lw / 2 + m->gap), 1 };
         if (left.w > 0) {
            murmur_fill_rounded_rect(r, &left, 0, rule);
         }
         if (right.w > 0) {
            murmur_fill_rounded_rect(r, &right, 0, rule);
         }
         murmur_draw_text_centred(r, MURMUR_FONT_CAPTION, label, 0, mid - caption_h / 2,
                                  m->width, MURMUR_COLOUR_TEXT_DIM);
      }
   }
}

void
murmur_channel_view_draw(murmur_channel_view *view, const murmur_message_list *list,
                         const char *me, murmur_render *r, murmur_surface_id surface)
{
   if (!view || !list || !r) {
      return;
   }
   const murmur_metrics *m = murmur_render_metrics(r);
   murmur_draw_page_title(r, view->title, murmur_session_busy() ? "Loading..." : view->subtitle);

   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int kb_h = murmur_keyboard_height(surface);

   draw_messages(view, list, me, r, m, surface);

   if (view->typing) {
      char shown[MURMUR_MESSAGE_TEXT_MAX + 8];
      murmur_keyboard_display_text(&view->kb, shown, sizeof(shown));
      const SDL_Rect keys = { 0, m->height - kb_h, m->width, kb_h };
      if (murmur_render_reader(r)) {
         /* Split play: the keys are on the GamePad, so the TV shows the
          * message being written in the space they would take. */
         murmur_draw_typing_panel(r, &keys, "Writing on the GamePad", shown);
         return;
      }
      const SDL_Rect draft = draft_field(m, surface, body_h);
      murmur_draw_tile(r, &draft, 1.0f);
      murmur_draw_text_wrapped(r, MURMUR_FONT_BODY, shown, draft.x + m->pad_tile,
                               draft.y + (draft.h - body_h) / 2, draft.w - 2 * m->pad_tile, 1,
                               MURMUR_COLOUR_TEXT);
      murmur_keyboard_draw(&view->kb, r, surface, &keys);
      return;
   }

   if (murmur_session_busy()) {
      murmur_draw_hints(r, "Working...");
   } else if (view->draft[0]) {
      murmur_draw_hints(r, "A: edit message   Y: send");
   } else if (view->view_index >= 0) {
      murmur_draw_hints(r, "A: write   X: pictures   Up/Down: older   +: refresh");
   } else {
      murmur_draw_hints(r, "A: write   Up/Down: older   +: refresh");
   }
}
