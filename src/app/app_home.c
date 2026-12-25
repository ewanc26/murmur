/* The home menu and sign in. */

#include "app/app_internal.h"

typedef enum {
   ACTION_SPACES = 0,
   ACTION_ACCOUNT,
   ACTION_TOGGLE_DISPLAY,
   ACTION_DIAGNOSTICS,
   ACTION_QUIT,
} menu_action;

/*
 * Home menu order. Entries are described by functions rather than a static
 * table because the account entry changes with session state -- it is "Sign
 * in" or "Sign out" depending on whether there is one, and it is only
 * selectable when a sign-in could actually succeed.
 */
static const menu_action MENU[] = {
   ACTION_SPACES,
   ACTION_ACCOUNT,
   ACTION_TOGGLE_DISPLAY,
   ACTION_DIAGNOSTICS,
   ACTION_QUIT,
};

_Static_assert((int) (sizeof(MENU) / sizeof(MENU[0])) == MURMUR_HOME_MENU_COUNT,
               "the home menu table and MURMUR_HOME_MENU_COUNT disagree");
#define MENU_COUNT MURMUR_HOME_MENU_COUNT

/* Up, down, left, right from each tile in home_layout (below). */
static const int NEIGHBOUR[MENU_COUNT][4] = {
   { 0, 0, 0, 1 },
   { 1, 3, 0, 2 },
   { 2, 4, 1, 2 },
   { 1, 3, 0, 4 },
   { 2, 4, 3, 4 },
};

/* Hit rectangles for the GamePad grid, recomputed on draw so touch and the
 * drawn layout can never drift apart. */
static SDL_Rect s_drc_hit[MENU_COUNT];
static bool s_drc_hit_valid = false;

static bool
signed_in(void)
{
   return murmur_session_state() == MURMUR_AUTH_SIGNED_IN;
}

static const char *
menu_label(int index)
{
   switch (MENU[index]) {
      case ACTION_SPACES:         return "Spaces";
      case ACTION_ACCOUNT:        return signed_in() ? "Sign out" : "Sign in";
      case ACTION_TOGGLE_DISPLAY: return "TV display";
      case ACTION_DIAGNOSTICS:    return "Diagnostics";
      case ACTION_QUIT:           return "Quit";
      default:                    return "";
   }
}

static const char *
menu_hint(int index)
{
   switch (MENU[index]) {
      case ACTION_SPACES:
         return signed_in() ? "Your Colibri Spaces and their channels"
                            : "Sign in to see your Spaces";
      case ACTION_ACCOUNT:
         if (signed_in()) {
            return murmur_session_handle();
         }
         return murmur_session_available() ? "Connect with an app password"
                                           : "Unavailable \xE2\x80\x94 see Diagnostics";
      case ACTION_TOGGLE_DISPLAY:
         return "Switch between TV+GamePad and Off-TV";
      case ACTION_DIAGNOSTICS:
         return "Paths, network and library status";
      case ACTION_QUIT:
         return "Return to the Wii U Menu";
      default:
         return "";
   }
}

static bool
menu_enabled(int index)
{
   switch (MENU[index]) {
      case ACTION_SPACES:
         return signed_in();
      case ACTION_ACCOUNT:
         return murmur_session_available() || signed_in();
      default:
         return true;
   }
}

static void
activate(murmur_app *app, int index)
{
   if (index < 0 || index >= MENU_COUNT || !menu_enabled(index)) {
      MURMUR_LOGD("menu: entry %d is not selectable", index);
      return;
   }

   switch (MENU[index]) {
      case ACTION_SPACES:
         murmur_app_open_spaces(app);
         MURMUR_LOGI("menu: opened Spaces");
         break;

      case ACTION_ACCOUNT:
         if (signed_in()) {
            /* Signing out wipes the card's credentials and cache: ask first. */
            murmur_popup_open(&app->popup, "Sign out of Murmur?");
            murmur_popup_add(&app->popup, MURMUR_POPUP_SIGN_OUT, "Sign out", "");
            murmur_popup_add(&app->popup, MURMUR_POPUP_CANCEL, "Cancel", "");
         } else {
            murmur_signin_set_status(&app->signin, "", false);
            app->screen = MURMUR_SCREEN_SIGN_IN;
         }
         break;

      case ACTION_TOGGLE_DISPLAY:
         app->display = (app->display == MURMUR_DISPLAY_DUAL) ? MURMUR_DISPLAY_GAMEPAD
                                                              : MURMUR_DISPLAY_DUAL;
         MURMUR_LOGI("menu: display mode -> %s",
                     app->display == MURMUR_DISPLAY_DUAL ? "TV + GamePad" : "GamePad only");
         break;

      case ACTION_DIAGNOSTICS:
         app->screen = MURMUR_SCREEN_DIAGNOSTICS;
         /* Refresh here rather than per frame: AC queries are not free. */
         murmur_net_refresh();
         MURMUR_LOGI("menu: opened diagnostics");
         break;

      case ACTION_QUIT:
         MURMUR_LOGI("menu: quit requested");
         app->quit = true;
         break;

      default:
         break;
   }
}

