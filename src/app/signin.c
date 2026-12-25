#include "app/signin.h"
#include "util/log.h"

#include <wolfram/qr.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIELD_SERVICE    0
#define FIELD_IDENTIFIER 1
#define FIELD_PASSWORD   2
#define ROW_SHOW_PASSWORD 3
#define ROW_SUBMIT       4

typedef struct {
   const char *label;
   const char *placeholder;
   bool masked;
} field_def;

static const field_def FIELDS[] = {
   { "Service / OAuth node", "https://auth.example", false },
   { "Handle or email",      "you.bsky.social",      false },
   { "App password (legacy)", "xxxx-xxxx-xxxx-xxxx", true },
};

static char *
field_buffer(murmur_signin *s, int index, size_t *out_capacity)
{
   switch (index) {
      case FIELD_SERVICE:
         *out_capacity = sizeof(s->service);
         return s->service;
      case FIELD_IDENTIFIER:
         *out_capacity = sizeof(s->identifier);
         return s->identifier;
      case FIELD_PASSWORD:
         *out_capacity = sizeof(s->password);
         return s->password;
      default:
         *out_capacity = 0;
         return NULL;
   }
}

void
murmur_signin_init(murmur_signin *s)
{
   if (!s) {
      return;
   }
   memset(s, 0, sizeof(*s));
   s->editing = -1;
   /* Start on the identifier: the server field is prefilled for almost
    * everyone, and making people step past it every time is friction for no
    * reason. */
   s->focus = FIELD_IDENTIFIER;
}

void
murmur_signin_clear_password(murmur_signin *s)
{
   if (!s) {
      return;
   }
   /* Through a volatile pointer so the compiler cannot drop the store as dead.
    * The keyboard may still point at this buffer, which is fine — it is
    * re-opened against it on the next edit. */
   volatile char *p = s->password;
   for (size_t i = 0; i < sizeof(s->password); i++) {
      p[i] = '\0';
   }
   /* Leaving the screen hides the password again, so the next visit starts masked. */
   s->show_password = false;
}

void
murmur_signin_set_status(murmur_signin *s, const char *message, bool is_error)
{
   if (!s) {
      return;
   }
   snprintf(s->status, sizeof(s->status), "%s", message ? message : "");
   s->status_is_error = is_error;
}

/* --- input --- */

static void
forget_code(murmur_signin *s)
{
   volatile char *p = s->manual;
   for (size_t i = 0; i < sizeof(s->manual); i++) {
      p[i] = '\0';
   }
   s->entering_code = false;
}

/* While a console sign-in waits: A types the code by hand, B gives up. */
static void
update_waiting(murmur_signin *s, const murmur_input *in)
{
   if (s->entering_code) {
      switch (murmur_keyboard_update(&s->kb, in)) {
         case MURMUR_KB_ACCEPTED:
            murmur_session_oauth_submit_code(s->manual);
            forget_code(s);
            break;
         case MURMUR_KB_CANCELLED:
            forget_code(s);
            break;
         case MURMUR_KB_IDLE:
         default:
            break;
      }
   } else if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM)) {
      forget_code(s);
      s->entering_code = true;
      murmur_keyboard_open(&s->kb, s->manual, sizeof(s->manual), false, false);
   } else if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
      murmur_session_oauth_cancel();
   }
}

static void
begin_edit(murmur_signin *s, int field)
{
   size_t capacity = 0;
   char *buffer = field_buffer(s, field, &capacity);
   if (!buffer) {
      return;
   }

   s->editing = field;
   s->offer_discard = false; /* a different sign-in: try it plainly */
   /* The editor masks the app password unless the user has asked to see it. */
   const bool masked = FIELDS[field].masked && !s->show_password;
   murmur_keyboard_open(&s->kb, buffer, capacity, masked, false);
   MURMUR_LOGD("signin: editing field %d", field);
}

