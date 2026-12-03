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
   /* Both surfaces draw the same four-column grid, so up and down move a whole
    * row and left and right move within it. Deriving the step from the layout
    * rather than the surface means the TV moves by the row the person can see,
    * and a menu started on one screen keeps its spatial order on the other. */
   const int vstep = MURMUR_HOME_COLS;

   if (murmur_input_pressed(in, MURMUR_BTN_RIGHT)) {
      app->selected = (app->selected + 1) % MENU_COUNT;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_LEFT)) {
      app->selected = (app->selected + MENU_COUNT - 1) % MENU_COUNT;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_DOWN)) {
      app->selected = (app->selected + vstep) % MENU_COUNT;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_UP)) {
      app->selected = (app->selected + MENU_COUNT - vstep) % MENU_COUNT;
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

void
murmur_app_update_signin(murmur_app *app, const murmur_input *in)
{
   switch (murmur_signin_update(&app->signin, in)) {
      case MURMUR_SIGNIN_BACK:
         murmur_signin_clear_password(&app->signin);
         app->screen = MURMUR_SCREEN_HOME;
         break;

      case MURMUR_SIGNIN_SUBMIT:
         if (app->signin.password[0]) {
            if (!murmur_session_begin_login(app->signin.service,
                                            app->signin.identifier,
                                            app->signin.password)) {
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
         break;

      case MURMUR_SIGNIN_STAY:
      default:
         break;
   }
}

void
murmur_app_draw_home_tv(murmur_app *app, murmur_render *r)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   murmur_app_draw_header(r, "Colibri for Wii U");

   /* Large tiles, Wii U menu style, in the same grid as the GamePad. */
   const int cols = MURMUR_HOME_COLS;
   const int rows = (MENU_COUNT + cols - 1) / cols;
   const int top = murmur_content_top(r);
   const int tile_w = (m->width - 2 * m->pad_edge - m->gap * (cols - 1)) / cols;
   /* Keep the tiles inside the content area, leaving room for the detail
    * strip and a notice under them. */
   int tile_h = 110;
   {
      const int avail = murmur_content_bottom(r) - top;
      /* The focused tile's hint, then a notice that may wrap to two lines.
       * The notice is only reserved when there is one: reserving it always
       * left a dead band between the strip and the footer on every screen
       * that had nothing to report — which is most of them. */
      const int notice_room =
         (app->notice[0] || murmur_session_busy())
            ? 2 * murmur_font_line_height(r, MURMUR_FONT_CAPTION)
            : 0;
      const int detail_room = m->font_body + 3 * m->gap + notice_room;
      const int fit = (avail - detail_room - (rows - 1) * m->gap) / rows;
      if (fit < 70) tile_h = 70;
      else if (fit < tile_h) tile_h = fit;
   }
   const int label_h = murmur_font_line_height(r, MURMUR_FONT_BODY);

   for (int i = 0; i < MENU_COUNT; i++) {
      const int col = i % cols;
      const int row = i / cols;
      SDL_Rect tile = { m->pad_edge + col * (tile_w + m->gap),
                        top + row * (tile_h + m->gap), tile_w, tile_h };
      murmur_draw_tile(r, &tile, app->focus[i]);

      const bool enabled = menu_enabled(i);
      SDL_Color label = enabled ? MURMUR_COLOUR_TEXT : MURMUR_COLOUR_TEXT_DIM;

      /* The label is centred in the tile so a row of them reads as one band.
       * A disabled tile is dimmed but says nothing itself: the note inside
       * every such tile would repeat "Sign in first" seven times across the
       * grid, and the strip under it already says why the focused tile is
       * unavailable in words. */
      const int label_max = tile.w - 2 * m->pad_tile;
      int label_w = 0;
      murmur_text_size(r, MURMUR_FONT_BODY, menu_label(i), &label_w, NULL);
      const murmur_font_id label_font =
         (label_w > label_max) ? MURMUR_FONT_CAPTION : MURMUR_FONT_BODY;
      const int label_line = (label_font == MURMUR_FONT_BODY)
                                ? label_h
                                : murmur_font_line_height(r, MURMUR_FONT_CAPTION);
      murmur_draw_text_wrapped(r, label_font, menu_label(i), tile.x + m->pad_tile,
                               tile.y + (tile.h - label_line) / 2, label_max, 1,
                               label);
   }

   /* Detail strip for the focused tile: the TV has room, so use it rather
    * than cramming the hint into the tile. */
   const int detail_y = top + rows * tile_h + (rows - 1) * m->gap + m->gap * 2;
   murmur_draw_text(r, MURMUR_FONT_BODY, menu_hint(app->selected),
                    m->pad_edge, detail_y, MURMUR_COLOUR_TEXT);

   murmur_app_draw_notice(app, r, detail_y + m->font_body + m->gap, m->width - 2 * m->pad_edge);

   murmur_draw_hints(r, "A / touch: select     B: back     D-pad or stick: move");
}

void
murmur_app_draw_home_drc(murmur_app *app, murmur_render *r)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   /* What the pad is doing, which depends on the mode it is in: the TV's remote
    * while both are on, the whole app with the TV off. The footer names the
    * mode; this line names the job. */
   murmur_app_draw_header(r, murmur_render_remote(r) ? "Remote for the TV"
                                                     : "Off-TV play");

   /* The same grid as the TV, so an entry sits in the same place whichever
    * screen is in hand. */
   const int top = murmur_content_top(r);
   const int bottom = murmur_content_bottom(r);
   const int list_w = m->width - 2 * m->pad_edge;
   const int cols = MURMUR_HOME_COLS;
   const int rows = (MENU_COUNT + cols - 1) / cols;
   const int col_gap = m->gap;
   const int row_gap = m->gap / 2;
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int hint_h = murmur_font_line_height(r, MURMUR_FONT_BODY);

   /* The focused entry's hint sits under the grid as it does on the TV, and a
    * notice takes the next line when there is one. Both are reserved before
    * the rows are sized, so neither is ever drawn over the footer. */
   const int notice_reserve =
      (app->notice[0] || murmur_session_busy())
         ? 2 * caption_h + row_gap
         : 0;
   const int detail_reserve = hint_h + m->gap + notice_reserve;
   int row_h = (bottom - top - detail_reserve - (rows - 1) * row_gap) / rows;
   if (row_h > 64) row_h = 64;   /* roomy, but still a grid, not a card stack */
   if (row_h < 44) row_h = 44;   /* the panel's fingertip minimum */

   const int col_w = (list_w - (cols - 1) * col_gap) / cols;
   const int text_h = murmur_font_line_height(r, MURMUR_FONT_BODY);

   for (int i = 0; i < MENU_COUNT; i++) {
      const int col = i % cols;
      const int row = i / cols;
      SDL_Rect tile = { m->pad_edge + col * (col_w + col_gap),
                        top + row * (row_h + row_gap), col_w, row_h };
      s_drc_hit[i] = tile;

      murmur_draw_tile(r, &tile, app->focus[i]);
      murmur_draw_text(r, MURMUR_FONT_BODY, menu_label(i),
                       tile.x + m->pad_tile, tile.y + (row_h - text_h) / 2,
                       menu_enabled(i) ? MURMUR_COLOUR_TEXT
                                       : MURMUR_COLOUR_TEXT_DIM);
   }

   s_drc_hit_valid = true;

   const int list_bottom = top + rows * row_h + (rows - 1) * row_gap;
   const int hint_y = list_bottom + m->gap;
   murmur_draw_text_wrapped(r, MURMUR_FONT_BODY, menu_hint(app->selected),
                            m->pad_edge, hint_y, list_w, 1,
                            MURMUR_COLOUR_TEXT);
   murmur_app_draw_notice(app, r, hint_y + hint_h + row_gap, list_w);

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
