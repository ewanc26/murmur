/*
 * UI mockups: the real app and renderer on SDL's dummy video driver, fed
 * invented Colibri data, with every screen saved as a picture of the TV and
 * the GamePad.
 *
 * Nothing here talks to a network. The account is marked signed in directly
 * on the session, and the Spaces, channels and messages are written to the SD
 * card cache, which is what each screen shows while it would be fetching. That
 * makes the frames a faithful picture of the drawing code and nothing more:
 * they say nothing about whether Colibri answers, and they are not console
 * captures. Wolfram's mock PDS has no Colibri AppView, which is why this does
 * not go through it as Cobalt's snapshot harness does.
 *
 * Usage: murmur-mockup <output dir> <font.ttf>. Writes <scene>-<tv|drc>.bmp.
 */

#include "app/app.h"
#include "app/app_internal.h"
#include "app/entropyview.h"
#include "atproto/colibri.h"
#include "atproto/session.h"
#include "atproto/session_internal.h"
#include "cache/colibri_cache.h"
#include "input/input.h"
#include "ui/imagecache.h"
#include "ui/imageview.h"
#include "ui/render.h"
#include "util/clock.h"
#include "util/heap.h"
#include "util/userdata.h"

#include <wolfram/time.h>

#include <SDL.h>
#include <SDL_ttf.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void murmur_test_set_root(const char *path);
void murmur_test_set_heap(const murmur_heap_numbers *numbers);

static murmur_render *g_tv, *g_drc;
static murmur_app *g_app;
static murmur_input g_in;
static const char *g_dir;
static int g_failures;

#define ME_DID    "did:plc:mockupviewer"
#define ME_HANDLE "wren.example"

#define SPACE_DID "did:plc:birdwatchers"
#define CH_GENERAL "at:space/" SPACE_DID "/social.colibri.beta.channel.text/general"
#define CH_PHOTOS  "at:space/" SPACE_DID "/social.colibri.beta.channel.text/photos"

/* The thumbnail and viewer caches the app draws media from, one per surface,
 * filled with pictures this file paints instead of fetching. */
static murmur_imagecache *g_thumbs[2], *g_viewer[2];

/* Each channel's messages as parsed, with the signed links the SD cache
 * leaves out; put into the session once the channel is open, as a fetch
 * would. */
static murmur_message_list g_linked_general, g_linked_photos;

static void
draw_frame(void)
{
   murmur_imagecache_pump(g_thumbs[0], g_tv);
   murmur_imagecache_pump(g_thumbs[1], g_drc);
   murmur_imagecache_pump(g_viewer[0], g_tv);
   murmur_imagecache_pump(g_viewer[1], g_drc);
   murmur_render_begin(g_tv);
   murmur_app_draw(g_app, g_tv, MURMUR_SURFACE_TV);
   murmur_render_end(g_tv);
   murmur_render_begin(g_drc);
   murmur_app_draw(g_app, g_drc, MURMUR_SURFACE_DRC);
   murmur_render_end(g_drc);
}

static void
frame(murmur_button press)
{
   const uint32_t now = SDL_GetTicks();
   murmur_input_begin_frame(&g_in, now);
   if (press != MURMUR_BTN_COUNT) {
      g_in.pressed[press] = true;
   }
   murmur_input_end_frame(&g_in, now);
   murmur_app_update(g_app, &g_in, now);
   draw_frame();
}

static void
settle(int n)
{
   for (int i = 0; i < n; i++) {
      frame(MURMUR_BTN_COUNT);
      SDL_Delay(16);
   }
}

static void
press(murmur_button btn)
{
   frame(btn);
   settle(20);
}

static void
save(murmur_render *r, const char *scene, const char *which)
{
   SDL_Renderer *rd = murmur_render_sdl_renderer(r);
   int w = 0, h = 0;
   SDL_GetRendererOutputSize(rd, &w, &h);
   SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
   if (!s || SDL_RenderReadPixels(rd, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) != 0) {
      printf("FAIL %s/%s: could not read pixels\n", scene, which);
      g_failures++;
   } else {
      char path[512];
      snprintf(path, sizeof path, "%s/%s-%s.bmp", g_dir, scene, which);
      SDL_SaveBMP(s, path);
      printf("%s-%s.bmp (%dx%d)\n", scene, which, w, h);
   }
   SDL_FreeSurface(s);
}

/* The last drawn frame; the renderer keeps it after present on the software
 * driver, so draw once more to be sure it is the current state. */