murmur_signin_action
murmur_signin_update(murmur_signin *s, const murmur_input *in)
{
   if (!s || !in) {
      return MURMUR_SIGNIN_STAY;
   }

   if (murmur_session_busy() && murmur_session_oauth_url()[0]) {
      update_waiting(s, in);
      return MURMUR_SIGNIN_STAY;
   }
   if (s->entering_code) {
      /* The wait ended under the keyboard. */
      forget_code(s);
   }

   /* A request is in flight: the screen is showing progress, and letting the
    * user edit fields that have already been handed to the worker would only
    * mislead them about what is being sent. */
   if (murmur_session_busy()) {
      return MURMUR_SIGNIN_STAY;
   }

   if (s->editing >= 0) {
      switch (murmur_keyboard_update(&s->kb, in)) {
         case MURMUR_KB_ACCEPTED:
            MURMUR_LOGD("signin: field %d committed", s->editing);
            s->editing = -1;
            break;
         case MURMUR_KB_CANCELLED:
            /* The buffer was edited in place, so cancelling keeps what was
             * typed rather than reverting. Backspace is on B for corrections;
             * a revert would need a snapshot per field for little gain. */
            s->editing = -1;
            break;
         case MURMUR_KB_IDLE:
         default:
            break;
      }
      return MURMUR_SIGNIN_STAY;
   }

   if (murmur_input_pressed(in, MURMUR_BTN_DOWN)) {
      s->focus = (s->focus + 1) % MURMUR_SIGNIN_ROWS;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_UP)) {
      s->focus = (s->focus + MURMUR_SIGNIN_ROWS - 1) % MURMUR_SIGNIN_ROWS;
   }

   if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
      s->offer_discard = false;
      return MURMUR_SIGNIN_BACK;
   }

   int activated = -1;
   if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM)) {
      activated = s->focus;
   } else if (s->hit_valid && in->touch_ended) {
      for (int i = 0; i < MURMUR_SIGNIN_ROWS; i++) {
         if (murmur_input_tapped(in, &s->hit[i])) {
            s->focus = i;
            activated = i;
            break;
         }
      }
   }

   if (activated < 0) {
      return MURMUR_SIGNIN_STAY;
   }

   if (activated == ROW_SHOW_PASSWORD) {
      s->show_password = !s->show_password;
      return MURMUR_SIGNIN_STAY;
   }

   if (activated != ROW_SUBMIT) {
      begin_edit(s, activated);
      return MURMUR_SIGNIN_STAY;
   }

   if (s->identifier[0] == '\0') {
      murmur_signin_set_status(s, "Enter the handle or email for the account.", true);
      s->focus = FIELD_IDENTIFIER;
      return MURMUR_SIGNIN_STAY;
   }
   /*
    * An empty password deliberately selects browser OAuth. The service field
    * is then the hosted Wolfram OAuth node URL. Keeping the app-password path
    * available makes direct PDS sign-in and older self-hosted setups continue
    * to work without a second screen.
    */
   if (s->offer_discard) {
      return MURMUR_SIGNIN_ASK_DISCARD;
   }
   return MURMUR_SIGNIN_SUBMIT;
}

/* --- drawing --- */

/* What a field shows when it has no value yet. */
static const char *
field_display(const murmur_signin *s, int index, char *scratch, size_t scratch_size)
{
   size_t capacity = 0;
   const char *value = field_buffer((murmur_signin *) s, index, &capacity);

   if (!value || value[0] == '\0') {
      return FIELDS[index].placeholder;
   }

   if (!FIELDS[index].masked) {
      return value;
   }

   /* Hidden unless the user has turned on the show-password toggle. The TV is
    * a shared screen and this app is used in a living room, so the default
    * stays masked. */
   if (s->show_password) {
      return value;
   }
   size_t chars = strlen(value);
   if (chars > scratch_size - 1) {
      chars = scratch_size - 1;
   }
   memset(scratch, '*', chars);
   scratch[chars] = '\0';
   return scratch;
}

/* The status, in the box beside the Sign in button, in as many caption lines
 * as the box is tall. */
