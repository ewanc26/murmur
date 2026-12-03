#pragma once

/*
 * A modal list drawn over the current screen: the "More" menu on a post, and a
 * plain text page for showing a link's address. Items are copied in when it
 * opens, so nothing in it points into a feed buffer that a refresh could
 * rewrite.
 */

#include "input/input.h"
#include "ui/render.h"
#include "ui/theme.h"

#include <wolfram/qr.h>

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

   /* Text page mode, used to show a link's address. */
   bool text_mode;
   char text[MURMUR_POPUP_ARG_MAX];

   /* The text as a QR code (Wolfram's encoder), so a phone can scan a link the
    * console cannot open. qr_size is 0 when the text is not a link or did not
    * encode. Row-major, 1 for a dark module, no quiet zone. */
   int qr_size;
   uint8_t qr[WF_QR_MAX_SIZE * WF_QR_MAX_SIZE];

   SDL_Rect panel;
   SDL_Rect hit[MURMUR_POPUP_MAX];
   bool hit_valid;
} murmur_popup;

void murmur_popup_open(murmur_popup *p, const char *title);
void murmur_popup_add(murmur_popup *p, murmur_popup_kind kind, const char *label,
                      const char *arg);
void murmur_popup_show_text(murmur_popup *p, const char *title, const char *text);
void murmur_popup_close(murmur_popup *p);

/* Whether `text` is a web link, which is what the text page shows as a QR code. */
bool murmur_popup_text_is_link(const char *text);

/* Returns the chosen index, -1 while nothing was chosen, -2 when closed. */
int murmur_popup_update(murmur_popup *p, const murmur_input *in);

void murmur_popup_draw(murmur_popup *p, murmur_render *r, murmur_surface_id surface);

#ifdef __cplusplus
}
#endif