/* The mockup build has no Wolfram, so every fetch the screens ask for is
 * refused with a "no ATProto SDK" notice. That is true of this binary and of
 * no real install, so it is cleared before a frame is kept; error_frame()
 * puts a real one back on purpose. */
static void
clear_notice(void)
{
   if (g_app) {
      g_app->notice[0] = '\0';
      g_app->notice_is_error = false;
      g_app->deferred = MURMUR_JOB_NONE;
   }
}

static void
shoot(const char *scene)
{
   clear_notice();
   draw_frame();
   save(g_tv, scene, "tv");
   save(g_drc, scene, "drc");
}

static void
expect_screen(murmur_screen want, const char *what)
{
   if (murmur_app_screen(g_app) != want) {
      printf("FAIL: expected the %s screen, got %d\n", what, (int) murmur_app_screen(g_app));
      g_failures++;
   }
}

/* --- invented data --- */

/* The mockups' "now": 2026-12-03 12:00 UTC. This replaces util/clock.c in the
 * harness (tests/Makefile leaves it out), so the ages in every frame, and the
 * PNGs made from them, change only when the drawing does. */
#define MOCKUP_NOW INT64_C(1796299200)

int64_t
murmur_time_now(void)
{
   return MOCKUP_NOW;
}

static void
stamp(int64_t seconds_ago, char *out, size_t cap)
{
   wf_time_format_rfc3339(murmur_time_now() - seconds_ago, out, cap);
}

/* A media link shaped like the AppView's: did, cid and space, then the
 * grant. The grant is invented; nothing here is fetched. */
static void
media_url(char *out, size_t cap, const char *cid, bool preview)
{
   snprintf(out, cap,
            "https://appview.example/xrpc/social.colibri.beta.blob.get?did=did%%3Aplc%%3Aheron"
            "&cid=%s&space=at%%3Aspace%%2Fbirds%s&viewer=did%%3Aplc%%3Amockupviewer"
            "&exp=1796302800&sig=mock",
            cid, preview ? "&variant=timeline" : "");
}

static void
add_picture(cJSON *list, const char *cid, const char *mime, int w, int h, const char *alt,
            bool spoiler)
{
   char url[512], preview[512];
   media_url(url, sizeof url, cid, false);
   media_url(preview, sizeof preview, cid, true);
   cJSON *a = cJSON_CreateObject();
   cJSON_AddStringToObject(a, "url", url);
   cJSON_AddStringToObject(a, "previewUrl", preview);
   cJSON_AddStringToObject(a, "mimeType", mime);
   cJSON_AddNumberToObject(a, "width", w);
   cJSON_AddNumberToObject(a, "height", h);
   if (alt) {
      cJSON_AddStringToObject(a, "alt", alt);
   }
   if (spoiler) {
      cJSON_AddBoolToObject(a, "spoiler", true);
   }
   cJSON_AddItemToArray(list, a);
}

static void
add_file(cJSON *list, const char *cid, const char *mime, const char *name, double size)
{
   char url[512];
   media_url(url, sizeof url, cid, false);
   cJSON *a = cJSON_CreateObject();
   cJSON_AddStringToObject(a, "url", url);
   cJSON_AddStringToObject(a, "mimeType", mime);
   cJSON_AddStringToObject(a, "name", name);
   cJSON_AddNumberToObject(a, "size", size);
   cJSON_AddItemToArray(list, a);
}

/* A picture to stand in for a photo: a sky going down to water or mud, a
 * low sun, and a line of birds, in colours set by `hue`. */