static void
draw_status(const murmur_signin *s, murmur_render *r, const SDL_Rect *box)
{
   const int line_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   int lines = box->h / (line_h > 0 ? line_h : 1);
   if (lines < 1) {
      lines = 1;
   }

   if (murmur_session_busy()) {
      const char *pair_url = murmur_session_pair_url();
      const char *pair_code = murmur_session_pair_code();
      if (pair_url && pair_url[0]) {
         char pairing[MURMUR_OAUTH_URL_MAX + 64];
         snprintf(pairing, sizeof(pairing),
                  "Open this link on another device: %s\nPair code: %s",
                  pair_url, pair_code ? pair_code : "");
         murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, pairing, box->x, box->y, box->w,
                                  lines, MURMUR_COLOUR_TEXT_DIM);
      } else {
         const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
         murmur_draw_text(r, MURMUR_FONT_BODY, "Signing in...", box->x,
                          box->y + (box->h - body_h) / 2, MURMUR_COLOUR_TEXT_DIM);
      }
      return;
   }

   if (s->status[0] == '\0') {
      return;
   }

   SDL_Color colour = s->status_is_error ? MURMUR_COLOUR_ERROR : MURMUR_COLOUR_TEXT;
   const int used = murmur_text_wrapped_lines(r, MURMUR_FONT_CAPTION, s->status, box->w);
   const int shown = used < lines ? used : lines;
   murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, s->status, box->x,
                            box->y + (box->h - shown * line_h) / 2, box->w, lines, colour);
}

/*
 * While an OAuth pairing is waiting, the form has nothing left to do, so the
 * screen becomes the pairing panel: the link and the code at a size readable
 * from the sofa, since they are typed on another device. This is the only
 * screen either is ever drawn on.
 */
static void
draw_pairing(murmur_render *r, const char *url, const char *code)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   murmur_draw_page_title(r, "Sign in", "Finish on a phone or computer");

   const int top = murmur_content_top(r);
   const int bottom = murmur_content_bottom(r);
   const int w = m->width - 2 * m->pad_edge;
   const SDL_Rect panel = { m->pad_edge, top, w, bottom - top - m->gap };
   murmur_draw_tile(r, &panel, 0.0f);

   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int body_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   const int title_h = murmur_font_line_height(r, MURMUR_FONT_TITLE);
   const int inner = w - 2 * m->pad_tile;
   int y = panel.y + m->pad_tile;

   murmur_draw_text_centred(r, MURMUR_FONT_CAPTION, "Open this link on another device:",
                            panel.x, y, panel.w, MURMUR_COLOUR_TEXT_DIM);
   y += caption_h + m->line_gap;
   murmur_draw_text_wrapped(r, MURMUR_FONT_BODY, url, panel.x + m->pad_tile, y, inner, 2,
                            MURMUR_COLOUR_ACCENT_TEXT);
   y += 2 * body_h + m->gap;
   if (code && code[0]) {
      murmur_draw_text_centred(r, MURMUR_FONT_CAPTION, "and enter this code:", panel.x, y,
                               panel.w, MURMUR_COLOUR_TEXT_DIM);
      y += caption_h + m->line_gap;
      murmur_draw_text_centred(r, MURMUR_FONT_TITLE, code, panel.x, y, panel.w,
                               MURMUR_COLOUR_TEXT);
      y += title_h + m->gap;
   }
   if (y + caption_h < panel.y + panel.h) {
      murmur_draw_text_centred(r, MURMUR_FONT_CAPTION,
                               "Murmur carries on by itself once you have approved it.",
                               panel.x, y, panel.w, MURMUR_COLOUR_TEXT_DIM);
   }
   murmur_draw_hints(r, "Waiting...");
}

/* Encode the URL once; drawing runs every frame. */
static void
encode_qr(murmur_signin *s, const char *url)
{
   if (strcmp(s->qr_url, url) == 0) {
      return;
   }
   snprintf(s->qr_url, sizeof(s->qr_url), "%s", url);
   s->qr_size = 0;

   uint8_t *modules = NULL;
   int size = 0;
   if (wf_qr_encode(url, WF_QR_ECC_L, &modules, &size) == WF_OK &&
       (size_t) size * (size_t) size <= sizeof(s->qr)) {
      memcpy(s->qr, modules, (size_t) size * (size_t) size);
      s->qr_size = size;
   }
   free(modules);
}

/* Black on white with its four-module quiet zone, whatever the theme: that is
 * what phone cameras read. Whole pixels per module. */