void
murmur_app_update_home(murmur_app *app, const murmur_input *in)
{
   /* Both surfaces draw the same layout (home_layout), so a direction means
    * the same neighbour on each, and the D-pad moves to the tile that is
    * actually there rather than stepping through a list. */
   const int sel = app->selected >= 0 && app->selected < MENU_COUNT ? app->selected : 0;
   if (murmur_input_pressed(in, MURMUR_BTN_UP)) {
      app->selected = NEIGHBOUR[sel][0];
   } else if (murmur_input_pressed(in, MURMUR_BTN_DOWN)) {
      app->selected = NEIGHBOUR[sel][1];
   } else if (murmur_input_pressed(in, MURMUR_BTN_LEFT)) {
      app->selected = NEIGHBOUR[sel][2];
   } else if (murmur_input_pressed(in, MURMUR_BTN_RIGHT)) {
      app->selected = NEIGHBOUR[sel][3];
   }

   if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM)) {
      activate(app, app->selected);
   }

   /* Touch: the GamePad list is the only touchable surface. */
   if (s_drc_hit_valid && in->touch_ended) {
      for (int i = 0; i < MENU_COUNT; i++) {
         if (murmur_input_tapped(in, &s_drc_hit[i])) {
            app->selected = i;
            activate(app, i);
            break;
         }
      }
   }
}

/* Whether the service field was left alone, so no OAuth node was named. */
static bool
default_service(const char *typed)
{
   char url[MURMUR_SERVICE_MAX];
   return murmur_session_normalise_service(typed, url, sizeof(url)) &&
          strcmp(url, murmur_session_default_service()) == 0;
}

void
murmur_app_submit_signin(murmur_app *app)
{
   if (app->signin.password[0]) {
      if (!murmur_session_begin_login(app->signin.service,
                                      app->signin.identifier,
                                      app->signin.password)) {
         murmur_signin_set_status(&app->signin,
                                  "Could not start the sign-in request.", true);
      } else {
         murmur_signin_set_status(&app->signin, "", false);
      }
   } else if (murmur_session_console_oauth_available() && default_service(app->signin.service)) {
      if (!murmur_session_begin_console_oauth(app->signin.identifier)) {
         murmur_signin_set_status(&app->signin,
                                  "Could not start the sign-in request.", true);
      } else {
         murmur_signin_set_status(&app->signin, "", false);
      }
   } else {
      if (!murmur_session_begin_oauth(app->signin.service,
                                      app->signin.identifier)) {
         murmur_signin_set_status(
            &app->signin,
            "Could not start browser sign-in. Enter the OAuth node URL in the first field.",
            true);
      } else {
         murmur_signin_set_status(&app->signin, "", false);
      }
   }
}

void
murmur_app_update_signin(murmur_app *app, const murmur_input *in)
{
   switch (murmur_signin_update(&app->signin, in)) {
      case MURMUR_SIGNIN_BACK:
         murmur_signin_clear_password(&app->signin);
         app->screen = MURMUR_SCREEN_HOME;
         break;

      case MURMUR_SIGNIN_SUBMIT:
         murmur_app_submit_signin(app);
         break;

      case MURMUR_SIGNIN_ASK_DISCARD:
         murmur_signin_ask_discard(&app->popup);
         break;

      case MURMUR_SIGNIN_STAY:
      default:
         break;
   }
}

/*
 * The home layout, shared by both surfaces, the D-pad and touch: Spaces is a
 * large tile on the left, the way the Wii U Menu gives the thing you came for
 * the most room, and the four other entries sit in a 2 x 2 block beside it.
 *
 *   +---------+----+----+
 *   |         | 1  | 2  |
 *   |    0    +----+----+
 *   |         | 3  | 4  |
 *   +---------+----+----+
 */
_Static_assert(MURMUR_HOME_MENU_COUNT == 5, "home_layout places exactly five tiles");

