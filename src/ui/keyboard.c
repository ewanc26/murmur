#include "ui/keyboard.h"

#include <stdio.h>
#include <string.h>

#define CHAR_ROWS 4
#define KB_ROWS   (CHAR_ROWS + 1)   /* character rows plus the function row */

#define LAYER_LOWER   0
#define LAYER_UPPER   1
#define LAYER_SYMBOLS 2
#define LAYER_EMOJI   3
#define EMOJI_PER_ROW 10

/*
 * Character rows.
 *
 * Digits sit on the top row of every layer rather than behind the symbol
 * toggle, because the two things people type into this app most are a handle
 * and an app password, and app passwords are hyphen-separated groups of
 * alphanumerics. For the same reason '-', '_' and '@' stay on the letter
 * layers instead of being banished to symbols.
 */
static const char *const LAYERS[3][CHAR_ROWS] = {
   { "1234567890", "qwertyuiop", "asdfghjkl.", "zxcvbnm-_@" },
   { "1234567890", "QWERTYUIOP", "ASDFGHJKL.", "ZXCVBNM-_@" },
   { "1234567890", "!@#$%^&*()", "-_=+[]{};:", "'\"\\|/?<>,~" },
};

/* Rendered by the monochrome Noto Emoji fallback font in romfs. */
static const char *const EMOJI[CHAR_ROWS][EMOJI_PER_ROW] = {
   { "😀", "😂", "😊", "😍", "🥰", "😭", "😅", "🙂", "😉", "😎" },
   { "👍", "👎", "👏", "🙏", "💪", "👀", "🤔", "😢", "😡", "🥺" },
   { "❤", "💔", "✨", "🔥", "🎉", "🌟", "💯", "☀", "🌙", "🌈" },
   { "🐱", "🐶", "🦊", "🌸", "🌿", "🍵", "☕", "🍕", "🎮", "📚" },
};

typedef enum {
   K_CHAR = 0,
   K_EMOJI,
   K_SHIFT,
   K_LAYER,
   K_SPACE,
   K_NEWLINE,
   K_BACKSPACE,
   K_OK,
   K_CANCEL,
} key_kind;

/*
 * The label is a small inline array rather than a pointer so a key_def stays
 * valid after being returned by value — a character key's label is built on
 * the fly and would otherwise have to live in a shared static buffer.
 */
typedef struct {
   char label[8];
   key_kind kind;
   int span;         /* width in grid units */
   char text[8];     /* K_CHAR only: one character, possibly multi-byte */
} key_def;

/*
 * The function row. Spans are grid units within the row, so the wide space bar
 * stays wide at both surface sizes without a second layout table.
 */
static const key_def FUNCTION_ROW[] = {
   { "Shift",  K_SHIFT,     2, { 0 } },
   { "#+=",    K_LAYER,     2, { 0 } },
   { "Space",  K_SPACE,     6, { 0 } },
   { "Del",    K_BACKSPACE, 2, { 0 } },
   { "OK",     K_OK,        2, { 0 } },
   { "Cancel", K_CANCEL,    3, { 0 } },
   { "Emoji",  K_EMOJI,     2, { 0 } },
};

/*
 * The same row for a field that takes line breaks. Ret pays for itself out of
 * the space bar rather than out of every key on the grid: both rows span 19
 * units, so a post body's keys are the size a handle's keys are.
 */
static const key_def FUNCTION_ROW_MULTILINE[] = {
   { "Shift",  K_SHIFT,     2, { 0 } },
   { "#+=",    K_LAYER,     2, { 0 } },
   { "Space",  K_SPACE,     4, { 0 } },
   { "Del",    K_BACKSPACE, 2, { 0 } },
   { "Ret",    K_NEWLINE,   2, { 0 } },
   { "OK",     K_OK,        2, { 0 } },
   { "Cancel", K_CANCEL,    3, { 0 } },
   { "Emoji",  K_EMOJI,     2, { 0 } },
};

