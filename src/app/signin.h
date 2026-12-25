#pragma once

/*
 * The sign-in screen.
 *
 * Three flows share this screen (AGENTS.md §7): an app password typed on
 * Murmur's own keyboard (legacy), or, with the password left empty, OAuth
 * through a hosted Wolfram OAuth node whose URL goes in the service field, or,
 * in a build with an OAuth backend and the service field left alone, console
 * OAuth: a QR code to approve on a phone (docs/oauth.md).
 *
 * The screen has two modes and they are not a style choice: the GamePad panel
 * is 854x480, and a field list plus a full keyboard does not fit on it at a
 * readable size. So it shows the fields, and when a field is picked it hands
 * the whole screen over to that one field and its keyboard. Both surfaces use
 * the same mode logic, since a Pro Controller user watching the TV needs to see
 * exactly what the focus is doing.
 */

#include "atproto/oauth_code.h"
#include "atproto/oauth_port.h"
#include "atproto/session.h"
#include "input/input.h"
#include "ui/keyboard.h"
#include "ui/popup.h"
#include "ui/render.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Server, identifier, app password, the show-password toggle, then the sign-in button. */
#define MURMUR_SIGNIN_ROWS 5

typedef enum {
   MURMUR_SIGNIN_STAY = 0,
   MURMUR_SIGNIN_BACK,       /* the user backed out of the screen */
   MURMUR_SIGNIN_SUBMIT,     /* the user asked to sign in */
   MURMUR_SIGNIN_ASK_DISCARD, /* ... again, after a refusal that offers one */
} murmur_signin_action;

typedef struct {
   char service[MURMUR_SERVICE_MAX];
   char identifier[MURMUR_IDENTIFIER_MAX];
   char password[MURMUR_PASSWORD_MAX];

   int focus;        /* 0..MURMUR_SIGNIN_ROWS-1 */
   int editing;      /* field index being edited, or -1 */
   bool show_password; /* opt-in: draw the app password in plain text */
   murmur_keyboard kb;

   char status[MURMUR_MESSAGE_MAX];
   bool status_is_error;
   /* The last sign-in was refused over an unreadable QR-code sign-in: the next
    * press of Sign in asks about erasing it. Never asked unprompted, so a key
    * meant for something else cannot answer. */
   bool offer_discard;

   SDL_Rect hit[MURMUR_SIGNIN_ROWS];
   bool hit_valid;

   /* Console OAuth: the code being typed instead of using the relay, and the
    * QR code for the URL on screen, encoded once. */
   bool entering_code;
   char manual[MURMUR_OAUTH_MANUAL_MAX];
   char qr_url[MURMUR_OAUTH_AUTH_URL_MAX];
   uint8_t qr[57 * 57]; /* WF_QR_MAX_SIZE squared */
   int qr_size;         /* 0 when the URL did not fit */
} murmur_signin;

void murmur_signin_init(murmur_signin *s);

/* Zero the password in place. Called on success and on leaving the screen. */
void murmur_signin_clear_password(murmur_signin *s);

void murmur_signin_set_status(murmur_signin *s, const char *message, bool is_error);

murmur_signin_action murmur_signin_update(murmur_signin *s, const murmur_input *in);

/* Ask before erasing an unreadable QR-code sign-in. Cancel comes first, so a
 * second press of A does not erase. */
void murmur_signin_ask_discard(murmur_popup *p);
/* What the form does with the outcome of a confirmed erase. Whatever it was,
 * the next press of Sign in is a plain sign-in again. True if something may
 * have been erased, so the old sign-in must be reported as not revoked. */
bool murmur_signin_discarded(murmur_signin *s, murmur_oauth_discard done);

void murmur_signin_draw(murmur_signin *s, murmur_render *r, murmur_surface_id surface);

#ifdef __cplusplus
}
#endif