static void
home_layout(const murmur_metrics *m, int top, int height, int gap, SDL_Rect out[MENU_COUNT])
{
   const int width = m->width - 2 * m->pad_edge;
   const int hero_w = (width - gap) * 2 / 5;
   const int small_w = (width - hero_w - 2 * gap) / 2;
   const int small_h = (height - gap) / 2;
   const int right = m->pad_edge + hero_w + gap;

   out[0] = (SDL_Rect) { m->pad_edge, top, hero_w, height };
   out[1] = (SDL_Rect) { right, top, small_w, small_h };
   out[2] = (SDL_Rect) { right + small_w + gap, top, small_w, small_h };
   out[3] = (SDL_Rect) { right, top + small_h + gap, small_w, small_h };
   out[4] = (SDL_Rect) { right + small_w + gap, top + small_h + gap, small_w, small_h };
}

static const char *
menu_icon(int index)
{
   switch (MENU[index]) {
      case ACTION_SPACES:         return MURMUR_ICON_USERS;
      case ACTION_ACCOUNT:        return MURMUR_ICON_USER;
      case ACTION_TOGGLE_DISPLAY: return MURMUR_ICON_IMAGE;
      case ACTION_DIAGNOSTICS:    return MURMUR_ICON_GEAR;
      case ACTION_QUIT:           return MURMUR_ICON_BACK;
      default:                    return MURMUR_ICON_LIST;
   }
}

/* What the hero says under its label: who is signed in, or why not. */
static void
hero_caption(char *out, size_t cap)
{
   if (signed_in()) {
      const char *handle = murmur_session_handle();
      snprintf(out, cap, "Signed in as @%s", handle && handle[0] ? handle : "?");
   } else if (murmur_session_available()) {
      snprintf(out, cap, "Sign in to see your Spaces");
   } else {
      snprintf(out, cap, "Sign-in is unavailable. See Diagnostics.");
   }
}

static void
draw_home_tiles(murmur_app *app, murmur_render *r, const SDL_Rect tiles[MENU_COUNT])
{
   const murmur_metrics *m = murmur_render_metrics(r);
   for (int i = 0; i < MENU_COUNT; i++) {
      const SDL_Rect *t = &tiles[i];
      murmur_draw_tile(r, t, app->focus[i]);
      const bool enabled = menu_enabled(i);
      const SDL_Color ink = enabled ? MURMUR_COLOUR_TEXT : MURMUR_COLOUR_TEXT_DIM;
      SDL_Color icon_ink = enabled ? MURMUR_COLOUR_ACCENT : MURMUR_COLOUR_TEXT_DIM;

      if (i == 0) {
         /* The hero: a large glyph, the label at heading size, the account. */
         int iw = 0, ih = 0;
         murmur_text_size(r, MURMUR_FONT_ICON_LARGE, menu_icon(i), &iw, &ih);
         const int heading_h = murmur_font_line_height(r, MURMUR_FONT_HEADING);
         const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
         const int block = ih + m->gap + heading_h + m->line_gap + 2 * caption_h;
         int y = t->y + (t->h - block) / 2;
         if (y < t->y + m->pad_tile) {
            y = t->y + m->pad_tile;
         }
         murmur_draw_text(r, MURMUR_FONT_ICON_LARGE, menu_icon(i), t->x + (t->w - iw) / 2, y,
                          icon_ink);
         y += ih + m->gap;
         int lw = 0;
         murmur_text_size(r, MURMUR_FONT_HEADING, menu_label(i), &lw, NULL);
         murmur_draw_text(r, MURMUR_FONT_HEADING, menu_label(i), t->x + (t->w - lw) / 2, y, ink);
         y += heading_h + m->line_gap;
         char caption[160];
         hero_caption(caption, sizeof caption);
         int cw = 0;
         murmur_text_size(r, MURMUR_FONT_CAPTION, caption, &cw, NULL);
         const int room = t->w - 2 * m->pad_tile;
         murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, caption,
                                  t->x + (cw < room ? (t->w - cw) / 2 : m->pad_tile), y, room, 2,
                                  MURMUR_COLOUR_TEXT_DIM);
         continue;
      }

      /* A small tile: glyph then label, centred as one line. */
      int iw = 0, ih = 0, lw = 0;
      murmur_text_size(r, MURMUR_FONT_ICON_FILL, menu_icon(i), &iw, &ih);
      const int room = t->w - 2 * m->pad_tile - iw - m->pad_tile / 2;
      const murmur_font_id font = MURMUR_FONT_BODY;
      murmur_text_size(r, font, menu_label(i), &lw, NULL);
      if (lw > room) {
         lw = room;
      }
      const int line = murmur_font_line_height(r, font);
      const int x = t->x + (t->w - (iw + m->pad_tile / 2 + lw)) / 2;
      murmur_draw_text(r, MURMUR_FONT_ICON_FILL, menu_icon(i), x, t->y + (t->h - ih) / 2,
                       icon_ink);
      murmur_draw_text_fitted(r, font, menu_label(i), x + iw + m->pad_tile / 2,
                              t->y + (t->h - line) / 2, room, ink);
   }
}