#define FUNCTION_KEYS ((int) (sizeof(FUNCTION_ROW) / sizeof(FUNCTION_ROW[0])))
#define FUNCTION_KEYS_MULTILINE \
   ((int) (sizeof(FUNCTION_ROW_MULTILINE) / sizeof(FUNCTION_ROW_MULTILINE[0])))

static const key_def *
function_row(const murmur_keyboard *kb)
{
   return kb->multiline ? FUNCTION_ROW_MULTILINE : FUNCTION_ROW;
}

static int
function_count(const murmur_keyboard *kb)
{
   return kb->multiline ? FUNCTION_KEYS_MULTILINE : FUNCTION_KEYS;
}

static int
row_length(const murmur_keyboard *kb, int row)
{
   if (row < CHAR_ROWS) {
      return (kb->layer == LAYER_EMOJI) ? EMOJI_PER_ROW
                                        : (int) strlen(LAYERS[kb->layer][row]);
   }
   return function_count(kb);
}

/* Row `row`, column `col` of the current layer, resolved into a key. */
static key_def
key_at(const murmur_keyboard *kb, int row, int col)
{
   const int layer = kb->layer;
   if (row < CHAR_ROWS) {
      key_def k;
      memset(&k, 0, sizeof(k));
      if (layer == LAYER_EMOJI) {
         snprintf(k.label, sizeof(k.label), "%s", EMOJI[row][col]);
      } else {
         k.label[0] = LAYERS[layer][row][col];
      }
      k.kind = K_CHAR;
      k.span = 1;
      memcpy(k.text, k.label, sizeof(k.text));
      return k;
   }

   key_def k = function_row(kb)[col];
   /* The two mode keys name where they will take you, not where you are. */
   if (k.kind == K_LAYER) {
      snprintf(k.label, sizeof(k.label), "%s",
               (layer == LAYER_SYMBOLS) ? "ABC" : "#+=");
   } else if (k.kind == K_EMOJI) {
      snprintf(k.label, sizeof(k.label), "%s", (layer == LAYER_EMOJI) ? "abc" : "Emoji");
   } else if (k.kind == K_SHIFT) {
      snprintf(k.label, sizeof(k.label), "%s",
               (layer == LAYER_UPPER) ? "abc" : "ABC");
   }
   return k;
}

static int
row_span_total(const murmur_keyboard *kb, int row)
{
   if (row < CHAR_ROWS) {
      return row_length(kb, row);
   }
   const key_def *keys = function_row(kb);
   int total = 0;
   for (int i = 0; i < function_count(kb); i++) {
      total += keys[i].span;
   }
   return total;
}

/* --- geometry --- */

static int
key_height(const murmur_metrics *m)
{
   /* Two lines of body text tall, plus two pixels on the GamePad: that is 44
    * on the 480-line panel, about 7mm, where 36 was under 6mm — small for a
    * finger on the most-used control in the app. The TV keeps its 56. */
   return m->font_body * 2 + (m->height < 600 ? 2 : 0);
}

static int
key_gap(const murmur_metrics *m)
{
   int gap = m->gap / 2;
   return gap < 4 ? 4 : gap;
}

int
murmur_keyboard_height(murmur_surface_id surface)
{
   const murmur_metrics *m = murmur_metrics_for(surface);
   return KB_ROWS * key_height(m) + (KB_ROWS - 1) * key_gap(m);
}

/* --- editing --- */

static size_t
buffer_length(const murmur_keyboard *kb)
{
   return (kb->buffer && kb->capacity > 0) ? strlen(kb->buffer) : 0;
}

static void
append_str(murmur_keyboard *kb, const char *text)
{
   const size_t len = buffer_length(kb);
   const size_t add = strlen(text);
   if (len + add + 1 > kb->capacity) {
      return; /* Full. Silently ignoring is better than truncating a sequence. */
   }
   memcpy(kb->buffer + len, text, add + 1);
}

