/*
 * Murmur — a native Colibri (AT Protocol group chat) client for the Wii U (Aroma).
 *
 * Entry point and frame loop only; everything else lives under app/, ui/,
 * input/, net/ and util/.
 *
 * ProcUI ownership
 * ----------------
 * Murmur does NOT call ProcUIInit/ProcUIProcessMessages/ProcUIShutdown. The
 * SDL2 Wii U video driver already does: WIIU_VideoInit calls ProcUIInitEx and
 * registers the acquire/release/save callbacks, WIIU_PumpEvents calls
 * ProcUIProcessMessages and translates the result into SDL_QUIT and the
 * SDL_APP_* lifecycle events, and WIIU_VideoQuit calls ProcUIShutdown.
 *
 * Driving ProcUI from here as well would mean two consumers racing for the
 * same message queue — each ProcUIProcessMessages call consumes messages, so
 * whichever loop ran first would eat the foreground-release notifications the
 * other needed. That is a fast route to an app that will not return to the
 * Wii U Menu. AGENTS.md §9's "handle every foreground/background transition"
 * requirement is therefore met by handling the SDL_APP_* events below.
 */

#include "app/app.h"
#include "atproto/atproto.h"
#include "audio/sound.h"
#include "atproto/session.h"
#include "input/input.h"
#include "net/net.h"
#include "ui/imagecache.h"
#include "ui/render.h"
#include "ui/theme.h"
#include "util/buildinfo.h"
#include "util/log.h"
#include "util/memreport.h"
#include "util/paths.h"
#include "util/user.h"
#include "util/userdata.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <stdio.h>
#include <stdlib.h>

#define FONT_FILE "font.ttf"

/* How often the heap figures go to the log. */
#define MEM_LOG_EVERY_MS 60000u

/* Frame budget. The Wii U presents at 60Hz; this only bounds the loop when
 * vsync is not gating it (for example while backgrounded). */
#define FRAME_DELAY_MS 16

typedef struct {
   murmur_render *tv;
   murmur_render *drc;
   murmur_app *app;
   murmur_input input;

   /* Colibri's media: thumbnails in a channel, and the full-size viewer, one
    * cache per surface because a texture belongs to one renderer. */
   murmur_imagecache *tv_thumbs;
   murmur_imagecache *drc_thumbs;
   murmur_imagecache *tv_viewer;
   murmur_imagecache *drc_viewer;
   bool images_up;

   bool sdl_up;
   bool ttf_up;
   bool net_up;
   bool foreground;
   bool running;
} murmur_context;

static void
shutdown_all(murmur_context *ctx)
{
   /* Before anything is freed, so it shows what the session was using. */
   murmur_mem_log("shutdown");

   /* Reverse creation order. The Wii U does not forgive leaked GPU resources
    * (AGENTS.md §9), so this runs on every exit path including failures. */
   if (ctx->app) {
      murmur_app_destroy(ctx->app);
      ctx->app = NULL;
   }

   /* Loader threads joined and textures freed while the renderers are up. */
   murmur_imagecache **caches[] = {&ctx->drc_viewer, &ctx->tv_viewer, &ctx->drc_thumbs,
                                   &ctx->tv_thumbs};
   for (size_t i = 0; i < sizeof caches / sizeof caches[0]; i++) {
      if (*caches[i]) {
         murmur_imagecache_destroy(*caches[i]);
         *caches[i] = NULL;
      }
   }
   if (ctx->tv) {
      murmur_render_set_thumbs(ctx->tv, NULL);
      murmur_render_set_viewer(ctx->tv, NULL);
   }
   if (ctx->drc) {
      murmur_render_set_thumbs(ctx->drc, NULL);
      murmur_render_set_viewer(ctx->drc, NULL);
   }
   if (ctx->images_up) {
      murmur_images_shutdown();
      ctx->images_up = false;
   }

   /* Before murmur_atproto_shutdown(): the worker thread owns a wf_agent, so
    * it has to be joined and its session freed while Wolfram's platform layer
    * is still up. */
   murmur_session_shutdown();

   murmur_atproto_shutdown();

   murmur_input_shutdown();

   if (ctx->net_up) {
      murmur_net_shutdown();
      ctx->net_up = false;
   }

   if (ctx->drc) {
      murmur_render_destroy(ctx->drc);
      ctx->drc = NULL;
   }
   if (ctx->tv) {
      murmur_render_destroy(ctx->tv);
      ctx->tv = NULL;
   }

   murmur_sound_shutdown();

   if (ctx->ttf_up) {
      TTF_Quit();
      ctx->ttf_up = false;
   }
   if (ctx->sdl_up) {
      /* Takes ProcUI down with it — see the note at the top of this file. */
      SDL_Quit();
      ctx->sdl_up = false;
   }

   MURMUR_LOGI("murmur shutting down");
   murmur_log_shutdown();
   murmur_paths_shutdown();
}