static SDL_Surface *
paint(int w, int h, int hue)
{
   SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
   if (!s) {
      return NULL;
   }
   static const Uint8 sky[4][3] = {{96, 140, 196}, {232, 150, 96}, {120, 160, 150}, {150, 120, 190}};
   static const Uint8 low[4][3] = {{60, 70, 60}, {90, 70, 60}, {50, 70, 90}, {70, 60, 80}};
   const Uint8 *a = sky[hue & 3], *b = low[hue & 3];
   const int horizon = h * 3 / 5;
   for (int y = 0; y < h; y++) {
      Uint32 *row = (Uint32 *) ((Uint8 *) s->pixels + y * s->pitch);
      for (int x = 0; x < w; x++) {
         int r, g, bl;
         if (y < horizon) {
            const int t = y * 255 / horizon;
            r = a[0] + (255 - a[0]) * t / 512;
            g = a[1] + (230 - a[1]) * t / 512;
            bl = a[2] + (200 - a[2]) * t / 512;
            const int dx = x - w * 2 / 3, dy = y - horizon * 4 / 5;
            if (dx * dx + dy * dy < (h / 12) * (h / 12)) {
               r = 255; g = 236; bl = 190;
            }
         } else {
            const int t = (y - horizon) * 255 / (h - horizon);
            r = b[0] + 40 * (255 - t) / 255;
            g = b[1] + 40 * (255 - t) / 255;
            bl = b[2] + 40 * (255 - t) / 255;
            if (((x / 7 + y / 3) % 11) == 0) {
               r += 30; g += 30; bl += 30;
            }
         }
         row[x] = 0xFF000000u | ((Uint32) (r > 255 ? 255 : r) << 16) |
                  ((Uint32) (g > 255 ? 255 : g) << 8) | (Uint32) (bl > 255 ? 255 : bl);
      }
   }
   /* Birds: small dark ticks along a line. */
   for (int k = 0; k < 9; k++) {
      const int bx = w / 8 + k * w / 14, by = horizon - h / 20 - (k % 3) * h / 60;
      for (int dx = -w / 90; dx <= w / 90; dx++) {
         const int y0 = by + (dx < 0 ? -dx : dx) / 2;
         if (bx + dx >= 0 && bx + dx < w && y0 >= 0 && y0 + 1 < h) {
            ((Uint32 *) ((Uint8 *) s->pixels + y0 * s->pitch))[bx + dx] = 0xFF1A1A22u;
            ((Uint32 *) ((Uint8 *) s->pixels + (y0 + 1) * s->pitch))[bx + dx] = 0xFF1A1A22u;
         }
      }
   }
   return s;
}

/* Every picture in `list`, painted and handed to the caches under the keys
 * the screens will ask for. */
static void
stock_pictures(const murmur_message_list *list)
{
   static const char *variants[2] = {"thumbnail", "timeline"};
   int hue = 0;
   for (int i = 0; i < list->count; i++) {
      const murmur_message *m = &list->items[i];
      for (int j = 0; j < m->attachment_count; j++, hue++) {
         const murmur_attachment *a = &m->attachments[j];
         if (a->kind != MURMUR_MEDIA_IMAGE && a->kind != MURMUR_MEDIA_GIF) {
            continue;
         }
         for (int v = 0; v < 2; v++) {
            char key[MURMUR_IMAGECACHE_URL_MAX], url[MURMUR_IMAGECACHE_URL_MAX];
            if (!murmur_media_source(a, variants[v], key, sizeof key, url, sizeof url)) {
               continue;
            }
            const int w = a->width ? a->width : 800, h = a->height ? a->height : 600;
            murmur_imagecache **caches = v == 0 ? g_thumbs : g_viewer;
            for (int c = 0; c < 2; c++) {
               murmur_imagecache_put(caches[c], key, paint(w / 2, h / 2, hue));
            }
         }
      }
      if (m->has_embed && m->embed.image[0]) {
         for (int c = 0; c < 2; c++) {
            murmur_imagecache_put(g_thumbs[c], m->embed.image, paint(240, 240, 3));
         }
      }
   }
}

/* Put a channel's linked messages into the session, as a fetch would. */
static void
show_linked(const murmur_message_list *list)
{
   SDL_LockMutex(g_session.lock);
   g_session.messages = *list;
   SDL_UnlockMutex(g_session.lock);
   stock_pictures(list);
   settle(4);
}

