#include "ui/theme.h"

/*
 * Murmur's palette: dusk, when starlings murmurate. A night-indigo sky that
 * warms to plum at the foot of the screen, cards a shade lighter than the sky,
 * and a sunset amber for the one thing that matters on a screen: what is
 * selected, and the button that does it.
 *
 * It is deliberately neither Cobalt's Wii U menu blue nor Colibri's violet.
 * Every text pairing is checked against WCAG AA by tests/test_main.c
 * ("palette contrast"), so a change here that stops reading at TV distance
 * fails the host tests rather than a review.
 */
SDL_Color MURMUR_COLOUR_BG_TOP      = { 0x19, 0x17, 0x33, 0xFF };
SDL_Color MURMUR_COLOUR_BG_BOTTOM   = { 0x2D, 0x1E, 0x3B, 0xFF };
/* The band is the sky above the ground, darker at the very top. */
SDL_Color MURMUR_COLOUR_BAND_TOP    = { 0x12, 0x0F, 0x26, 0xFF };
SDL_Color MURMUR_COLOUR_BAND_BOTTOM = { 0x19, 0x17, 0x33, 0xFF };
SDL_Color MURMUR_COLOUR_TILE        = { 0x26, 0x23, 0x42, 0xFF };
SDL_Color MURMUR_COLOUR_TILE_EDGE   = { 0x3A, 0x35, 0x60, 0xFF };
SDL_Color MURMUR_COLOUR_TEXT        = { 0xF3, 0xEE, 0xF8, 0xFF };
SDL_Color MURMUR_COLOUR_TEXT_DIM    = { 0xB9, 0xB0, 0xCF, 0xFF };
SDL_Color MURMUR_COLOUR_HEADER_TEXT = { 0xF3, 0xEE, 0xF8, 0xFF };
SDL_Color MURMUR_COLOUR_ACCENT      = { 0xFF, 0xB0, 0x4A, 0xFF };
SDL_Color MURMUR_COLOUR_ACCENT_TEXT = { 0xFF, 0xC5, 0x7A, 0xFF };
SDL_Color MURMUR_COLOUR_ON_ACCENT   = { 0x1B, 0x15, 0x30, 0xFF };
SDL_Color MURMUR_COLOUR_ERROR       = { 0xFF, 0x8F, 0x86, 0xFF };
SDL_Color MURMUR_COLOUR_PILL        = { 0x26, 0x23, 0x42, 0xF0 };
SDL_Color MURMUR_COLOUR_CHIP        = { 0x31, 0x2D, 0x52, 0xFF };

/* Muted, so a list of Spaces is told apart by colour without any of them
 * reading as selected: amber is kept for selection. */
const SDL_Color MURMUR_BADGE_TINTS[MURMUR_BADGE_TINT_COUNT] = {
   { 0x3E, 0x63, 0x9B, 0xFF }, { 0x3F, 0x7A, 0x6E, 0xFF },
   { 0x8A, 0x6A, 0x3C, 0xFF }, { 0x8B, 0x4F, 0x63, 0xFF },
   { 0x63, 0x51, 0x8E, 0xFF }, { 0x3F, 0x74, 0x8C, 0xFF },
};
const SDL_Color MURMUR_COLOUR_BADGE_INK = { 0xFF, 0xFF, 0xFF, 0xFF };

/*
 * TV metrics assume a living-room viewing distance: fewer, larger things.
 * The 28px body size is roughly the smallest that stays comfortable on a 720p
 * output at typical seating distance.
 *
 * The edge is 5% of the width (64 of 1280), the overscan-safe margin Android TV
 * specifies as 48dp at its 960-wide reference layout, and the same 5% Fire TV
 * asks apps to keep text and focus out of. At 48px (3.75%) a title or the first
 * letter of a row sat inside the region an older set may crop.
 */
static const murmur_metrics TV_METRICS = {
   .width        = MURMUR_TV_WIDTH,
   .height       = MURMUR_TV_HEIGHT,
   .font_title   = 52,
   .font_heading = 34,
   .font_body    = 28,
   .font_caption = 22,
   .pad_edge     = 64,
   .pad_tile     = 24,
   .gap          = 20,
   .tile_radius  = 16,
   .line_gap     = 6,
};

/*
 * The GamePad is not a scaled-down TV. It is a smaller panel held much closer,
 * so it takes a *denser* layout with proportionally smaller margins — scaling
 * the TV metrics by 854/1280 would waste most of the panel on padding.
 */
static const murmur_metrics DRC_METRICS = {
   .width        = MURMUR_DRC_WIDTH,
   .height       = MURMUR_DRC_HEIGHT,
   .font_title   = 30,
   .font_heading = 26,
   .font_body    = 21,
   .font_caption = 17,
   .pad_edge     = 20,
   .pad_tile     = 14,
   .gap          = 12,
   .tile_radius  = 12,
   .line_gap     = 4,
};

const murmur_metrics *
murmur_metrics_for(murmur_surface_id surface)
{
   return (surface == MURMUR_SURFACE_DRC) ? &DRC_METRICS : &TV_METRICS;
}