static bool
startup(murmur_context *ctx)
{
   /* Paths first: logging wants a file sink on the SD card. */
   bool have_content = murmur_paths_init();

   murmur_log_init();
   MURMUR_LOGI("murmur %s", murmur_build_describe());
   murmur_paths_log();

   if (!have_content) {
      MURMUR_LOGE("bundled content not found — check the WUHB was built with "
                  "romfs/ as its content directory");
      /* Not fatal: the app still boots and the diagnostics screen will say so,
       * which is more useful on hardware than a silent failure to start. */
   }

   /* Before anything reads the sign-in, which belongs to whoever is using the
    * console. Not fatal; with no user it is neither loaded nor saved. */
   murmur_userdata_init(murmur_user_persistent_id());

   if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) < 0) {
      MURMUR_LOGE("SDL_Init failed: %s", SDL_GetError());
      return false;
   }
   ctx->sdl_up = true;

   if (TTF_Init() < 0) {
      MURMUR_LOGE("TTF_Init failed: %s", TTF_GetError());
      return false;
   }
   ctx->ttf_up = true;

   char font_path[MURMUR_PATH_MAX];
   if (!murmur_content_path(font_path, sizeof(font_path), FONT_FILE)) {
      /* Give TTF_OpenFont something to fail on with a legible message rather
       * than passing it an uninitialised buffer. */
      snprintf(font_path, sizeof(font_path), "%s", FONT_FILE);
      MURMUR_LOGE("could not resolve a path for %s", FONT_FILE);
   }
   MURMUR_LOGI("font path: %s", font_path);

   /* TV is created with prevent_swap so the GamePad, presented second,
    * performs the single scanbuffer swap for the frame. */
   ctx->tv = murmur_render_create(MURMUR_SURFACE_TV, font_path, true);
   if (!ctx->tv) {
      return false;
   }

   ctx->drc = murmur_render_create(MURMUR_SURFACE_DRC, font_path, false);
   if (!ctx->drc) {
      return false;
   }

   /* Not fatal: the app is fully usable silent. */
   murmur_sound_init();

   ctx->net_up = murmur_net_init();

   /* Not fatal: the diagnostics screen reports the SDK status either way. */
   murmur_atproto_init();

   /* Also not fatal. It returns false when signing in could not work — no
    * Wolfram, or no bundled trust store — and the app still boots so the
    * diagnostics screen can say which. */
   murmur_session_init();

   /* Media, as Cobalt starts its images: after murmur_session_init(), which
    * resolves the trust store and seeds the TLS generator. Not fatal; without
    * it a channel shows each picture's name where the picture would be. */
   ctx->images_up = murmur_images_init(murmur_session_ca_path());
   if (ctx->images_up) {
      /* Colibri's thumbnail rendition is 320 px; a tile is never larger. */
      ctx->tv_thumbs = murmur_imagecache_create(320, MURMUR_IMAGE_FIT_CONTAIN);
      ctx->drc_thumbs = murmur_imagecache_create(320, MURMUR_IMAGE_FIT_CONTAIN);
      murmur_render_set_thumbs(ctx->tv, ctx->tv_thumbs);
      murmur_render_set_thumbs(ctx->drc, ctx->drc_thumbs);
      /* The viewer at the surface's own height, a picture at a time. */
      ctx->tv_viewer = murmur_imagecache_create_sized(720, MURMUR_IMAGE_FIT_CONTAIN,
                                                      MURMUR_IMAGECACHE_VIEWER_ENTRIES,
                                                      MURMUR_IMAGECACHE_VIEWER_LOADERS);
      ctx->drc_viewer = murmur_imagecache_create_sized(480, MURMUR_IMAGE_FIT_CONTAIN,
                                                       MURMUR_IMAGECACHE_VIEWER_ENTRIES,
                                                       MURMUR_IMAGECACHE_VIEWER_LOADERS);
      murmur_render_set_viewer(ctx->tv, ctx->tv_viewer);
      murmur_render_set_viewer(ctx->drc, ctx->drc_viewer);
   } else {
      MURMUR_LOGW("media unavailable: channels show names where pictures would be");
   }

   murmur_input_init(&ctx->input);

   ctx->app = murmur_app_create();
   if (!ctx->app) {
      return false;
   }

   ctx->foreground = true;
   ctx->running = true;
   return true;
}