/* #photos: every kind of media Colibri serves, newest first as it does. */
static void
seed_photos(void)
{
   char when[40], uri[128];
   cJSON *root = cJSON_CreateObject();
   cJSON *arr = cJSON_AddArrayToObject(root, "messages");
   for (int i = 0; i < 5; i++) {
      static const int ago[5] = {120, 600, 1800, 3600, 7200};
      stamp(ago[i], when, sizeof when);
      snprintf(uri, sizeof uri, "at:space/%s/social.colibri.beta.message/p%d", SPACE_DID, i);
      cJSON *m = cJSON_CreateObject();
      cJSON_AddStringToObject(m, "uri", uri);
      cJSON_AddStringToObject(m, "createdAt", when);
      cJSON *a = cJSON_AddObjectToObject(m, "author");
      cJSON *att = cJSON_AddArrayToObject(m, "attachments");
      switch (i) {
         case 0:
            cJSON_AddStringToObject(a, "did", "did:plc:kestrel");
            cJSON_AddStringToObject(a, "handle", "kestrel.example");
            cJSON_AddStringToObject(a, "displayName", "Kes");
            cJSON_AddStringToObject(m, "text", "The whole flock from the hide this morning.");
            add_picture(att, "flock1", "image/jpeg", 1600, 1067, "Godwits lifting off the water", false);
            add_picture(att, "flock2", "image/jpeg", 1200, 1200, NULL, false);
            add_picture(att, "flock3", "image/gif", 800, 600, NULL, false);
            break;
         case 1:
            cJSON_AddStringToObject(a, "did", "did:plc:heron");
            cJSON_AddStringToObject(a, "handle", "heron.example");
            cJSON_AddStringToObject(a, "displayName", "Grey Heron Fan");
            cJSON_AddStringToObject(m, "text", "Not for the squeamish: what the sparrowhawk left.");
            add_picture(att, "hawk", "image/webp", 1200, 900, NULL, true);
            break;
         case 2: {
            cJSON_AddStringToObject(a, "did", ME_DID);
            cJSON_AddStringToObject(a, "handle", ME_HANDLE);
            cJSON_AddStringToObject(a, "displayName", "Wren");
            cJSON_AddStringToObject(m, "text", "Tide tables and the survey form for Saturday.");
            add_file(att, "tides", "application/pdf", "tide-tables-december.pdf", 248000);
            add_file(att, "call", "audio/ogg", "curlew-call.ogg", 1900000);
            cJSON *embeds = cJSON_AddArrayToObject(m, "embeds");
            cJSON *e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "uri", "https://birds.example/survey/saturday");
            cJSON_AddStringToObject(e, "title", "Winter wader survey: Saturday 5 December");
            cJSON_AddStringToObject(e, "siteName", "Estuary Birds");
            cJSON_AddStringToObject(e, "description", "Meet at the hide car park at 8. Bring a scope if you have one.");
            cJSON *img = cJSON_AddObjectToObject(e, "image");
            cJSON_AddStringToObject(img, "url", "https://appview.example/embed/image?u=survey&sig=mock");
            cJSON_AddItemToArray(embeds, e);
            break;
         }
         case 3: {
            cJSON_AddStringToObject(a, "did", "did:plc:owl");
            cJSON_AddStringToObject(a, "handle", "owl.example");
            cJSON_AddStringToObject(m, "text", "");
            cJSON *f = cJSON_AddObjectToObject(m, "forward");
            cJSON_AddStringToObject(f, "sourceName", "sightings");
            cJSON_AddStringToObject(f, "createdAt", when);
            cJSON_AddStringToObject(f, "text", "Barn owl hunting along the sea wall at dusk, quartering the rough grass.");
            cJSON *fa = cJSON_AddArrayToObject(f, "attachments");
            add_picture(fa, "barnowl", "image/png", 900, 1350, "A barn owl in flight, pale against the dusk", false);
            break;
         }
         default:
            cJSON_AddStringToObject(a, "did", "did:plc:kestrel");
            cJSON_AddStringToObject(a, "handle", "kestrel.example");
            cJSON_AddStringToObject(a, "displayName", "Kes");
            cJSON_AddStringToObject(m, "text", "Clip of the starlings coming in to roost.");
            add_file(att, "roost", "video/mp4", "murmuration.mp4", 18400000);
            break;
      }
      cJSON_AddItemToArray(arr, m);
   }
   char *json = cJSON_PrintUnformatted(root);
   if (!json || !murmur_colibri_parse_messages(json, strlen(json), CH_PHOTOS, murmur_time_now(),
                                               &g_linked_photos)) {
      printf("FAIL: mock photos did not parse\n");
      g_failures++;
   } else {
      murmur_colibri_cache_save_messages(ME_DID, &g_linked_photos);
   }
   free(json);
   cJSON_Delete(root);
}