void
murmur_app_draw_home_tv(murmur_app *app, murmur_render *r)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   murmur_app_draw_header(r, "Colibri for Wii U");

   const int top = murmur_content_top(r);
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   /* Under the tiles: the focused entry's hint, and a notice when there is
    * one. Reserved first, so the tiles never run under either. */
   const int notice_room = (app->notice[0] || murmur_session_busy()) ? 2 * caption_h : 0;
   const int detail_room = body_h + 2 * m->gap + notice_room;
   int height = murmur_content_bottom(r) - top - detail_room;
   if (height > 380) {
      height = 380;
   }

   SDL_Rect tiles[MENU_COUNT];
   home_layout(m, top, height, m->gap, tiles);
   draw_home_tiles(app, r, tiles);

   const int detail_y = top + height + m->gap;
   murmur_draw_text(r, MURMUR_FONT_BODY, menu_hint(app->selected), m->pad_edge, detail_y,
                    MURMUR_COLOUR_TEXT);
   murmur_app_draw_notice(app, r, detail_y + body_h + m->gap / 2, m->width - 2 * m->pad_edge);

   murmur_draw_hints(r, "A / touch: select     B: back     D-pad or stick: move");
}

void
murmur_app_draw_home_drc(murmur_app *app, murmur_render *r)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   /* What the pad is doing, which depends on the mode it is in: the TV's remote
    * while both are on, the whole app with the TV off. The footer names the
    * mode; this line names the job. */
   murmur_app_draw_header(r, murmur_render_remote(r) ? "Remote for the TV" : "Off-TV play");

   const int top = murmur_content_top(r);
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int notice_room = (app->notice[0] || murmur_session_busy()) ? 2 * caption_h : 0;
   const int detail_room = body_h + m->gap + notice_room;
   int height = murmur_content_bottom(r) - top - detail_room;
   /* Each small tile stays at least a fingertip tall. */
   if (height < 2 * 44 + m->gap / 2) {
      height = 2 * 44 + m->gap / 2;
   }

   SDL_Rect tiles[MENU_COUNT];
   home_layout(m, top, height, m->gap / 2, tiles);
   for (int i = 0; i < MENU_COUNT; i++) {
      s_drc_hit[i] = tiles[i];
   }
   s_drc_hit_valid = true;
   draw_home_tiles(app, r, tiles);

   const int hint_y = top + height + m->gap / 2;
   const int width = m->width - 2 * m->pad_edge;
   murmur_draw_text_wrapped(r, MURMUR_FONT_BODY, menu_hint(app->selected), m->pad_edge, hint_y,
                            width, 1, MURMUR_COLOUR_TEXT);
   murmur_app_draw_notice(app, r, hint_y + body_h, width);

   murmur_draw_hints(r, app->display == MURMUR_DISPLAY_DUAL ? "TV + GamePad" : "GamePad only");
}

/* The TV's idle card in Off-TV mode: enough to show the app is alive and
 * where to look, without duplicating a UI nobody is watching. */
void
murmur_app_draw_tv_idle(murmur_render *r)
{
   const murmur_metrics *m = murmur_render_metrics(r);

   SDL_Rect card = { m->width / 2 - 320, m->height / 2 - 110, 640, 220 };
   murmur_draw_tile(r, &card, 0.0f);

   murmur_draw_text_centred(r, MURMUR_FONT_HEADING, "Playing on the GamePad",
                            card.x, card.y + m->pad_tile * 2, card.w,
                            MURMUR_COLOUR_TEXT);
   murmur_draw_text_centred(r, MURMUR_FONT_BODY,
                            "Select \"TV display\" to bring the TV view back",
                            card.x, card.y + m->pad_tile * 2 + 60, card.w,
                            MURMUR_COLOUR_TEXT_DIM);
}