static void
backspace(murmur_keyboard *kb)
{
   size_t len = buffer_length(kb);
   if (len == 0) {
      return;
   }

   /* Every key on this keyboard is ASCII, but the buffer can also be seeded
    * from stored text, so step back over a whole UTF-8 sequence rather than
    * one byte and risk leaving a dangling continuation byte behind. */
   size_t i = len - 1;
   while (i > 0 && ((unsigned char) kb->buffer[i] & 0xC0) == 0x80) {
      i--;
   }
   kb->buffer[i] = '\0';
}

/* --- lifecycle --- */

void
murmur_keyboard_open(murmur_keyboard *kb, char *buffer, size_t capacity,
                       bool masked, bool multiline)
{
   if (!kb) {
      return;
   }

   memset(kb, 0, sizeof(*kb));
   kb->buffer = buffer;
   kb->capacity = capacity;
   kb->masked = masked;
   kb->multiline = multiline;
   kb->layer = LAYER_LOWER;
   /* Open on the home row rather than a corner: fewer presses to anywhere. */
   kb->row = 2;
   kb->col = 0;

   if (buffer && capacity > 0) {
      buffer[capacity - 1] = '\0';
   }
}

/* --- input --- */

static murmur_kb_result
press(murmur_keyboard *kb, key_def key)
{
   switch (key.kind) {
      case K_CHAR:
         append_str(kb, key.text);
         break;

      case K_SHIFT:
         /* Sticky, not one-shot. App passwords are all lowercase and handles
          * usually are too, so a caps toggle surprises people less than a
          * shift that silently switches back mid-word. */
         kb->layer = (kb->layer == LAYER_UPPER) ? LAYER_LOWER : LAYER_UPPER;
         break;

      case K_EMOJI:
         kb->layer = (kb->layer == LAYER_EMOJI) ? LAYER_LOWER : LAYER_EMOJI;
         break;

      case K_LAYER:
         kb->layer = (kb->layer == LAYER_SYMBOLS) ? LAYER_LOWER : LAYER_SYMBOLS;
         break;

      case K_SPACE:
         append_str(kb, " ");
         break;

      case K_NEWLINE:
         append_str(kb, "\n");
         break;

      case K_BACKSPACE:
         backspace(kb);
         break;

      case K_OK:
         return MURMUR_KB_ACCEPTED;

      case K_CANCEL:
         return MURMUR_KB_CANCELLED;
   }

   /* Switching layer can leave the cursor past the end of the new row. */
   int len = row_length(kb, kb->row);
   if (kb->col >= len) {
      kb->col = len - 1;
   }
   return MURMUR_KB_IDLE;
}

murmur_kb_result
murmur_keyboard_update(murmur_keyboard *kb, const murmur_input *in)
{
   if (!kb || !in || !kb->buffer) {
      return MURMUR_KB_IDLE;
   }

   if (murmur_input_pressed(in, MURMUR_BTN_LEFT)) {
      int len = row_length(kb, kb->row);
      kb->col = (kb->col + len - 1) % len;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_RIGHT)) {
      int len = row_length(kb, kb->row);
      kb->col = (kb->col + 1) % len;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_UP)) {
      kb->row = (kb->row + KB_ROWS - 1) % KB_ROWS;
   }
   if (murmur_input_pressed(in, MURMUR_BTN_DOWN)) {
      kb->row = (kb->row + 1) % KB_ROWS;
   }

   /* Rows are not all the same length, so clamp after any vertical move. */
   int len = row_length(kb, kb->row);
   if (kb->col >= len) {
      kb->col = len - 1;
   }
   if (kb->col < 0) {
      kb->col = 0;
   }

   /* B is backspace, which is the console convention and saves walking the
    * focus over to the Del key for every correction. Backing out of the field
    * entirely is the Cancel key. */
   if (murmur_input_pressed(in, MURMUR_BTN_BACK)) {
      backspace(kb);
   }

   if (murmur_input_pressed(in, MURMUR_BTN_CONFIRM)) {
      return press(kb, key_at(kb, kb->row, kb->col));
   }

   if (kb->hit_valid && in->touch_ended) {
      for (int i = 0; i < kb->hit_count; i++) {
         if (murmur_input_tapped(in, &kb->hit[i])) {
            kb->row = kb->hit_row[i];
            kb->col = kb->hit_col[i];
            return press(kb, key_at(kb, kb->row, kb->col));
         }
      }
   }

   return MURMUR_KB_IDLE;
}

