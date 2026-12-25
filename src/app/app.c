#include "app/app_internal.h"
#include "audio/sound.h"
#include "cache/session_store.h"

#include <stdio.h>
#include <string.h>

/* Focus animation, in units of "fraction of the way there per frame". */
#define FOCUS_RATE 0.25f

murmur_app *
murmur_app_create(void)
{
   murmur_app *app = (murmur_app *) calloc(1, sizeof(murmur_app));
   if (!app) {
      MURMUR_LOGE("out of memory allocating app state");
      return NULL;
   }

   app->screen = MURMUR_SCREEN_HOME;
   app->display = MURMUR_DISPLAY_DUAL;
   app->selected = 1; /* Sign in -- the one thing worth doing on run one. */

   murmur_signin_init(&app->signin);
   murmur_spaces_view_init(&app->spaces);
   murmur_channels_view_init(&app->channels);
   murmur_channel_view_init(&app->channel);

   /* An install made without `make bundle` has no entropy seed, and without
    * one Murmur will not use the network: ask for one before anything else.
    * This is Cobalt's first-run ritual, unchanged. */
   {
      char seed_path[256];
      if (murmur_atproto_needs_seed() && murmur_atproto_seed_path(seed_path, sizeof(seed_path))) {
         const uint64_t extra[2] = { (uint64_t) SDL_GetPerformanceCounter(),
                                     (uint64_t) SDL_GetTicks() };
         murmur_entropy_view_init(&app->entropy, seed_path, extra, sizeof(extra));
         app->screen = MURMUR_SCREEN_ENTROPY;
      }
   }

   /* Said up front: otherwise a sign-in that is gone on the next start looks
    * like a fault in it. */
   if (murmur_userdata_status() == MURMUR_USERDATA_NO_USER) {
      murmur_app_set_notice(app, "Console user not identified, so your sign-in "
                                 "will not be saved.", true);
   } else if (murmur_userdata_status() == MURMUR_USERDATA_NO_STORAGE) {
      murmur_app_set_notice(app, "No folder on the SD card for this user, so "
                                 "your sign-in will not be saved.", true);
   } else if (murmur_userdata_legacy_may_return()) {
      murmur_app_set_notice(app, "An older sign-in on the card may come back.", true);
   } else if (murmur_userdata_legacy_held() && !murmur_session_has_saved()) {
      murmur_app_set_notice(app, "An older sign-in on the card was not used. "
                                 "Sign in again.", true);
   }

   curl_version_info_data *curl_info = curl_version_info(CURLVERSION_NOW);
   snprintf(app->curl_version, sizeof(app->curl_version), "curl %s / %s",
            curl_info ? curl_info->version : "?",
            (curl_info && curl_info->ssl_version) ? curl_info->ssl_version : "no TLS");

   SDL_version linked;
   SDL_GetVersion(&linked);
   snprintf(app->sdl_version, sizeof(app->sdl_version), "SDL %u.%u.%u", linked.major,
            linked.minor, linked.patch);

   MURMUR_LOGI("app up: %s, %s", app->sdl_version, app->curl_version);
   return app;
}

void
murmur_app_destroy(murmur_app *app)
{
   if (app) {
      /* The password buffer lives in this allocation; do not hand it back to
       * the heap still holding one. */
      murmur_signin_clear_password(&app->signin);
   }
   free(app);
}

murmur_display_mode
murmur_app_display(const murmur_app *app)
{
   return app ? app->display : MURMUR_DISPLAY_DUAL;
}

murmur_screen
murmur_app_screen(const murmur_app *app)
{
   return app ? app->screen : MURMUR_SCREEN_HOME;
}

const murmur_popup *
murmur_app_popup(const murmur_app *app)
{
   return (app && app->popup.open) ? &app->popup : NULL;
}

int
murmur_app_home_selection(const murmur_app *app)
{
   return app ? app->selected : 0;
}

bool
murmur_app_should_quit(const murmur_app *app)
{
   return app && app->quit;
}

void
murmur_app_set_notice(murmur_app *app, const char *message, bool is_error)
{
   snprintf(app->notice, sizeof(app->notice), "%s", message ? message : "");
   app->notice_is_error = is_error;
}

/* --- fetching --- */

/* Start the fetch the current Colibri screen shows. A refused start (another
 * request in flight) is remembered and retried on the first idle frame. */
