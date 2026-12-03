#include "app/channel_view.h"

#include "atproto/session.h"
#include "ui/theme.h"
#include "util/clock.h"
#include "util/log.h"

#include <stdio.h>
#include <string.h>

/* A message never takes more lines than this, so one long message cannot push
 * the rest of the channel off the screen. The wrapper cuts it with an
 * ellipsis, as Cobalt's bubbles do. */
#define MESSAGE_LINES_MAX 6

void
murmur_channel_view_init(murmur_channel_view *view)
{
   if (view) {
      memset(view, 0, sizeof(*view));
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

static int
message_lines(murmur_render *r, const murmur_message *msg, int inner_w)
{
   /* As a remote, the GamePad is the index of the channel the TV shows, so
    * each message is one line there. */
   if (murmur_render_remote(r)) {
      return 1;
   }
   int lines = murmur_text_wrapped_lines(r, MURMUR_FONT_BODY, msg->text, inner_w);
   if (msg->has_extra) {
      lines++;
   }
   if (lines < 1) {
      lines = 1;
   }
   return lines > MESSAGE_LINES_MAX ? MESSAGE_LINES_MAX : lines;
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

   /* Pass one lays the messages out from the bottom up; pass two draws them.
    * Two passes because whether the topmost card has a header is only known
    * once the next one up is known not to fit. */
   struct slot {
      int index;
      int y, h, lines;
      int wrap_w; /* narrower for an edited continuation, beside its note */
      bool header;
      bool divider; /* a day divider sits directly above this card */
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
      int lines = message_lines(r, msg, wrap_w);
      int h = pad + (header ? head_h : 0) + lines * body_h + pad;

      bool last = false;
      /* Room this card has if it turns out to be the topmost, when it must
       * carry a header whatever the grouping says. */
      const int top_h = pad + head_h + lines * body_h + pad;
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
      slots[n].wrap_w = (header || last) ? inner_w : wrap_w;
      slots[n].header = header || last;
      slots[n].divider = false;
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
      if (s->y < top) {
         const int over = top - s->y;
         const int drop = (over + body_h - 1) / body_h;
         s->lines -= drop;
         s->h -= drop * body_h;
         s->y += drop * body_h;
         if (s->lines < 1) {
            n--;
         }
      }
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
       * looking selected; nothing is selectable in a channel in v0.1. */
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

      int text_lines = lines;
      if (msg->has_extra && lines > 1 && !remote) {
         text_lines--;
      }
      if (msg->text[0]) {
         murmur_draw_text_wrapped(r, MURMUR_FONT_BODY, msg->text, rect.x + pad, text_top,
                                  s->wrap_w, text_lines, MURMUR_COLOUR_TEXT);
      }
      /* Attachments, forwards and link previews are a marker, never a guess,
       * as Cobalt's embeds are. */
      if (msg->has_extra && (lines > text_lines || !msg->text[0])) {
         const int marker_y = text_top + (msg->text[0] ? text_lines : 0) * body_h;
         murmur_draw_text(r, MURMUR_FONT_CAPTION, "[attachment - open in Colibri to see it]",
                          rect.x + pad, marker_y, MURMUR_COLOUR_TEXT_DIM);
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
   } else {
      murmur_draw_hints(r, "A: write   Up/Down: older   +: refresh");
   }
}