static void
pump_events(murmur_context *ctx)
{
   SDL_Event event;
   while (SDL_PollEvent(&event)) {
      switch (event.type) {
         case SDL_QUIT:
            /* Sent by WIIU_PumpEvents when ProcUI reports it is exiting, e.g.
             * the user closed the app from the HOME menu overlay. */
            MURMUR_LOGI("SDL_QUIT received — returning to the Wii U Menu");
            ctx->running = false;
            break;

         case SDL_APP_WILLENTERBACKGROUND:
            /* The foreground is about to be released; stop drawing. Touching
             * GX2 after this point is what leaves a console hung. */
            MURMUR_LOGI("entering background");
            ctx->foreground = false;
            break;

         case SDL_APP_DIDENTERFOREGROUND:
            MURMUR_LOGI("returned to foreground");
            ctx->foreground = true;
            /* Textures do not survive a foreground release, so anything cached
             * against the old GPU context has to go. */
            murmur_render_flush_text_cache(ctx->tv);
            murmur_render_flush_text_cache(ctx->drc);
            murmur_imagecache_flush(ctx->tv_thumbs);
            murmur_imagecache_flush(ctx->drc_thumbs);
            murmur_imagecache_flush(ctx->tv_viewer);
            murmur_imagecache_flush(ctx->drc_viewer);
            break;

         case SDL_APP_TERMINATING:
            MURMUR_LOGI("SDL_APP_TERMINATING received");
            ctx->running = false;
            break;

         default:
            murmur_input_handle_event(&ctx->input, &event);
            break;
      }
   }
}

int
main(int argc, char **argv)
{
   (void) argc;
   (void) argv;

   murmur_context ctx;
   SDL_memset(&ctx, 0, sizeof(ctx));

   if (!startup(&ctx)) {
      MURMUR_LOGE("startup failed — exiting");
      shutdown_all(&ctx);
      return EXIT_FAILURE;
   }

   MURMUR_LOGI("murmur running");
   murmur_mem_log("start-up");
   uint32_t mem_logged = SDL_GetTicks();

   /* Per-phase frame cost, logged every FRAME_STATS_EVERY frames so a hardware
    * run can say where the time goes (update, TV draw, GamePad draw+swap). */
   uint32_t acc_update = 0, acc_tv = 0, acc_drc = 0, max_frame = 0, frames = 0;
   uint32_t stats_t0 = SDL_GetTicks();

   while (ctx.running) {
      const uint32_t now = SDL_GetTicks();

      murmur_input_begin_frame(&ctx.input, now);
      pump_events(&ctx);
      murmur_input_end_frame(&ctx.input, now);

      if (!ctx.running) {
         break;
      }

      if (!ctx.foreground) {
         /* Backgrounded: keep pumping so ProcUI messages continue to flow
          * through SDL, but draw nothing and do not spin the CPU. */
         SDL_Delay(FRAME_DELAY_MS);
         continue;
      }

      if (now - mem_logged >= MEM_LOG_EVERY_MS) {
         murmur_mem_log("running");
         mem_logged = now;
      }

      const uint32_t t_update = SDL_GetTicks();
      murmur_app_update(ctx.app, &ctx.input, now);

      if (murmur_app_should_quit(ctx.app)) {
         MURMUR_LOGI("app requested exit");
         break;
      }

      const uint32_t t_tv = SDL_GetTicks();
      /* TV first (no swap), GamePad second (swaps both). */
      /* Decoded media becomes textures here, on the main thread only. */
      murmur_imagecache_pump(ctx.tv_thumbs, ctx.tv);
      murmur_imagecache_pump(ctx.drc_thumbs, ctx.drc);
      murmur_imagecache_pump(ctx.tv_viewer, ctx.tv);
      murmur_imagecache_pump(ctx.drc_viewer, ctx.drc);

      murmur_render_begin(ctx.tv);
      murmur_app_draw(ctx.app, ctx.tv, MURMUR_SURFACE_TV);
      murmur_render_end(ctx.tv);

      const uint32_t t_drc = SDL_GetTicks();
      murmur_render_begin(ctx.drc);
      murmur_app_draw(ctx.app, ctx.drc, MURMUR_SURFACE_DRC);
      murmur_render_end(ctx.drc);

      const uint32_t t_end = SDL_GetTicks();
      acc_update += t_tv - t_update;
      acc_tv += t_drc - t_tv;
      acc_drc += t_end - t_drc;
      if (t_end - now > max_frame) max_frame = t_end - now;
      if (++frames == 120) {
         const uint32_t span = t_end - stats_t0;
         MURMUR_LOGI("perf: %u frames in %u ms (%.1f fps) | avg ms update %.1f "
                     "tv %.1f drc %.1f | worst frame %u ms",
                     frames, span, span ? 1000.0 * frames / span : 0.0,
                     (double) acc_update / frames, (double) acc_tv / frames,
                     (double) acc_drc / frames, max_frame);
         acc_update = acc_tv = acc_drc = max_frame = frames = 0;
         stats_t0 = t_end;
      }
   }

   shutdown_all(&ctx);
   return EXIT_SUCCESS;
}