static void
draw_qr(const murmur_signin *s, murmur_render *r, int x, int y, int side)
{
   const int across = s->qr_size + 8;
   const int scale = s->qr_size > 0 ? side / across : 0;
   if (scale < 1) {
      return;
   }
   const SDL_Color white = { 255, 255, 255, 255 };
   const SDL_Color black = { 0, 0, 0, 255 };
   const SDL_Rect back = { x, y, across * scale, across * scale };
   murmur_fill_rect(r, &back, white);
   for (int row = 0; row < s->qr_size; row++) {
      for (int col = 0; col < s->qr_size; col++) {
         if (s->qr[row * s->qr_size + col]) {
            const SDL_Rect cell = { x + (col + 4) * scale, y + (row + 4) * scale,
                                    scale, scale };
            murmur_fill_rect(r, &cell, black);
         }
      }
   }
}

static void
draw_oauth(murmur_signin *s, murmur_render *r, const char *url)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   murmur_draw_page_title(r, "Sign in", "Scan with your phone to approve");

   const int top = murmur_content_top(r);
   const int height = murmur_content_bottom(r) - top - m->gap;
   const int half = (m->width - 2 * m->pad_edge) / 2;
   const int side = height < half ? height : half;

   encode_qr(s, url);
   draw_qr(s, r, m->pad_edge, top, side);
   if (s->qr_size == 0) {
      murmur_draw_text_wrapped(r, MURMUR_FONT_BODY,
                               "This link is too long for a QR code. Type it into your phone.",
                               m->pad_edge, top, side, 5, MURMUR_COLOUR_ERROR);
   }

   const int x = m->pad_edge + side + m->pad_tile;
   const int w = m->width - m->pad_edge - x;
   const int caption_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int title_h = murmur_font_line_height(r, MURMUR_FONT_TITLE);
   int y = top;

   murmur_draw_text(r, MURMUR_FONT_CAPTION, "Your phone should show this code:", x, y,
                    MURMUR_COLOUR_TEXT_DIM);
   y += caption_h + m->line_gap;
   murmur_draw_text(r, MURMUR_FONT_TITLE, murmur_session_oauth_match(), x, y,
                    MURMUR_COLOUR_TEXT);
   y += title_h + m->gap;
   /* Leave room for the note: its lines are a little taller than caption_h. */
   const int step = caption_h + 2 * m->line_gap;
   const int room = (murmur_content_bottom(r) - y - m->gap) / step - 2;
   y += murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, url, x, y, w,
                                 room > 1 ? room : 1, MURMUR_COLOUR_ACCENT_TEXT);
   y += m->gap;

   const char *note = murmur_session_oauth_note();
   murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION,
                            note[0] ? note : "Press A to type the code from your phone instead.",
                            x, y, w, 2, note[0] ? MURMUR_COLOUR_ERROR : MURMUR_COLOUR_TEXT_DIM);
   murmur_draw_hints(r, "A: type code   B: cancel");
}

/* The whole-screen single-field view used while the keyboard is up. */
static void
draw_editing(murmur_signin *s, murmur_render *r, murmur_surface_id surface)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   const int field = s->editing;
   const char *label = field < 0 ? "Code from your phone" : FIELDS[field].label;

   murmur_draw_page_title(r, label,
                          field == FIELD_PASSWORD
                             ? "App password, not your account password"
                             : "A / touch: type     B: backspace");

   /* Split play: the keys are on the GamePad, so the TV mirrors what is being
    * entered. The password is masked for the same reason it is on the pad —
    * display text is already the masked form. */
   if (murmur_render_reader(r)) {
      char shown[128];
      char caption[96];
      murmur_keyboard_display_text(&s->kb, shown, sizeof(shown));
      snprintf(caption, sizeof(caption), "%s, on the GamePad", label);
      const SDL_Rect panel = murmur_typing_area(r);
      murmur_draw_typing_panel(r, &panel, caption, shown);
      return;
   }

   const int top = murmur_content_top(r);
   const int value_h = m->font_body * 2;

   SDL_Rect value_rect = { m->pad_edge, top, m->width - 2 * m->pad_edge, value_h };
   murmur_draw_tile(r, &value_rect, 1.0f);

   char shown[128];
   murmur_keyboard_display_text(&s->kb, shown, sizeof(shown));
   const int text_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   murmur_draw_text_fitted(r, MURMUR_FONT_BODY, shown, value_rect.x + m->pad_tile,
                           value_rect.y + (value_h - text_h) / 2,
                           value_rect.w - 2 * m->pad_tile, MURMUR_COLOUR_TEXT);

   SDL_Rect keys = {
      m->pad_edge,
      value_rect.y + value_h + m->gap,
      m->width - 2 * m->pad_edge,
      murmur_keyboard_height(surface),
   };
   murmur_keyboard_draw(&s->kb, r, surface, &keys);
}