static void
seed_cache(void)
{
   murmur_space_list spaces;
   murmur_space_list_reset(&spaces);
   static const struct { const char *did, *name, *handle; bool gone; } sp[] = {
      { SPACE_DID, "Birdwatchers", "birds.example", false },
      { "did:plc:wiiuhomebrew", "Wii U Homebrew", "homebrew.example", false },
      { "did:plc:atprotodev", "AT Protocol Developers", "atdev.example", false },
      { "did:plc:bookclub", "Slow Book Club", "", false },
      { "did:plc:retired", "Old Project Space", "", true },
   };
   for (size_t i = 0; i < sizeof sp / sizeof sp[0]; i++) {
      murmur_space *s = &spaces.items[spaces.count++];
      snprintf(s->did, sizeof s->did, "%s", sp[i].did);
      snprintf(s->name, sizeof s->name, "%s", sp[i].name);
      snprintf(s->handle, sizeof s->handle, "%s", sp[i].handle);
      s->unavailable = sp[i].gone;
   }
   murmur_colibri_cache_save_spaces(ME_DID, &spaces);

   murmur_channel_list ch;
   murmur_channel_list_reset(&ch);
   snprintf(ch.community, sizeof ch.community, "%s", SPACE_DID);
   /* Already in the order apply_categories leaves it: no category first,
    * then each category's channels. */
   /* unread: a dot; mentions: a count in a chip (both from listUnreadStatus). */
   static const struct { const char *rkey, *name, *topic, *category; bool text; bool unread; int mentions; } cs[] = {
      { "general", "general", "Anything with feathers", "", true, false, 0 },
      { "sightings", "sightings", "What you saw, where and when", "In the field", true, true, 3 },
      { "photos", "photos", "Pictures, with species if you know it", "In the field", true, true, 0 },
      { "gear", "gear", "Binoculars, scopes and field guides", "Kit", true, false, 0 },
      { "dawn-chorus", "dawn-chorus", "", "Kit", false, false, 0 },
   };
   for (size_t i = 0; i < sizeof cs / sizeof cs[0]; i++) {
      murmur_channel *c = &ch.items[ch.count++];
      snprintf(c->space, sizeof c->space, "at:space/%s/social.colibri.beta.channel.%s/%s",
               SPACE_DID, cs[i].text ? "text" : "voice", cs[i].rkey);
      snprintf(c->name, sizeof c->name, "%s", cs[i].name);
      snprintf(c->topic, sizeof c->topic, "%s", cs[i].topic);
      snprintf(c->category, sizeof c->category, "%s", cs[i].category);
      c->text = cs[i].text;
      c->unread = cs[i].unread;
      c->mentions = cs[i].mentions;
   }
   murmur_colibri_cache_save_channels(ME_DID, &ch);

   /* Messages go through the real parser, newest first as Colibri serves
    * them, so the mockup also exercises the flattening. */
   static const struct {
      int ago;
      const char *did, *handle, *name, *text;
      bool edited, extra;
   } ms[] = {
      { 40, ME_DID, ME_HANDLE, "Wren", "On my way to the estuary now, I'll post here if they're still about.", false, false },
      { 150, "did:plc:kestrel", "kestrel.example", "Kes", "Low tide is at half four so you've got a bit of time.", false, false },
      /* 50 seconds before the one above, by the same author: one run. */
      { 200, "did:plc:kestrel", "kestrel.example", "Kes", "They were still there ten minutes ago.", false, false },
      /* A minute after the spoonbills, edited: a continuation that has to
       * carry "(edited)" beside its text. */
      { 360, "did:plc:heron", "heron.example", "Grey Heron Fan", "Correction: two spoonbills and a little egret, now that I have looked again through the scope.", true, false },
      { 420, "did:plc:heron", "heron.example", "Grey Heron Fan", "Spoonbills! Three of them on the far mudflat, feeding in a line. Photo attached, sorry it's a bit far.", true, true },
      { 1500, "did:plc:kestrel", "kestrel.example", "Kes", "Anyone been down to the reserve this week?", false, false },
      { 4000, ME_DID, ME_HANDLE, "Wren", "Kettle's on.", false, false },
      /* 100 seconds before the one above: a run of two, with the newer one's
       * header dropped. */
      { 4100, ME_DID, ME_HANDLE, "Wren", "Morning all.\nFirst chiffchaff of the year in the garden today.", false, false },
      /* Yesterday evening, so a day divider falls between it and the rest. */
      { 50000, "did:plc:owl", "owl.example", "", "Tawny owls calling all night here. Lovely, until about 3am.", false, false },
   };
   cJSON *root = cJSON_CreateObject();
   cJSON *arr = cJSON_AddArrayToObject(root, "messages");
   for (size_t i = 0; i < sizeof ms / sizeof ms[0]; i++) {
      char when[40], uri[128];
      stamp(ms[i].ago, when, sizeof when);
      snprintf(uri, sizeof uri, "at:space/%s/social.colibri.beta.message/m%zu", SPACE_DID, i);
      cJSON *m = cJSON_CreateObject();
      cJSON_AddStringToObject(m, "uri", uri);
      cJSON_AddStringToObject(m, "createdAt", when);
      cJSON_AddStringToObject(m, "text", ms[i].text);
      cJSON *a = cJSON_AddObjectToObject(m, "author");
      cJSON_AddStringToObject(a, "did", ms[i].did);
      cJSON_AddStringToObject(a, "handle", ms[i].handle);
      if (ms[i].name[0]) {
         cJSON_AddStringToObject(a, "displayName", ms[i].name);
      }
      if (ms[i].edited) {
         cJSON_AddStringToObject(m, "updatedAt", when);
      }
      if (ms[i].extra) {
         cJSON *att = cJSON_AddArrayToObject(m, "attachments");
         add_picture(att, "spoonbills", "image/jpeg", 1600, 1067,
                     "Three spoonbills feeding in a line on the far mudflat", false);
      }
      cJSON_AddItemToArray(arr, m);
   }
   char *json = cJSON_PrintUnformatted(root);
   if (!json || !murmur_colibri_parse_messages(json, strlen(json), CH_GENERAL, murmur_time_now(),
                                               &g_linked_general)) {
      printf("FAIL: mock messages did not parse\n");
      g_failures++;
   } else {
      murmur_colibri_cache_save_messages(ME_DID, &g_linked_general);
   }
   free(json);
   cJSON_Delete(root);

   seed_photos();
}

