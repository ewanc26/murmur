#pragma once

/*
 * What the app's files share and nothing else may use: the application state,
 * and the screens' update and draw entry points that app.c dispatches to.
 * The public interface is app/app.h.
 *
 * app.c owns the lifecycle, the job results and the per-frame dispatch;
 * app_home.c the home menu and sign in; app_diag.c the diagnostics screen.
 * Each Colibri screen is its own atom: spaces_view.c, channels_view.c and
 * channel_view.c.
 */

#include "app/app.h"
#include "app/channel_view.h"
#include "app/channels_view.h"
#include "app/entropyview.h"
#include "app/signin.h"
#include "app/spaces_view.h"
#include "atproto/atproto.h"
#include "atproto/session.h"
#include "net/net.h"
#include "ui/imageview.h"
#include "ui/popup.h"
#include "util/buildinfo.h"
#include "util/log.h"
#include "util/paths.h"
#include "util/userdata.h"

#include <curl/curl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Entries on the home menu; app_home.c checks its table against this. */
#define MURMUR_HOME_MENU_COUNT 5

struct murmur_app {
   murmur_screen screen;
   murmur_display_mode display;
   int selected;
   float focus[MURMUR_HOME_MENU_COUNT];

   murmur_signin signin;
   murmur_entropy_view entropy;
   murmur_spaces_view spaces;
   murmur_channels_view channels;
   murmur_channel_view channel;
   murmur_popup popup;
   bool erased_sign_in; /* one was discarded unrevoked: say so once signed in */
   /* Over everything, on both surfaces, while open. */
   murmur_imageview imageview;

   /* A fetch the screen asked for while another request was in flight. The
    * worker takes one job at a time, so it is fired on the first idle frame
    * rather than dropped. */
   murmur_job_kind deferred;

   /* Last completed request's message, shown on the home screen and on
    * whichever Colibri screen is up, so a failure is never silent. */
   char notice[MURMUR_MESSAGE_MAX];
   bool notice_is_error;

   /* The resume attempt is fired from the first update rather than from
    * startup, so the app has already drawn a frame and a slow PDS shows a live
    * screen instead of a black one. */
   bool resume_attempted;

   bool quit;
   uint32_t frames;

   /* Cached once: formatting it every frame would allocate in the render loop. */
   char curl_version[64];
   char sdl_version[32];
};

/* app.c */
void murmur_app_draw_header(murmur_render *r, const char *subtitle);
void murmur_app_draw_notice(const murmur_app *app, murmur_render *r, int y, int width);
void murmur_app_set_notice(murmur_app *app, const char *message, bool is_error);
/* Open the Spaces screen and fetch the list. */
void murmur_app_open_spaces(murmur_app *app);

/* app_home.c */
void murmur_app_update_home(murmur_app *app, const murmur_input *in);
void murmur_app_update_signin(murmur_app *app, const murmur_input *in);
/* Start the sign-in the form holds. */
void murmur_app_submit_signin(murmur_app *app);
void murmur_app_draw_home_tv(murmur_app *app, murmur_render *r);
void murmur_app_draw_home_drc(murmur_app *app, murmur_render *r);
void murmur_app_draw_tv_idle(murmur_render *r);

/* app_diag.c */
void murmur_app_draw_diagnostics(murmur_app *app, murmur_render *r, murmur_surface_id surface);