static void
fetch_for(murmur_app *app, murmur_job_kind kind)
{
   bool began = false;
   switch (kind) {
      case MURMUR_JOB_SPACES:
         began = murmur_session_begin_spaces();
         break;
      case MURMUR_JOB_CHANNELS:
         began = murmur_session_begin_channels(app->channels.space_did);
         break;
      case MURMUR_JOB_MESSAGES:
         began = murmur_session_begin_messages(app->channel.channel);
         break;
      default:
         return;
   }
   app->deferred = began ? MURMUR_JOB_NONE : kind;
}

void
murmur_app_open_spaces(murmur_app *app)
{
   murmur_spaces_view_rewind(&app->spaces);
   app->screen = MURMUR_SCREEN_SPACES;
   fetch_for(app, MURMUR_JOB_SPACES);
}

static void
handle_job_result(murmur_app *app, const murmur_job_result *result)
{
   switch (result->kind) {
      case MURMUR_JOB_OAUTH:
      case MURMUR_JOB_OAUTH_CONSOLE:
      case MURMUR_JOB_LOGIN:
         if (result->ok) {
            /* Wolfram has its own copy now, so this one has no reason to live
             * any longer. */
            murmur_signin_clear_password(&app->signin);
            murmur_signin_set_status(&app->signin, "", false);

            char message[MURMUR_MESSAGE_MAX];
            const bool erased_one = app->erased_sign_in;
            app->erased_sign_in = false;
            if (erased_one) {
               /* The revocation warning first; any other caveat after it. */
               snprintf(message, sizeof(message),
                        "Signed in. The erased sign-in was not revoked: check account "
                        "settings. %.110s", result->message);
               murmur_app_set_notice(app, message, true);
            } else if (result->message[0]) {
               /* Signed in, but with a caveat worth repeating verbatim. */
               snprintf(message, sizeof(message), "%s", result->message);
               murmur_app_set_notice(app, message, true);
            } else {
               snprintf(message, sizeof(message), "Signed in as %s", murmur_session_handle());
               murmur_app_set_notice(app, message, false);
            }
            /* Land on the Spaces, not on a confirmation screen. */
            murmur_app_open_spaces(app);
         } else {
            murmur_signin_set_status(&app->signin, result->message, true);
            app->signin.offer_discard = result->can_discard;
         }
         break;

      case MURMUR_JOB_RESUME:
         if (result->ok) {
            char message[MURMUR_MESSAGE_MAX];
            snprintf(message, sizeof(message), "Signed in as %s", murmur_session_handle());
            murmur_app_set_notice(app, result->message[0] ? result->message : message,
                                  result->message[0] != '\0');
            /* Warm the Spaces list while the person is still on the menu, so
             * opening it shows today's list rather than the cached one. */
            app->selected = 0;
            fetch_for(app, MURMUR_JOB_SPACES);
         } else {
            /* A failed resume is not an error anyone asked for, so it lands on
             * the home screen as a notice rather than in the sign-in form. */
            murmur_app_set_notice(app, result->message, true);
         }
         break;

      case MURMUR_JOB_LOGOUT:
         /* A message means the server did not confirm the revocation. */
         murmur_app_set_notice(app, result->message[0] ? result->message : "Signed out.",
                               result->message[0] != '\0');
         murmur_signin_init(&app->signin);
         murmur_spaces_view_init(&app->spaces);
         murmur_channels_view_init(&app->channels);
         murmur_channel_view_init(&app->channel);
         app->deferred = MURMUR_JOB_NONE;
         app->screen = MURMUR_SCREEN_HOME;
         app->selected = 1;
         break;

      case MURMUR_JOB_SEND:
         if (result->ok) {
            murmur_channel_view_sent(&app->channel);
            murmur_app_set_notice(app, result->message, false);
         } else {
            /* The draft stays; Y tries again. */
            murmur_app_set_notice(app, result->message, true);
         }
         break;

      case MURMUR_JOB_SPACES:
      case MURMUR_JOB_CHANNELS:
      case MURMUR_JOB_MESSAGES:
         /* A failed refresh keeps the cached list on screen and says why. */
         murmur_app_set_notice(app, result->ok ? "" : result->message, !result->ok);
         break;

      default:
         break;
   }
}