static void
sign_in_mock(void)
{
   SDL_LockMutex(g_session.lock);
   g_session.state = MURMUR_AUTH_SIGNED_IN;
   g_session.resting_state = MURMUR_AUTH_SIGNED_IN;
   snprintf(g_session.did, sizeof g_session.did, "%s", ME_DID);
   snprintf(g_session.handle, sizeof g_session.handle, "%s", ME_HANDLE);
   snprintf(g_session.service, sizeof g_session.service, "https://pds.example");
   SDL_UnlockMutex(g_session.lock);
}

/* The first-run screen is opened by app startup only when the real seed file
 * is missing, which this harness does not provision; draw the view itself. */
static void
shoot_entropy(void)
{
   static murmur_entropy_view view;
   murmur_entropy_view_init(&view, "/dev/null/entropy.bin", "mock", 4);
   murmur_render *rs[2] = { g_tv, g_drc };
   const murmur_surface_id ids[2] = { MURMUR_SURFACE_TV, MURMUR_SURFACE_DRC };
   for (int i = 0; i < 2; i++) {
      murmur_render_begin(rs[i]);
      murmur_draw_page_title(rs[i], "Set up", "Build this console's seed");
      murmur_entropy_view_draw(&view, rs[i], ids[i], murmur_content_top(rs[i]));
      murmur_render_end(rs[i]);
   }
   save(g_tv, "first-run", "tv");
   save(g_drc, "first-run", "drc");
}

