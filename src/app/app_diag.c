/* The diagnostics screen. */

#include "app/app_internal.h"
#include "net/http.h"
#include "ui/imagecache.h"
#include "util/memreport.h"

void
murmur_app_draw_diagnostics(murmur_app *app, murmur_render *r, murmur_surface_id surface)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   murmur_draw_page_title(r, "Diagnostics", "Paths, network and libraries");

   /*
    * This screen exists because there is no emulator (AGENTS.md §10). It is
    * the fastest way to confirm, on the console itself, that asset paths
    * resolved, the network came up, the TLS trust store is present and the
    * session layer can run — the things that block everything downstream.
    */
   const murmur_net_status net = murmur_net_get_status();
   const char *ca = murmur_session_ca_path();
   const char *blocker = murmur_session_blocker();

   /* One label and one value per row. A row is flagged when its value is the
    * thing that blocks everything downstream, and only the value turns red. */
   struct diag_row {
      const char *label;
      char value[160];
      bool bad;
   };
   struct diag_row rows[20];
   int count = 0;
#define ROW(lbl, isbad, ...)                                                      \
   do {                                                                         \
      rows[count].label = (lbl);                                                \
      snprintf(rows[count].value, sizeof rows[count].value, __VA_ARGS__);       \
      rows[count].bad = (isbad);                                                \
      count++;                                                                  \
   } while (0)

   ROW("Murmur", false, "%s", murmur_build_describe());
   ROW("Surface", false, "%s (%dx%d) frame %u",
       surface == MURMUR_SURFACE_DRC ? "GamePad" : "TV", m->width, m->height,
       (unsigned) app->frames);
   ROW("Content", !murmur_content_root(), "%s",
       murmur_content_root() ? murmur_content_root() : "NOT FOUND");
   ROW("Data", !murmur_data_root(), "%s", murmur_data_root() ? murmur_data_root() : "NOT FOUND");
   /* Murmur's own directory number, never the console's user ID. */
   if (murmur_userdata_status() == MURMUR_USERDATA_READY) {
      const bool held = murmur_userdata_legacy_held();
      const bool back = murmur_userdata_legacy_may_return();
      ROW("Profile", held || back, "users/%d%s", murmur_userdata_profile(),
          back ? " - older sign-in may return"
               : held ? " - older sign-in held" : "");
   } else {
      ROW("Profile", true, "%s - sign-in is not saved",
          murmur_userdata_status() == MURMUR_USERDATA_NO_STORAGE
             ? "no storage" : "user not identified");
   }
   ROW("Network", net != MURMUR_NET_UP, "%s (%s)", murmur_net_status_string(net),
       murmur_net_local_address());
   ROW("Trust store", !ca, "%s", ca ? ca : "MISSING - run `make cacert`");
   ROW("Media", murmur_http_get_state() != MURMUR_HTTP_STATE_READY, "%s%s", murmur_http_reason(),
       murmur_imagecache_supported() ? "" : " (no image decoder in this build)");
   char mem[160];
   murmur_mem_format(murmur_mem_sample_cached(SDL_GetTicks()), mem, sizeof mem);
   ROW("Memory", false, "%s", mem);
   ROW("Libraries", false, "%s / %s", app->sdl_version, app->curl_version);
   ROW("ATProto SDK", false, "%s", murmur_atproto_sdk_version());
   ROW("SDK status", false, "%s", murmur_atproto_status_string());
   ROW("Sign-in", blocker != NULL, "%s", blocker ? blocker : "available");
   ROW("Net worker", !murmur_session_threaded(), "%s",
       murmur_session_threaded() ? "background thread" : "SYNCHRONOUS - requests stall the frame");
   ROW("AppView", false, "%s", MURMUR_COLIBRI_APPVIEW);
   switch (murmur_session_state()) {
      case MURMUR_AUTH_SIGNED_IN:
         ROW("Session", false, "%s at %s", murmur_session_handle(), murmur_session_service());
         break;
      case MURMUR_AUTH_WORKING:
         ROW("Session", false, "request in flight");
         break;
      case MURMUR_AUTH_SIGNED_OUT:
      default:
         ROW("Session", false, "signed out%s",
             murmur_session_has_saved() ? " (credentials stored)" : "");
         break;
   }
   ROW("Font", !murmur_render_has_font(r), "%s", murmur_render_has_font(r) ? "loaded" : "MISSING");
#undef ROW

   /* The GamePad panel is 480px tall and this list is long, so it drops to the
    * caption scale there rather than scrolling. The TV keeps body size. */
   const murmur_font_id font = (surface == MURMUR_SURFACE_DRC) ? MURMUR_FONT_CAPTION
                                                               : MURMUR_FONT_BODY;

   const int top = murmur_content_top(r);
   SDL_Rect panel = { m->pad_edge, top, m->width - 2 * m->pad_edge,
                      murmur_content_bottom(r) - top };
   murmur_draw_tile(r, &panel, 0.0f);

   /* Squeeze the pitch so every row fits the panel instead of spilling. */
   int line_h = murmur_font_line_height(r, font) + m->line_gap;
   const int fit = (panel.h - 2 * m->pad_tile) / (count > 0 ? count : 1);
   if (fit < line_h) {
      line_h = fit;
   }
   int label_w = 0;
   for (int i = 0; i < count; i++) {
      int w = 0;
      murmur_text_size(r, font, rows[i].label, &w, NULL);
      if (w > label_w) {
         label_w = w;
      }
   }
   const int label_x = panel.x + m->pad_tile;
   const int value_x = label_x + label_w + m->gap;
   const int value_w = panel.x + panel.w - m->pad_tile - value_x;
   for (int i = 0; i < count; i++) {
      const int y = panel.y + m->pad_tile + i * line_h;
      murmur_draw_text(r, font, rows[i].label, label_x, y, MURMUR_COLOUR_TEXT_DIM);
      murmur_draw_text_fitted(r, font, rows[i].value, value_x, y, value_w,
                              rows[i].bad ? MURMUR_COLOUR_ERROR : MURMUR_COLOUR_TEXT);
   }
}