static void
draw_fields(murmur_signin *s, murmur_render *r, murmur_surface_id surface)
{
   const murmur_metrics *m = murmur_render_metrics(r);
   const bool touchable = (surface == MURMUR_SURFACE_DRC);

   murmur_draw_page_title(r, "Sign in",
                          "Leave App password empty to use browser OAuth");

   const int top = murmur_content_top(r);
   const int row_w = m->width - 2 * m->pad_edge;
   const int row_gap = touchable ? m->gap / 2 : m->gap;

   /*
    * A field row stacks its label above its value, so the height comes from
    * the two fonts rather than a guess. The floor keeps the row a usable touch
    * target if the font failed to load and the line heights come back as zero.
    */
   const int label_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
   const int value_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
   int row_h = m->pad_tile + label_h + value_h;
   if (row_h < m->font_body * 2) {
      row_h = m->font_body * 2;
   }
   /* Five rows (four fields and the button) have to fit between the header
    * and the footer; the status goes beside the button, not under it, because
    * with the rows at a readable size there is no room left below them. The
    * rows give up their padding first, never below what the label and value
    * need, and the GamePad's never below a fingertip. */
   {
      const int avail = murmur_content_bottom(r) - top - 4 * row_gap;
      const int fit = avail / 5;
      const int floor_h = label_h + value_h + 4;
      if (fit < row_h) {
         row_h = fit;
      }
      if (row_h < floor_h) {
         row_h = floor_h;
      }
      if (touchable && row_h < 44) {
         row_h = 44;
      }
   }
   /* Label and value as one block, centred in the row whatever its height. */
   const int text_top = (row_h - label_h - value_h) / 2;

   int y = top;
   for (int i = 0; i <= ROW_SHOW_PASSWORD; i++) {
      SDL_Rect row = { m->pad_edge, y, row_w, row_h };
      const bool focused = (s->focus == i);
      murmur_draw_tile(r, &row, focused ? 1.0f : 0.0f);

      if (i == ROW_SHOW_PASSWORD) {
         /* A toggle, not a field: its value is On or Off, never the password. */
         murmur_draw_text(r, MURMUR_FONT_CAPTION, "Show app password",
                          row.x + m->pad_tile, row.y + text_top, MURMUR_COLOUR_TEXT_DIM);
         murmur_draw_text(r, MURMUR_FONT_BODY, s->show_password ? "On" : "Off",
                          row.x + m->pad_tile, row.y + text_top + label_h, MURMUR_COLOUR_TEXT);
      } else {
         murmur_draw_text(r, MURMUR_FONT_CAPTION, FIELDS[i].label,
                          row.x + m->pad_tile, row.y + text_top, MURMUR_COLOUR_TEXT_DIM);

         char scratch[MURMUR_PASSWORD_MAX];
         const char *shown = field_display(s, i, scratch, sizeof(scratch));

         size_t capacity = 0;
         const char *raw = field_buffer(s, i, &capacity);
         const bool empty = (!raw || raw[0] == '\0');

         murmur_draw_text_fitted(r, MURMUR_FONT_BODY, shown,
                                 row.x + m->pad_tile,
                                 row.y + text_top + label_h,
                                 row_w - 2 * m->pad_tile,
                                 empty ? MURMUR_COLOUR_TEXT_DIM : MURMUR_COLOUR_TEXT);
      }

      if (touchable) {
         s->hit[i] = row;
      }
      y += row_h + row_gap;
   }

   /* Anything to say (a refusal, "Signing in...", a build that cannot sign
    * in) narrows the button and goes beside it. */
   const char *blocker = murmur_session_blocker();
   const bool busy = murmur_session_busy();
   const bool side = busy || (blocker != NULL) || s->status[0] != '\0';
   SDL_Rect submit = { m->pad_edge, y, side ? row_w * 2 / 5 : row_w, row_h };
   murmur_draw_tile(r, &submit, s->focus == ROW_SUBMIT ? 1.0f : 0.0f);
   const int submit_h = murmur_font_line_height(r, MURMUR_FONT_HEADING);
   murmur_draw_text_centred(r, MURMUR_FONT_HEADING, "Sign in", submit.x,
                            submit.y + (row_h - submit_h) / 2, submit.w,
                            MURMUR_COLOUR_ACCENT_TEXT);
   if (touchable) {
      s->hit[ROW_SUBMIT] = submit;
      s->hit_valid = true;
   }

   if (side) {
      const SDL_Rect box = { submit.x + submit.w + m->pad_tile, submit.y,
                             row_w - submit.w - m->pad_tile, row_h };
      /* If sign-in cannot work at all, say so here, rather than letting
       * someone type a password into a build that was never going to send it. */
      if (blocker && !busy) {
         char note[MURMUR_MESSAGE_MAX];
         snprintf(note, sizeof(note), "Sign-in is unavailable: %s. See Diagnostics.", blocker);
         const int line_h = murmur_font_line_height(r, MURMUR_FONT_CAPTION);
         const int lines = box.h / (line_h > 0 ? line_h : 1);
         murmur_draw_text_wrapped(r, MURMUR_FONT_CAPTION, note, box.x, box.y, box.w,
                                  lines > 0 ? lines : 1, MURMUR_COLOUR_ERROR);
      } else {
         draw_status(s, r, &box);
      }
   }

   murmur_draw_hints(r, murmur_session_busy() ? "Working..."
                                              : "A: edit or choose   Up/Down: move   B: back");
}

