#include "app/entropyview.h"

#include "ui/theme.h"
#include "util/entropy.h"
#include "util/log.h"

#include <stdio.h>
#include <string.h>

void
murmur_entropy_view_init(murmur_entropy_view *v, const char *seed_path, const void *extra,
                         size_t extra_len)
{
   memset(v, 0, sizeof(*v));
   snprintf(v->path, sizeof(v->path), "%s", seed_path ? seed_path : "");
   murmur_gather_init(&v->gather, extra, extra_len);
}

murmur_entropy_view_action
murmur_entropy_view_update(murmur_entropy_view *v, const murmur_input *in, uint32_t tick)
{
   if (v->state == MURMUR_ENTROPY_VIEW_SAVED) {
      return murmur_input_pressed(in, MURMUR_BTN_CONFIRM) ? MURMUR_ENTROPY_VIEW_QUIT
                                                          : MURMUR_ENTROPY_VIEW_STAY;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
      return MURMUR_ENTROPY_VIEW_SKIP;
   }
   if (v->state == MURMUR_ENTROPY_VIEW_FAILED) {
      if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM)) {
         /* Start again with a fresh collector. */
         murmur_entropy_view_init(v, v->path, NULL, 0);
      }
      return MURMUR_ENTROPY_VIEW_STAY;
   }

   if (in->touch_down) {
      murmur_gather_add(&v->gather, in->touch_x, in->touch_y, tick);
   }
   if (murmur_gather_done(&v->gather)) {
      unsigned char seed[MURMUR_ENTROPY_SEED_SIZE];
      if (murmur_gather_finish(&v->gather, seed) && v->path[0] &&
          murmur_entropy_seed_save(v->path, seed)) {
         /* No byte of the seed is logged; only the fact. */
         MURMUR_LOGI("entropy: a seed was made from touch input and saved");
         v->state = MURMUR_ENTROPY_VIEW_SAVED;
      } else {
         MURMUR_LOGE("entropy: could not save the seed made from touch input");
         v->state = MURMUR_ENTROPY_VIEW_FAILED;
      }
      memset(seed, 0, sizeof(seed));
   }
   return MURMUR_ENTROPY_VIEW_STAY;
}

void
murmur_entropy_view_draw(murmur_entropy_view *v, murmur_render *r, murmur_surface_id surface,
                         int top)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   SDL_Rect panel = {m->pad_edge, top, m->width - 2 * m->pad_edge,
                     m->height - top - m->pad_edge - 40};
   const int x = panel.x + m->pad_tile;
   const int w = panel.w - 2 * m->pad_tile;
   int y = panel.y + m->pad_tile;
   const int lh = murmur_font_line_height(r, MURMUR_FONT_BODY) + m->line_gap;

   murmur_draw_tile(r, &panel, 0.0f);

   if (v->state == MURMUR_ENTROPY_VIEW_SAVED) {
      murmur_draw_text_wrapped(r, MURMUR_FONT_BODY,
                               "Done. Your seed is saved. Quit Murmur and start it again from the "
                               "Wii U Menu; sign-in works after that.",
                               x, y, w, 5, MURMUR_COLOUR_TEXT);
      murmur_draw_hints(r, "A: quit");
      return;
   }
   if (v->state == MURMUR_ENTROPY_VIEW_FAILED) {
      murmur_draw_text_wrapped(r, MURMUR_FONT_BODY,
                               "Could not save the seed to the SD card. Check it is in and not "
                               "write-protected, then try again.",
                               x, y, w, 4, MURMUR_COLOUR_ERROR);
      murmur_draw_hints(r, "A: try again  B: skip");
      return;
   }

   const char *text =
      surface == MURMUR_SURFACE_TV
         ? "First run. Pick up the GamePad and scribble on its screen. The seed it makes stays "
           "on this console and is never shared with another."
         : "First run: Murmur has no random seed of its own on this SD card, and without one it "
           "will not go online. The seed stays on this console and is never shared with "
           "another. Scribble across this screen, all over it, until the bar fills.";
   int lines = murmur_text_wrapped_lines(r, MURMUR_FONT_BODY, text, w);
   if (lines < 1 || lines > 6) {
      lines = lines < 1 ? 1 : 6;
   }
   murmur_draw_text_wrapped(r, MURMUR_FONT_BODY, text, x, y, w, lines, MURMUR_COLOUR_TEXT);
   y += lh * lines + m->gap;

   /* The bar: a tinted track, so it is visible before anything is gathered,
    * an accent fill, and the figure beside it. */
   const int pct = murmur_gather_percent(&v->gather);
   char figure[16];
   snprintf(figure, sizeof figure, "%d%%", pct);
   int fw = 0;
   murmur_text_size(r, MURMUR_FONT_BODY, "100%", &fw, NULL);
   const int bar_h = 18;
   const int bar_w = w - fw - m->pad_tile;
   SDL_Color track = MURMUR_COLOUR_TEXT_DIM;
   track.a = 0x40;
   const SDL_Rect bar = { x, y, bar_w, bar_h };
   murmur_fill_rounded_rect(r, &bar, bar_h / 2, track);
   const SDL_Rect fill = { x, y, bar_w * pct / 100, bar_h };
   if (fill.w >= bar_h) {
      murmur_fill_rounded_rect(r, &fill, bar_h / 2, MURMUR_COLOUR_ACCENT);
   }
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   murmur_draw_text(r, MURMUR_FONT_BODY, figure, x + bar_w + m->pad_tile,
                    y + (bar_h - body_h) / 2, MURMUR_COLOUR_TEXT);
   murmur_draw_hints(r, "Draw on the GamePad  B: skip (no network)");
}