static void
popup_choose(murmur_app *app, int index)
{
   if (index < 0 || index >= app->popup.count) {
      return;
   }
   const murmur_popup_kind kind = app->popup.items[index].kind;
   murmur_popup_close(&app->popup);
   if (kind == MURMUR_POPUP_SIGN_OUT) {
      MURMUR_LOGI("app: signing out");
      murmur_session_begin_logout();
   } else if (kind == MURMUR_POPUP_DISCARD_OAUTH) {
      switch (murmur_session_discard_oauth()) {
         case MURMUR_OAUTH_DISCARD_ERASED:
            app->signin.offer_discard = false;
            app->erased_sign_in = true;
            murmur_app_submit_signin(app);
            break;
         case MURMUR_OAUTH_DISCARD_REFUSED:
            murmur_signin_set_status(&app->signin,
                                     "Nothing erased. Restart and retry. If it repeats, delete the "
                                     "oauth files in users/<n>/: see the README.", true);
            break;
         case MURMUR_OAUTH_DISCARD_FAILED:
            murmur_signin_set_status(&app->signin,
                                     "Not erased. Turn the console off and delete the oauth "
                                     "files in users/<n>/: see the README.", true);
            break;
      }
   }
}

/* --- the header's back pill, the corner button --- */

static SDL_Rect s_back_hit;
static bool s_back_hit_valid = false;

static bool
screen_has_back_pill(murmur_screen s)
{
   return s != MURMUR_SCREEN_HOME && s != MURMUR_SCREEN_SIGN_IN &&
          /* Strokes land anywhere on the panel; a corner pill would end setup. */
          s != MURMUR_SCREEN_ENTROPY;
}

static void
draw_back_pill(murmur_render *r, murmur_surface_id surface)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   const int w = murmur_pill_width(r, "B", "Back");
   const int pill_h = murmur_pill_height(r);
   const int band = murmur_header_height(r);
   const int y = (band > pill_h) ? (band - pill_h) / 2 : m->pad_edge / 4;
   SDL_Rect pill = { m->width - m->pad_edge - w, y, w, pill_h };
   murmur_draw_pill(r, "B", "Back", pill.x, pill.y);
   if (surface == MURMUR_SURFACE_DRC) {
      s_back_hit = pill;
      s_back_hit_valid = true;
   }
}

/* --- update --- */

static void
update_colibri_screen(murmur_app *app, const murmur_input *in)
{
   const bool busy = murmur_session_busy();

   switch (app->screen) {
      case MURMUR_SCREEN_SPACES:
         switch (murmur_spaces_view_update(&app->spaces, murmur_session_spaces(), in)) {
            case MURMUR_SPACES_BACK:
               app->screen = MURMUR_SCREEN_HOME;
               break;
            case MURMUR_SPACES_REFRESH:
               if (!busy) {
                  fetch_for(app, MURMUR_JOB_SPACES);
               }
               break;
            case MURMUR_SPACES_OPEN:
               murmur_channels_view_open(&app->channels, &app->spaces.chosen);
               app->screen = MURMUR_SCREEN_CHANNELS;
               fetch_for(app, MURMUR_JOB_CHANNELS);
               break;
            case MURMUR_SPACES_STAY:
            default:
               break;
         }
         break;

      case MURMUR_SCREEN_CHANNELS:
         switch (murmur_channels_view_update(&app->channels, murmur_session_channels(), in)) {
            case MURMUR_CHANNELS_BACK:
               app->screen = MURMUR_SCREEN_SPACES;
               break;
            case MURMUR_CHANNELS_REFRESH:
               if (!busy) {
                  fetch_for(app, MURMUR_JOB_CHANNELS);
               }
               break;
            case MURMUR_CHANNELS_OPEN:
               murmur_channel_view_open(&app->channel, &app->channels.chosen,
                                        app->channels.space_name);
               app->screen = MURMUR_SCREEN_CHANNEL;
               fetch_for(app, MURMUR_JOB_MESSAGES);
               break;
            case MURMUR_CHANNELS_STAY:
            default:
               break;
         }
         break;

      case MURMUR_SCREEN_CHANNEL:
         switch (murmur_channel_view_update(&app->channel, murmur_session_messages(), in, busy)) {
            case MURMUR_CHANNEL_BACK:
               app->screen = MURMUR_SCREEN_CHANNELS;
               break;
            case MURMUR_CHANNEL_REFRESH:
               fetch_for(app, MURMUR_JOB_MESSAGES);
               break;
            case MURMUR_CHANNEL_SEND:
               if (!murmur_session_begin_send(app->channel.channel, app->channel.draft)) {
                  murmur_app_set_notice(app, "Could not start sending. Try again.", true);
               } else {
                  murmur_app_set_notice(app, "", false);
               }
               break;
            case MURMUR_CHANNEL_VIEW: {
               const murmur_message_list *list = murmur_session_messages();
               const int i = app->channel.view_index;
               if (list && murmur_message_list_same_channel(list, app->channel.channel) &&
                   i >= 0 && i < list->count) {
                  murmur_imageview_open(&app->imageview, &list->items[i]);
               }
               break;
            }
            case MURMUR_CHANNEL_STAY:
            default:
               break;
         }
         break;

      default:
         break;
   }
}