static void
walk(const char *prefix)
{
   char name[64];
#define SHOT(s) do { snprintf(name, sizeof name, "%s%s", prefix, s); shoot(name); } while (0)

   g_app->selected = 0; /* Spaces */
   settle(30);
   SHOT("home");
   press(MURMUR_BTN_CONFIRM);
   expect_screen(MURMUR_SCREEN_SPACES, "Spaces");
   SHOT("spaces");
   press(MURMUR_BTN_CONFIRM);
   expect_screen(MURMUR_SCREEN_CHANNELS, "Channels");
   SHOT("channels");
   /* Down to the last channel, so the list scrolls and the heading of the
    * section on screen is drawn at its top; then back to #general. */
   for (int i = 0; i < 4; i++) {
      press(MURMUR_BTN_DOWN);
   }
   SHOT("channels-scrolled");
   for (int i = 0; i < 4; i++) {
      press(MURMUR_BTN_UP);
   }
   press(MURMUR_BTN_CONFIRM);
   expect_screen(MURMUR_SCREEN_CHANNEL, "channel");
   show_linked(&g_linked_general);
   SHOT("channel");
   press(MURMUR_BTN_CONFIRM);
   SHOT("compose");
   /* A draft written and the keyboard closed: the state just before Y. The
    * keyboard's own keys are covered by the unit tests, so the harness sets
    * the result rather than steering a D-pad focus across the grid. */
   g_app->channel.typing = false;
   snprintf(g_app->channel.draft, sizeof g_app->channel.draft,
            "Still there? Bringing the scope.");
   settle(2);
   SHOT("draft");
   g_app->channel.draft[0] = '\0';
   /* Two back: the heron's run, whose second message was edited and carries
    * the note beside its text. */
   press(MURMUR_BTN_UP);
   press(MURMUR_BTN_UP);
   SHOT("channel-run");
   /* Five back in all, far enough that the day divider above this morning's
    * run is on screen. */
   for (int i = 0; i < 3; i++) {
      press(MURMUR_BTN_UP);
   }
   SHOT("channel-scrolled");

   /* A failed send: the notice strip must sit above the footer without
    * covering the newest message. */
   for (int i = 0; i < 5; i++) {
      press(MURMUR_BTN_DOWN);
   }
   snprintf(g_app->notice, sizeof g_app->notice, "%s",
            "Colibri did not take that message. You may not be allowed to post in this "
            "channel; try again.");
   g_app->notice_is_error = true;
   snprintf(name, sizeof name, "%schannel-error", prefix);
   draw_frame();
   save(g_tv, name, "tv");
   save(g_drc, name, "drc");
   while (murmur_app_screen(g_app) != MURMUR_SCREEN_CHANNELS) {
      press(MURMUR_BTN_BACK);
   }
   clear_notice();

   /* #photos: pictures in a grid, a spoiler, a GIF, files, a link preview
    * and a forward, then a picture in the viewer. */
   press(MURMUR_BTN_DOWN);
   press(MURMUR_BTN_DOWN);
   press(MURMUR_BTN_CONFIRM);
   expect_screen(MURMUR_SCREEN_CHANNEL, "photos");
   show_linked(&g_linked_photos);
   SHOT("channel-media");
   press(MURMUR_BTN_UP);
   press(MURMUR_BTN_UP);
   SHOT("channel-files");
   press(MURMUR_BTN_UP);
   SHOT("channel-forward");
   for (int i = 0; i < 3; i++) {
      press(MURMUR_BTN_DOWN);
   }
   press(MURMUR_BTN_ALT_X);
   if (!g_app->imageview.open) {
      printf("FAIL: X did not open the viewer in %s\n", prefix[0] ? prefix : "split play");
      g_failures++;
   }
   SHOT("viewer");
   press(MURMUR_BTN_BACK);
   if (g_app->imageview.open) {
      printf("FAIL: B did not close the viewer\n");
      g_failures++;
   }
   /* What a relaunch shows: the SD cache keeps no links, so pictures wait
    * for the fetch rather than loading from an expired one. */
   murmur_message_list *cached = malloc(sizeof *cached);
   if (cached && murmur_colibri_cache_load_messages(ME_DID, CH_PHOTOS, murmur_time_now(), cached)) {
      SDL_LockMutex(g_session.lock);
      g_session.messages = *cached;
      SDL_UnlockMutex(g_session.lock);
      settle(2);
      SHOT("channel-media-cached");
   }
   free(cached);

   while (murmur_app_screen(g_app) != MURMUR_SCREEN_HOME) {
      press(MURMUR_BTN_BACK);
   }
#undef SHOT
}

