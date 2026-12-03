#pragma once

/*
 * Input abstraction.
 *
 * AGENTS.md §5 requires every screen to be usable two ways: touch on the
 * GamePad, and D-pad/buttons for someone on a Pro Controller with the GamePad
 * out of view. Screens therefore never read SDL events directly — they read a
 * murmur_input snapshot that both paths feed into.
 *
 * Aroma swallows HOME before it reaches the app (AGENTS.md §3), so there is no
 * HOME button here; quitting goes through ProcUI plus an explicit in-app exit.
 */

#include <SDL.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
   MURMUR_BTN_UP = 0,
   MURMUR_BTN_DOWN,
   MURMUR_BTN_LEFT,
   MURMUR_BTN_RIGHT,
   MURMUR_BTN_CONFIRM,
   MURMUR_BTN_BACK,
   MURMUR_BTN_MENU,
   /*
    * The GamePad's X and Y. The D-pad plus A/B/+ was full once posts became
    * interactive — like, repost, open, back and refresh took every binding a
    * list screen had — and burying the rest behind a menu would make them
    * unreachable one-handed, which is how this app is actually held.
    */
   MURMUR_BTN_ALT_X,
   MURMUR_BTN_ALT_Y,
   /*
    * The L and R shoulder buttons. The TV's right-hand detail column scrolls
    * on these, because every face button and both sticks are taken on the TV
    * (the sticks drive the D-pad). Not mapped on the GamePad layout.
    */
   MURMUR_BTN_SHOULDER_L,
   MURMUR_BTN_SHOULDER_R,
   MURMUR_BTN_COUNT,
} murmur_button;

typedef struct {
   bool held[MURMUR_BTN_COUNT];
   bool pressed[MURMUR_BTN_COUNT];  /* rising edge, plus auto-repeat */
   uint32_t held_since[MURMUR_BTN_COUNT];
   uint32_t next_repeat[MURMUR_BTN_COUNT];

   /* Touch, already mapped into GamePad pixel coordinates (854x480). */
   bool touch_down;
   bool touch_began;
   bool touch_ended;
   int touch_x;
   int touch_y;
   /* The touch that just ended was a drag, not a tap. Set with touch_ended; a
    * drag is never also a tap, so murmur_input_tapped is false for it. */
   bool touch_dragged;

   bool quit_requested;
} murmur_input;

void murmur_input_init(murmur_input *in);
void murmur_input_shutdown(void);

/* Clear per-frame edges. Call once before pumping events. */
void murmur_input_begin_frame(murmur_input *in, uint32_t now_ms);

void murmur_input_handle_event(murmur_input *in, const SDL_Event *event);

/* Apply auto-repeat for held directions. Call after all events are handled. */
void murmur_input_end_frame(murmur_input *in, uint32_t now_ms);

static inline bool
murmur_input_pressed(const murmur_input *in, murmur_button btn)
{
   return in->pressed[btn];
}

static inline bool
murmur_input_held(const murmur_input *in, murmur_button btn)
{
   return in->held[btn];
}

/*
 * Scroll a list by touch: move `*selected` by the whole rows a finger dragged
 * along the screen has covered this frame (up is forward, down is back),
 * clamped to 0..count-1. One row is the average height of the rows drawn last
 * frame (`hit`, `hit_count`; NULL or 0 for a default), so the list follows the
 * finger at about its speed whatever the card heights. Call once per frame,
 * from the screen that owns the list.
 */
void murmur_input_drag_list(const murmur_input *in, int *selected, int count,
                            const SDL_Rect *hit, int hit_count);

/* True if a touch was released inside `rect` this frame (GamePad coords). A drag
 * that happens to end there is not a tap. */
bool murmur_input_tapped(const murmur_input *in, const SDL_Rect *rect);

#ifdef __cplusplus
}
#endif
