/* The diagnostics screen. */

#include "app/app_internal.h"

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

   char lines[20][160];
   int count = 0;

   snprintf(lines[count++], sizeof(lines[0]), "Murmur: %s",
            murmur_build_describe());
   snprintf(lines[count++], sizeof(lines[0]), "Surface: %s (%dx%d) frame %u",
            surface == MURMUR_SURFACE_DRC ? "GamePad" : "TV", m->width, m->height,
            (unsigned) app->frames);
   snprintf(lines[count++], sizeof(lines[0]), "Content: %s",
            murmur_content_root() ? murmur_content_root() : "NOT FOUND");
   snprintf(lines[count++], sizeof(lines[0]), "Data: %s",
            murmur_data_root() ? murmur_data_root() : "NOT FOUND");
   snprintf(lines[count++], sizeof(lines[0]), "Network: %s (%s)",
            murmur_net_status_string(net), murmur_net_local_address());
   snprintf(lines[count++], sizeof(lines[0]), "Trust store: %s",
            ca ? ca : "MISSING - run `make cacert`");
   snprintf(lines[count++], sizeof(lines[0]), "%s / %s",
            app->sdl_version, app->curl_version);
   snprintf(lines[count++], sizeof(lines[0]), "ATProto SDK: %s",
            murmur_atproto_sdk_version());
   snprintf(lines[count++], sizeof(lines[0]), "SDK status: %s",
            murmur_atproto_status_string());
   snprintf(lines[count++], sizeof(lines[0]), "Sign-in: %s",
            blocker ? blocker : "available");
   snprintf(lines[count++], sizeof(lines[0]), "Net worker: %s",
            murmur_session_threaded() ? "background thread"
                                      : "SYNCHRONOUS - requests stall the frame");

   snprintf(lines[count++], sizeof(lines[0]), "Colibri AppView: %s",
            MURMUR_COLIBRI_APPVIEW);
   switch (murmur_session_state()) {
      case MURMUR_AUTH_SIGNED_IN:
         snprintf(lines[count++], sizeof(lines[0]), "Session: %s at %s",
                  murmur_session_handle(), murmur_session_service());
         break;
      case MURMUR_AUTH_WORKING:
         snprintf(lines[count++], sizeof(lines[0]), "Session: request in flight");
         break;
      case MURMUR_AUTH_SIGNED_OUT:
      default:
         snprintf(lines[count++], sizeof(lines[0]), "Session: signed out%s",
                  murmur_session_has_saved() ? " (credentials stored)" : "");
         break;
   }

   snprintf(lines[count++], sizeof(lines[0]), "Font: %s",
            murmur_render_has_font(r) ? "loaded" : "MISSING");

   /* The GamePad panel is 480px tall and this list is long, so it drops to the
    * caption scale there rather than scrolling. The TV keeps body size. */
   const murmur_font_id font = (surface == MURMUR_SURFACE_DRC) ? MURMUR_FONT_CAPTION
                                                               : MURMUR_FONT_BODY;

   const int top = murmur_content_top(r);
   SDL_Rect panel = { m->pad_edge, top, m->width - 2 * m->pad_edge,
                      m->height - top - m->pad_edge - 40 };
   murmur_draw_tile(r, &panel, 0.0f);

   /* Squeeze the pitch so every line fits the panel instead of spilling. */
   int line_h = murmur_font_line_height(r, font) + m->line_gap;
   const int fit = (panel.h - 2 * m->pad_tile) / (count > 0 ? count : 1);
   if (fit < line_h) {
      line_h = fit;
   }
   for (int i = 0; i < count; i++) {
      bool bad = (strstr(lines[i], "NOT FOUND") != NULL) ||
                 (strstr(lines[i], "MISSING") != NULL) ||
                 (strstr(lines[i], "SYNCHRONOUS") != NULL) ||
                 (blocker != NULL && strncmp(lines[i], "Sign-in:", 8) == 0) ||
                 (net != MURMUR_NET_UP && strncmp(lines[i], "Network:", 8) == 0);

      murmur_draw_text_wrapped(r, font, lines[i],
                               panel.x + m->pad_tile, panel.y + m->pad_tile + i * line_h,
                               panel.w - 2 * m->pad_tile, 1,
                               bad ? MURMUR_COLOUR_ERROR : MURMUR_COLOUR_TEXT);
   }

}
