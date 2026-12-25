#pragma once

/*
 * A modal list drawn over the current screen, such as the sign-out
 * confirmation. Items are copied in when it opens, so nothing in it points
 * into a session buffer that a refresh could rewrite.
 */

#include "input/input.h"
#include "ui/render.h"
#include "ui/theme.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MURMUR_POPUP_MAX 20
#define MURMUR_POPUP_LABEL_MAX 72
#define MURMUR_POPUP_ARG_MAX 128

typedef enum {
   MURMUR_POPUP_SIGN_OUT,
   MURMUR_POPUP_REFRESH,
   MURMUR_POPUP_CANCEL,
   MURMUR_POPUP_DISCARD_OAUTH,
} murmur_popup_kind;

typedef struct {
   murmur_popup_kind kind;
   char label[MURMUR_POPUP_LABEL_MAX];
   char arg[MURMUR_POPUP_ARG_MAX];
} murmur_popup_item;

typedef struct {
   bool open;
   char title[MURMUR_POPUP_LABEL_MAX];
   int count;
   int selected;
   murmur_popup_item items[MURMUR_POPUP_MAX];

   SDL_Rect panel;
   SDL_Rect hit[MURMUR_POPUP_MAX];
   bool hit_valid;
} murmur_popup;

void murmur_popup_open(murmur_popup *p, const char *title);
void murmur_popup_add(murmur_popup *p, murmur_popup_kind kind, const char *label,
                      const char *arg);
void murmur_popup_close(murmur_popup *p);

/* Returns the chosen index, -1 while nothing was chosen, -2 when closed. */
int murmur_popup_update(murmur_popup *p, const murmur_input *in);

void murmur_popup_draw(murmur_popup *p, murmur_render *r, murmur_surface_id surface);

#ifdef __cplusplus
}
#endif