static void
app_update_inner(murmur_app *app, const murmur_input *in)
{
   app->frames++;

   murmur_input tapped_back;
   if (s_back_hit_valid && screen_has_back_pill(app->screen) &&
       murmur_input_tapped(in, &s_back_hit)) {
      tapped_back = *in;
      tapped_back.pressed[MURMUR_BTN_BACK] = true;
      tapped_back.touch_ended = false;
      in = &tapped_back;
   }

   if (in->quit_requested) {
      app->quit = true;
      return;
   }

   if (!app->resume_attempted) {
      app->resume_attempted = true;
      if (murmur_session_available() && murmur_session_has_saved()) {
         MURMUR_LOGI("app: stored session found, resuming");
         murmur_session_begin_resume();
      }
   }

   murmur_job_result result;
   if (murmur_session_poll(&result)) {
      MURMUR_LOGI("app: job %d finished ok=%d", (int) result.kind, (int) result.ok);
      handle_job_result(app, &result);
   }

   /* A fetch that was refused because the worker was busy goes now -- but only
    * if its screen is still up, so a list nobody is looking at is not fetched. */
   if (app->deferred != MURMUR_JOB_NONE && !murmur_session_busy() &&
       murmur_session_state() == MURMUR_AUTH_SIGNED_IN) {
      const murmur_job_kind kind = app->deferred;
      const bool still_wanted =
         (kind == MURMUR_JOB_SPACES &&
          (app->screen == MURMUR_SCREEN_SPACES || app->screen == MURMUR_SCREEN_HOME)) ||
         (kind == MURMUR_JOB_CHANNELS && app->screen == MURMUR_SCREEN_CHANNELS) ||
         (kind == MURMUR_JOB_MESSAGES && app->screen == MURMUR_SCREEN_CHANNEL);
      if (still_wanted) {
         fetch_for(app, kind);
      } else {
         app->deferred = MURMUR_JOB_NONE;
      }
   }

   /* Screens read the worker's lists directly, and the worker replaces them
    * while they are on screen. Holding the session lock across the whole
    * update is what makes that safe; it is never held across network I/O. */
   murmur_session_lock();

   /* The viewer is drawn over everything, so it takes the frame first; it
    * belongs to the channel screen and closes if that is left. */
   if (app->imageview.open && app->screen != MURMUR_SCREEN_CHANNEL) {
      murmur_imageview_close(&app->imageview);
   }
   if (murmur_imageview_update(&app->imageview, in)) {
      murmur_session_unlock();
      return;
   }

   if (app->popup.open) {
      const int chosen = murmur_popup_update(&app->popup, in);
      if (chosen >= 0) {
         popup_choose(app, chosen);
      }
      murmur_session_unlock();
      return;
   }

   /* A tap on a hint pill is that button, routed after the popup gate so a
    * tap on a pill under an open popup belongs to the popup. */
   murmur_input tapped_hint;
   {
      murmur_button btns[4];
      const int n = murmur_hints_tapped(in, btns, 4);
      if (n > 0) {
         tapped_hint = *in;
         for (int i = 0; i < n; i++) {
            tapped_hint.pressed[btns[i]] = true;
         }
         tapped_hint.touch_ended = false;
         in = &tapped_hint;
      }
   }

   switch (app->screen) {
      case MURMUR_SCREEN_ENTROPY:
         switch (murmur_entropy_view_update(&app->entropy, in,
                                            (uint32_t) SDL_GetPerformanceCounter())) {
            case MURMUR_ENTROPY_VIEW_SKIP:
               app->screen = MURMUR_SCREEN_HOME;
               break;
            case MURMUR_ENTROPY_VIEW_QUIT:
               app->quit = true;
               break;
            case MURMUR_ENTROPY_VIEW_STAY:
               break;
         }
         break;

      case MURMUR_SCREEN_DIAGNOSTICS:
         if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
            app->screen = MURMUR_SCREEN_HOME;
         }
         break;

      case MURMUR_SCREEN_SIGN_IN:
         murmur_app_update_signin(app, in);
         break;

      case MURMUR_SCREEN_SPACES:
      case MURMUR_SCREEN_CHANNELS:
      case MURMUR_SCREEN_CHANNEL:
         /* Signed out underneath (a failed refresh can do it): go home. */
         if (murmur_session_state() == MURMUR_AUTH_SIGNED_OUT) {
            app->screen = MURMUR_SCREEN_HOME;
            break;
         }
         update_colibri_screen(app, in);
         break;

      case MURMUR_SCREEN_HOME:
      default:
         murmur_app_update_home(app, in);
         break;
   }

   murmur_session_unlock();
}

