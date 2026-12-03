#pragma once

/*
 * Application state and screen management.
 *
 * The app owns state only; it never owns windows or renderers. Draw is called
 * once per surface per frame with the same state, and each screen decides how
 * to lay itself out for that surface. This is the structural half of AGENTS.md
 * §5's two-mode requirement: the GamePad view is not a scaled TV view, it is a
 * separate layout driven from identical state.
 */

#include "input/input.h"
#include "ui/popup.h"
#include "ui/render.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
   MURMUR_SCREEN_HOME = 0,
   MURMUR_SCREEN_SPACES,
   MURMUR_SCREEN_CHANNELS,
   MURMUR_SCREEN_CHANNEL,
   MURMUR_SCREEN_SIGN_IN,
   MURMUR_SCREEN_DIAGNOSTICS,
   MURMUR_SCREEN_ENTROPY,
} murmur_screen;

/*
 * Off-TV Play, as in Cobalt. The GamePad always carries a complete UI; the
 * toggle decides which of the two a surface is drawing: in DUAL the TV reads
 * and the GamePad is the remote, and in GAMEPAD the pad is the whole app
 * while the TV drops to an idle card.
 */
typedef enum {
   MURMUR_DISPLAY_DUAL = 0,   /* TV reads, GamePad acts */
   MURMUR_DISPLAY_GAMEPAD,    /* TV idles; everything happens on the GamePad */
} murmur_display_mode;

typedef struct murmur_app murmur_app;

murmur_app *murmur_app_create(void);
void murmur_app_destroy(murmur_app *app);

/* Index of the highlighted home entry; lets tests navigate without guessing. */
int murmur_app_home_selection(const murmur_app *app);
murmur_screen murmur_app_screen(const murmur_app *app);
murmur_display_mode murmur_app_display(const murmur_app *app);

/* The open menu, for tests that tap its rows. NULL when no menu is up. */
const murmur_popup *murmur_app_popup(const murmur_app *app);

void murmur_app_update(murmur_app *app, const murmur_input *in, uint32_t now_ms);
void murmur_app_draw(murmur_app *app, murmur_render *r, murmur_surface_id surface);

bool murmur_app_should_quit(const murmur_app *app);

#ifdef __cplusplus
}
#endif