int
main(int argc, char **argv)
{
   g_dir = argc > 1 ? argv[1] : ".";
   const char *font = argc > 2 ? argv[2] : "../romfs/font.ttf";
   char root[512];
   snprintf(root, sizeof root, "%s/data", g_dir);
   murmur_test_set_root(root);
   murmur_colibri_cache_clear();

   SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
   SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
   if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0 || TTF_Init() != 0) {
      printf("SDL init failed\n");
      return 1;
   }
   (void) murmur_userdata_init(1u);
   (void) murmur_session_init();

   g_tv = murmur_render_create(MURMUR_SURFACE_TV, font, false);
   g_drc = murmur_render_create(MURMUR_SURFACE_DRC, font, false);
   if (!g_tv || !g_drc || !murmur_render_has_font(g_tv)) {
      printf("FAIL: renderers or font\n");
      return 1;
   }

   shoot_entropy();

   /* The media caches, sized as main.c sizes them. */
   g_thumbs[0] = murmur_imagecache_create(320, MURMUR_IMAGE_FIT_CONTAIN);
   g_thumbs[1] = murmur_imagecache_create(320, MURMUR_IMAGE_FIT_CONTAIN);
   g_viewer[0] = murmur_imagecache_create(720, MURMUR_IMAGE_FIT_CONTAIN);
   g_viewer[1] = murmur_imagecache_create(480, MURMUR_IMAGE_FIT_CONTAIN);
   murmur_render_set_thumbs(g_tv, g_thumbs[0]);
   murmur_render_set_thumbs(g_drc, g_thumbs[1]);
   murmur_render_set_viewer(g_tv, g_viewer[0]);
   murmur_render_set_viewer(g_drc, g_viewer[1]);

   /* Sign-in is refused without Wolfram; lift that so the form is drawn. */
   g_session.blocker = NULL;
   g_app = murmur_app_create();
   murmur_input_init(&g_in);
   settle(30);
   shoot("signed-out");

   g_app->selected = 1; /* Sign in */
   press(MURMUR_BTN_CONFIRM);
   expect_screen(MURMUR_SCREEN_SIGN_IN, "sign-in");
   shoot("sign-in");

   /* A refused sign-in: the server's words and Murmur's hint, which is the
    * longest status the form shows. It has to sit above the footer. */
   murmur_signin_set_status(&g_app->signin,
                            "Server said: Invalid identifier or password\n"
                            "The server rejected those details. Check the handle and app "
                            "password \xe2\x80\x94 an account password will not work here.",
                            true);
   draw_frame();
   save(g_tv, "sign-in-error", "tv");
   save(g_drc, "sign-in-error", "drc");
   murmur_signin_set_status(&g_app->signin, "", false);

   /* An OAuth pairing in progress. The link and code are placeholders: the
    * real ones are secrets and never leave the pairing screen. */
   SDL_LockMutex(g_session.lock);
   g_session.busy = true;
   snprintf(g_session.pair_url, sizeof g_session.pair_url,
            "https://oauth-node.example/pair?session=EXAMPLE");
   snprintf(g_session.pair_code, sizeof g_session.pair_code, "ABCD-1234");
   SDL_UnlockMutex(g_session.lock);
   draw_frame();
   save(g_tv, "pairing", "tv");
   save(g_drc, "pairing", "drc");
   SDL_LockMutex(g_session.lock);
   g_session.pair_url[0] = '\0';
   g_session.pair_code[0] = '\0';
   /* Console OAuth waiting for approval, with an invented request: the QR
    * code is real and leads nowhere. */
   snprintf(g_session.oauth_url, sizeof g_session.oauth_url,
            "https://pds.example/oauth/authorize?client_id=https%%3A%%2F%%2Fcroft.click"
            "%%2Foauth%%2Fmurmur%%2Fclient-metadata.json&request_uri=urn%%3Aietf%%3Aparams"
            "%%3Aoauth%%3Arequest_uri%%3Areq-0123456789abcdef0123456789abcdef");
   snprintf(g_session.oauth_match, sizeof g_session.oauth_match, "D21F-0EDF");
   SDL_UnlockMutex(g_session.lock);
   draw_frame();
   save(g_tv, "qr-sign-in", "tv");
   save(g_drc, "qr-sign-in", "drc");
   SDL_LockMutex(g_session.lock);
   g_session.busy = false;
   g_session.oauth_url[0] = '\0';
   g_session.oauth_match[0] = '\0';
   SDL_UnlockMutex(g_session.lock);
   while (murmur_app_screen(g_app) != MURMUR_SCREEN_HOME) {
      press(MURMUR_BTN_BACK);
   }

   /* Signed in with nothing cached and no Colibri to ask: the empty list
    * and whatever the failed fetch says. */
   sign_in_mock();
   g_app->selected = 0;
   press(MURMUR_BTN_CONFIRM);
   expect_screen(MURMUR_SCREEN_SPACES, "Spaces (empty)");
   settle(30);
   shoot("spaces-empty");
   clear_notice();
   press(MURMUR_BTN_BACK);

   /* Invented figures: the row's layout, not what a console reports. */
   const murmur_heap_numbers heap = {
      .capacity = 900u << 20, .claimed = 96u << 20, .in_use = 72u << 20,
      .free_in_claimed = 24u << 20, .top_chunk = 8u << 20,
   };
   murmur_test_set_heap(&heap);
   g_app->selected = 3; /* Diagnostics */
   press(MURMUR_BTN_CONFIRM);
   expect_screen(MURMUR_SCREEN_DIAGNOSTICS, "diagnostics");
   shoot("diagnostics");
   while (murmur_app_screen(g_app) != MURMUR_SCREEN_HOME) {
      press(MURMUR_BTN_BACK);
   }

   seed_cache();
   settle(5);
   walk("");

   g_app->selected = 2; /* TV display */
   press(MURMUR_BTN_CONFIRM);
   if (murmur_app_display(g_app) != MURMUR_DISPLAY_GAMEPAD) {
      printf("FAIL: TV display did not switch to GamePad only\n");
      g_failures++;
   }
   walk("offtv-");

   murmur_session_shutdown();
   for (int i = 0; i < 2; i++) {
      murmur_imagecache_destroy(g_thumbs[i]);
      murmur_imagecache_destroy(g_viewer[i]);
   }
   printf("%s\n", g_failures ? "mockups: FAILED" : "mockups: ok");
   return g_failures ? 1 : 0;
}