/* Write a read cursor once a message has been looked at on the TV for a while.
 * `seen` is from the last draw and is used once; anything drawn over the channel
 * means it is not being looked at. */
static void
mark_read(murmur_app *app, uint32_t now_ms)
{
   murmur_channel_view *view = &app->channel;
   const bool looking = app->screen == MURMUR_SCREEN_CHANNEL && !app->popup.open &&
                        !app->imageview.open;
   if (murmur_readmark_see(&view->read, view->channel, looking ? view->seen : "", now_ms) &&
       murmur_session_queue_read(view->channel, view->read.cursor)) {
      murmur_readmark_sent(&view->read);
   }
   view->seen[0] = '\0';
}

/* UI sounds are derived from what the frame did, as in Cobalt: a screen change
 * is a select or a back, and a step through a list is a tick. */
void
murmur_app_update(murmur_app *app, const murmur_input *in, uint32_t now_ms)
{
   if (!app || !in) {
      return;
   }
   const murmur_screen before = app->screen;
   const bool had_notice = app->notice[0] != '\0';
   const bool back_tap = s_back_hit_valid && screen_has_back_pill(before) &&
                         murmur_input_tapped(in, &s_back_hit);

   app_update_inner(app, in);
   mark_read(app, now_ms);

   /* Ease focus toward the selection so tiles settle rather than snap. */
   for (int i = 0; i < MURMUR_HOME_MENU_COUNT; i++) {
      const float target = (i == app->selected) ? 1.0f : 0.0f;
      app->focus[i] += (target - app->focus[i]) * FOCUS_RATE;
   }

   if (app->screen != before) {
      murmur_sound_play(in->pressed[MURMUR_BTN_BACK] || back_tap ? MURMUR_SFX_BACK
                                                                 : MURMUR_SFX_SELECT);
   } else if (in->pressed[MURMUR_BTN_UP] || in->pressed[MURMUR_BTN_DOWN]) {
      murmur_sound_play(MURMUR_SFX_MOVE);
   }
   if (!had_notice && app->notice[0]) {
      murmur_sound_play(MURMUR_SFX_NOTICE);
   }
}

/* --- drawing --- */

void
murmur_app_draw_header(murmur_render *r, const char *subtitle)
{
   char note[128];
   snprintf(note, sizeof note, "v%s  \xC2\xB7  %s", murmur_version(), subtitle ? subtitle : "");
   murmur_draw_page_title_colour(r, "Murmur", note, (SDL_Color) { 0xFF, 0xFF, 0xFF, 0xB0 });
}

/* The one-line status the home screen shows. */
void
murmur_app_draw_notice(const murmur_app *app, murmur_render *r, int y, int width)
{
   const murmur_metrics *m = murmur_render_metrics(r);

   if (murmur_session_busy()) {
      murmur_draw_text(r, MURMUR_FONT_CAPTION, "Working...", m->pad_edge, y,
                       MURMUR_COLOUR_TEXT_DIM);
      return;
   }
   if (app->notice[0] == '\0') {
      return;
   }
   murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, app->notice, m->pad_edge, y, width, 2,
                            app->notice_is_error ? MURMUR_COLOUR_ERROR : MURMUR_COLOUR_TEXT_DIM);
}

/* On a Colibri screen a failure is shown as a strip just above the footer, so
 * a refresh that failed is not mistaken for an empty channel. */
