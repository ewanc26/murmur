#pragma once

/*
 * Visual language.
 *
 * Murmur is dusk: a night-indigo sky, cards a shade lighter, and sunset amber
 * for selection and button prompts (ui/theme.c has the values and why). It
 * reads as its own app, not Cobalt's Wii U menu and not Colibri's web client.
 *
 * The two screens are NOT the same layout at different sizes. The GamePad is
 * a fixed 854x480 held at arm's length; the TV is 1280x720 viewed from across
 * a room. Each gets its own type scale and spacing (AGENTS.md §5), which is
 * why metrics are a per-surface struct rather than a set of globals.
 */

#include <SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Which physical output a surface is being drawn for. */
typedef enum {
   MURMUR_SURFACE_TV = 0,
   MURMUR_SURFACE_DRC,
   MURMUR_SURFACE_COUNT,
} murmur_surface_id;

#define MURMUR_TV_WIDTH   1280
#define MURMUR_TV_HEIGHT   720
#define MURMUR_DRC_WIDTH   854
#define MURMUR_DRC_HEIGHT  480

/* A Space's badge colour, picked from its DID. White text on each is held to
 * 4.5:1 by the palette contrast test. */
#define MURMUR_BADGE_TINT_COUNT 6
extern const SDL_Color MURMUR_BADGE_TINTS[MURMUR_BADGE_TINT_COUNT];
/* The glyph on a badge drawn in a tint. */
extern const SDL_Color MURMUR_COLOUR_BADGE_INK;

/*
 * Percentages, not point sizes: the two surfaces have their own body size and
 * the setting means the same amount of change on both. NORMAL is the size the
 * cards already used, so an untouched install looks exactly as it did.
 */
typedef enum {
   MURMUR_TEXT_SCALE_SMALL = 100,
   MURMUR_TEXT_SCALE_NORMAL = 115,
   MURMUR_TEXT_SCALE_LARGE = 130,
} murmur_text_scale;

extern SDL_Color MURMUR_COLOUR_BG_TOP;
extern SDL_Color MURMUR_COLOUR_BG_BOTTOM;
extern SDL_Color MURMUR_COLOUR_BAND_TOP;
extern SDL_Color MURMUR_COLOUR_BAND_BOTTOM;
extern SDL_Color MURMUR_COLOUR_TILE;
extern SDL_Color MURMUR_COLOUR_TILE_EDGE;
extern SDL_Color MURMUR_COLOUR_TEXT;
extern SDL_Color MURMUR_COLOUR_TEXT_DIM;
/* Page titles sit on the header band, which stays dark in every palette, so
 * they are deliberately not TILE (which is the card surface). */
extern SDL_Color MURMUR_COLOUR_HEADER_TEXT;
extern SDL_Color MURMUR_COLOUR_ACCENT;
/* Darker blue for text on white; ACCENT itself is too light to read at caption size. */
extern SDL_Color MURMUR_COLOUR_ACCENT_TEXT;
/* Text placed on an ACCENT fill (a control prompt's key chip). Dark themes use
 * a light accent, so this cannot simply be white. */
extern SDL_Color MURMUR_COLOUR_ON_ACCENT;
extern SDL_Color MURMUR_COLOUR_ERROR;
/* The control-prompt pill is a translucent surface, not a tile: it sits over
 * the footer and has to stay legible against either background. */
extern SDL_Color MURMUR_COLOUR_PILL;
/* Small read-only metadata chips (counts, domains) inside a tile. */
extern SDL_Color MURMUR_COLOUR_CHIP;

/* Per-surface type scale and spacing. */
typedef struct {
   int width;
   int height;

   int font_title;
   int font_heading;
   int font_body;
   int font_caption;

   int pad_edge;    /* screen margin */
   int pad_tile;    /* padding inside a tile */
   int gap;         /* gap between tiles */
   int tile_radius;
   int line_gap;    /* extra leading between wrapped body lines */
} murmur_metrics;

const murmur_metrics *murmur_metrics_for(murmur_surface_id surface);

#ifdef __cplusplus
}
#endif
