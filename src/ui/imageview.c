#include "ui/imageview.h"

#include "ui/imagecache.h"
#include "ui/theme.h"

#include <stdio.h>
#include <string.h>

static bool
is_picture(const murmur_attachment *a)
{
   return (a->kind == MURMUR_MEDIA_IMAGE || a->kind == MURMUR_MEDIA_GIF) &&
          (a->preview[0] || a->url[0]);
}

int
murmur_imageview_count(const murmur_message *msg)
{
   int n = 0;
   for (int i = 0; msg && i < msg->attachment_count; i++) {
      n += is_picture(&msg->attachments[i]);
   }
   return n;
}

bool
murmur_media_source(const murmur_attachment *a, const char *variant, char *key, size_t key_cap,
                    char *url, size_t url_cap)
{
   if (!a || !variant || !key || !url || key_cap == 0 || url_cap == 0) {
      return false;
   }
   key[0] = url[0] = '\0';
   /* Only a resizable image has a preview link, and only a blob link takes a
    * variant; anything else is fetched as served. */
   const char *base = a->preview[0] ? a->preview : a->url;
   if (!base[0]) {
      return false;
   }
   if (!a->preview[0] || !murmur_colibri_media_variant(base, variant, url, url_cap)) {
      if (strlen(base) >= url_cap) {
         return false;
      }
      snprintf(url, url_cap, "%s", base);
      variant = a->preview[0] ? variant : "as-served";
   }
   const char *id = a->key[0] ? a->key : base;
   int n = snprintf(key, key_cap, "%s %s", id, variant);
   return n > 0 && (size_t) n < key_cap;
}

void
murmur_imageview_open(murmur_imageview *view, const murmur_message *msg)
{
   if (!view || !msg || murmur_imageview_count(msg) == 0) {
      return;
   }
   view->image_count = 0;
   for (int i = 0; i < msg->attachment_count; i++) {
      if (is_picture(&msg->attachments[i])) {
         view->images[view->image_count++] = msg->attachments[i];
      }
   }
   view->index = 0;
   view->open = true;
   view->hit_valid = false;
}

void
murmur_imageview_close(murmur_imageview *view)
{
   if (!view) {
      return;
   }
   view->open = false;
   view->image_count = 0;
   view->hit_valid = false;
}

bool
murmur_imageview_update(murmur_imageview *view, const murmur_input *in)
{
   if (!view || !in || !view->open) {
      return false;
   }

   if (murmur_input_pressed(in, MURMUR_BTN_BACK) || murmur_input_pressed(in, MURMUR_BTN_CONFIRM)) {
      murmur_imageview_close(view);
      return true;
   }

   if (view->image_count > 1) {
      if (murmur_input_pressed(in, MURMUR_BTN_RIGHT)) {
         view->index = (view->index + 1) % view->image_count;
      } else if (murmur_input_pressed(in, MURMUR_BTN_LEFT)) {
         view->index = (view->index + view->image_count - 1) % view->image_count;
      }
   }

   if (view->hit_valid && in->touch_ended && murmur_input_tapped(in, &view->hit_close)) {
      murmur_imageview_close(view);
   }

   return true;
}

void
murmur_imageview_draw(murmur_imageview *view, murmur_render *r)
{
   if (!view || !r || !view->open || view->image_count <= 0) {
      return;
   }
   if (view->index < 0 || view->index >= view->image_count) {
      return;
   }

   const murmur_metrics *m = murmur_render_metrics(r);
   const murmur_attachment *img = &view->images[view->index];

   /* Edge to edge: this screen exists to show the picture as large as the
    * output allows. */
   const SDL_Rect full = {0, 0, m->width, m->height};
   murmur_fill_rect(r, &full, MURMUR_COLOUR_BG_TOP);

   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int hint_h = murmur_font_line_height(r, MURMUR_FONT_BODY) + 2 * m->pad_edge;
   const char *alt = img->alt[0] ? img->alt : NULL;
   int alt_lines = alt ? murmur_text_wrapped_lines(r, MURMUR_FONT_CAPTION, alt,
                                                   m->width - 2 * m->pad_edge) : 0;
   if (alt_lines > 3) {
      alt_lines = 3;
   }
   const int alt_h = alt ? alt_lines * caption_h + m->pad_edge : 0;
   const SDL_Rect box = {0, 0, m->width, m->height - alt_h - hint_h};

   char key[MURMUR_IMAGECACHE_URL_MAX], url[MURMUR_IMAGECACHE_URL_MAX];
   murmur_imagecache *viewer = murmur_render_viewer(r);
   SDL_Texture *texture = NULL;
   int tex_w = 0, tex_h = 0;
   if (viewer && murmur_media_source(img, "timeline", key, sizeof key, url, sizeof url)) {
      texture = murmur_imagecache_get(viewer, r, key, url, &tex_w, &tex_h);
   }

   int dst_w = box.w, dst_h = box.h;
   if (texture) {
      murmur_image_contain_fit(box.w, box.h, tex_w, tex_h, &dst_w, &dst_h);
      const SDL_Rect dst = {(m->width - dst_w) / 2, (box.h - dst_h) / 2, dst_w, dst_h};
      murmur_draw_texture(r, texture, &dst);
   } else {
      /* The declared ratio as a frame, so the screen reads as loading. */
      murmur_image_contain_fit(box.w, box.h, img->width ? img->width : 4,
                               img->height ? img->height : 3, &dst_w, &dst_h);
      const SDL_Rect frame = {(m->width - dst_w) / 2, (box.h - dst_h) / 2, dst_w, dst_h};
      murmur_fill_rounded_rect(r, &frame, m->tile_radius, MURMUR_COLOUR_TILE);
      const bool failed = viewer && key[0] && murmur_imagecache_failed(viewer, key);
      const char *note = failed ? "Could not load this picture" : "Loading...";
      int w = 0;
      murmur_text_size(r, MURMUR_FONT_CAPTION, note, &w, NULL);
      murmur_draw_text(r, MURMUR_FONT_CAPTION, note, frame.x + (frame.w - w) / 2,
                       frame.y + (frame.h - caption_h) / 2,
                       failed ? MURMUR_COLOUR_ERROR : MURMUR_COLOUR_TEXT_DIM);
   }

   if (alt) {
      murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, alt, m->pad_edge, box.h + m->pad_edge / 2,
                               m->width - 2 * m->pad_edge, alt_lines, MURMUR_COLOUR_TEXT_DIM);
   }

   if (view->image_count > 1) {
      char count[32];
      snprintf(count, sizeof(count), "%d of %d", view->index + 1, view->image_count);
      int w = 0;
      murmur_text_size(r, MURMUR_FONT_CAPTION, count, &w, NULL);
      murmur_draw_text(r, MURMUR_FONT_CAPTION, count, m->width - m->pad_edge - w, m->pad_edge,
                       MURMUR_COLOUR_TEXT_DIM);
   }

   murmur_draw_hints(r, view->image_count > 1 ? "B: close   Left/Right: pictures" : "B: close");

   view->hit_close = full;
   view->hit_valid = true;
}