/* A failed request's message, in a strip just above the footer. The screen is
 * told about it before it lays out (notice_reserve), so its last row stops
 * above the strip instead of running under it. */
static bool
notice_shown(const murmur_app *app)
{
   return app->notice[0] && app->notice_is_error && !murmur_session_busy();
}

static int
notice_height(murmur_render *r)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   return murmur_font_line_height(r, MURMUR_FONT_CAPTION) + m->gap;
}

static void
notice_reserve(const murmur_app *app, murmur_render *r)
{
   if (notice_shown(app)) {
      murmur_render_set_bottom_reserve(r, notice_height(r) + murmur_render_metrics(r)->gap);
   }
}

static void
draw_screen_notice(const murmur_app *app, murmur_render *r)
{
   if (!notice_shown(app)) {
      return;
   }
   const murmur_metrics *m = murmur_render_metrics(r);
   const int h = notice_height(r);
   /* content_bottom already excludes the reserve; the strip fills it. */
   const int y = murmur_content_bottom(r) + m->gap / 2;
   SDL_Rect strip = { m->pad_edge, y, m->width - 2 * m->pad_edge, h };
   murmur_fill_rounded_rect(r, &strip, 6, MURMUR_COLOUR_TILE);
   murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, app->notice, strip.x + m->pad_tile / 2,
                            y + m->gap / 2, strip.w - m->pad_tile, 1, MURMUR_COLOUR_ERROR);
}

void
murmur_app_draw(murmur_app *app, murmur_render *r, murmur_surface_id surface)
{
   if (!app || !r) {
      return;
   }

   /* Split play gives each screen a job: the TV reads, the GamePad picks and
    * acts. Off-TV play sets FULL, which makes the GamePad alone the app. */
   murmur_render_set_role(r, app->display == MURMUR_DISPLAY_GAMEPAD
                                ? MURMUR_ROLE_FULL
                                : (surface == MURMUR_SURFACE_DRC ? MURMUR_ROLE_REMOTE
                                                                 : MURMUR_ROLE_READER));

   if (surface == MURMUR_SURFACE_TV && app->display == MURMUR_DISPLAY_GAMEPAD) {
      murmur_app_draw_tv_idle(r);
      return;
   }

   /* Same reason as murmur_app_update: the lists being drawn belong to the
    * worker. Both surfaces are drawn per frame, so this is taken twice. */
   murmur_session_lock();

   switch (app->screen) {
      case MURMUR_SCREEN_ENTROPY:
         murmur_draw_page_title(r, "Set up", "Build this console's seed");
         murmur_entropy_view_draw(&app->entropy, r, surface, murmur_content_top(r));
         break;

      case MURMUR_SCREEN_DIAGNOSTICS:
         murmur_app_draw_diagnostics(app, r, surface);
         break;

      case MURMUR_SCREEN_SIGN_IN:
         murmur_signin_draw(&app->signin, r, surface);
         break;

      case MURMUR_SCREEN_SPACES:
         notice_reserve(app, r);
         murmur_spaces_view_draw(&app->spaces, murmur_session_spaces(), r, surface);
         draw_screen_notice(app, r);
         break;

      case MURMUR_SCREEN_CHANNELS:
         notice_reserve(app, r);
         murmur_channels_view_draw(&app->channels, murmur_session_channels(), r, surface);
         draw_screen_notice(app, r);
         break;

      case MURMUR_SCREEN_CHANNEL:
         if (!app->channel.typing) {
            notice_reserve(app, r);
         }
         murmur_channel_view_draw(&app->channel, murmur_session_messages(),
                                  murmur_session_did(), r, surface);
         if (!app->channel.typing) {
            draw_screen_notice(app, r);
         }
         break;

      case MURMUR_SCREEN_HOME:
      default:
         if (surface == MURMUR_SURFACE_DRC) {
            murmur_app_draw_home_drc(app, r);
         } else {
            murmur_app_draw_home_tv(app, r);
         }
         break;
   }

   if (screen_has_back_pill(app->screen)) {
      draw_back_pill(r, surface);
   } else if (surface == MURMUR_SURFACE_DRC) {
      s_back_hit_valid = false;
   }

   murmur_popup_draw(&app->popup, r, surface);
   murmur_imageview_draw(&app->imageview, r);

   murmur_session_unlock();
}