void
murmur_signin_draw(murmur_signin *s, murmur_render *r, murmur_surface_id surface)
{
   if (!s || !r) {
      return;
   }

   const char *pair_url = murmur_session_pair_url();
   const char *oauth_url = murmur_session_oauth_url();
   if (murmur_session_busy() && oauth_url[0]) {
      /* The TV keeps the QR code up while the GamePad takes a typed code. */
      if (s->entering_code && !murmur_render_reader(r)) {
         draw_editing(s, r, surface);
      } else {
         draw_oauth(s, r, oauth_url);
      }
   } else if (murmur_session_busy() && pair_url && pair_url[0]) {
      draw_pairing(r, pair_url, murmur_session_pair_code());
   } else if (s->editing >= 0) {
      draw_editing(s, r, surface);
   } else {
      draw_fields(s, r, surface);
   }
}

void
murmur_signin_ask_discard(murmur_popup *p)
{
   murmur_popup_open(p, "Erase your unreadable QR-code sign-in?");
   murmur_popup_add(p, MURMUR_POPUP_CANCEL, "Cancel, and do not sign in", "");
   murmur_popup_add(p, MURMUR_POPUP_DISCARD_OAUTH,
                    "Erase oauth.dat, oauth.tmp and oauth.key, then sign in", "");
}

bool
murmur_signin_discarded(murmur_signin *s, murmur_oauth_discard done)
{
   s->offer_discard = false;
   if (done == MURMUR_OAUTH_DISCARD_REFUSED) {
      murmur_signin_set_status(s,
                               "Nothing erased. Restart and retry. If it repeats, delete the "
                               "oauth files in users/<n>/: see the README.", true);
   } else if (done == MURMUR_OAUTH_DISCARD_FAILED) {
      murmur_signin_set_status(s,
                               "Not erased. Turn the console off and delete the oauth files "
                               "in users/<n>/: see the README.", true);
   } else {
      murmur_signin_set_status(s, "", false);
   }
   return done != MURMUR_OAUTH_DISCARD_REFUSED;
}