/* --- drawing --- */

void
murmur_keyboard_draw(murmur_keyboard *kb, murmur_render *r,
                     murmur_surface_id surface, const SDL_Rect *area)
{
   if (!kb || !r || !area) {
      return;
   }

   const murmur_metrics *m = murmur_render_metrics(r);
   const int gap = key_gap(m);
   const int kh = key_height(m);
   const bool touchable = (surface == MURMUR_SURFACE_DRC);

   if (touchable) {
      kb->hit_count = 0;
   }

   for (int row = 0; row < KB_ROWS; row++) {
      const int count = row_length(kb, row);
      const int units = row_span_total(kb, row);
      const int y = area->y + row * (kh + gap);

      /* Unit width is derived from this row's own span total, so the function
       * row's wide keys line up with the character grid above it. */
      const int span_gaps = gap * (count - 1);
      const int unit_w = (units > 0) ? (area->w - span_gaps) / units : 0;
      if (unit_w <= 0) {
         continue;
      }

      int x = area->x;
      for (int col = 0; col < count; col++) {
         const key_def key = key_at(kb, row, col);
         const int kw = unit_w * key.span;
         SDL_Rect rect = { x, y, kw, kh };

         const bool focused = (row == kb->row && col == kb->col);
         murmur_draw_tile(r, &rect, focused ? 1.0f : 0.0f);

         SDL_Color colour = focused ? MURMUR_COLOUR_ACCENT_TEXT : MURMUR_COLOUR_TEXT;
         const int label_h = murmur_font_line_height(r, MURMUR_FONT_BODY);
         murmur_draw_text_centred(r, MURMUR_FONT_BODY, key.label,
                                  rect.x, rect.y + (kh - label_h) / 2, kw, colour);

         if (touchable && kb->hit_count < MURMUR_KB_MAX_KEYS) {
            kb->hit[kb->hit_count] = rect;
            kb->hit_row[kb->hit_count] = (short) row;
            kb->hit_col[kb->hit_count] = (short) col;
            kb->hit_count++;
         }

         x += kw + gap;
      }
   }

   if (touchable) {
      kb->hit_valid = true;
   }
}

void
murmur_keyboard_display_text(const murmur_keyboard *kb, char *out, size_t out_size)
{
   if (!out || out_size == 0) {
      return;
   }
   out[0] = '\0';

   if (!kb || !kb->buffer) {
      return;
   }

   /* One byte for the caret, one for the terminator. */
   if (out_size < 3) {
      snprintf(out, out_size, "_");
      return;
   }
   const size_t room = out_size - 2;

   size_t len = strlen(kb->buffer);
   size_t start = 0;

   if (kb->masked) {
      /* Mask by character, not by byte, so a multi-byte password does not draw
       * more dots than it has characters. */
      size_t chars = 0;
      for (size_t i = 0; i < len; i++) {
         if (((unsigned char) kb->buffer[i] & 0xC0) != 0x80) {
            chars++;
         }
      }
      if (chars > room) {
         chars = room;
      }
      memset(out, '*', chars);
      out[chars] = '_';
      out[chars + 1] = '\0';
      return;
   }

   /* Overlong input scrolls: keep the tail, which is where the caret is.
    * Step forward to a codepoint boundary so the window never opens on a
    * continuation byte. */
   if (len > room) {
      start = len - room;
      while (start < len && ((unsigned char) kb->buffer[start] & 0xC0) == 0x80) {
         start++;
      }
   }

   size_t copied = len - start;
   memcpy(out, kb->buffer + start, copied);
   out[copied] = '_';
   out[copied + 1] = '\0';
}
