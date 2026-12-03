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
#include "ui/render.h"
#include "util/clock.h"

#include <wolfram/time.h>

#include <SDL.h>
#include <SDL_ttf.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void murmur_test_set_root(const char *path);

static murmur_render *g_tv, *g_drc;
static murmur_app *g_app;
static murmur_input g_in;
static const char *g_dir;
static int g_failures;

#define ME_DID    "did:plc:mockupviewer"
#define ME_HANDLE "wren.example"

#define SPACE_DID "did:plc:birdwatchers"
#define CH_GENERAL "at:space/" SPACE_DID "/social.colibri.beta.channel.text/general"

static void
draw_frame(void)
{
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
   static const struct { const char *rkey, *name, *topic, *category; bool text; } cs[] = {
      { "general", "general", "Anything with feathers", "", true },
      { "sightings", "sightings", "What you saw, where and when", "In the field", true },
      { "photos", "photos", "Pictures, with species if you know it", "In the field", true },
      { "gear", "gear", "Binoculars, scopes and field guides", "Kit", true },
      { "dawn-chorus", "dawn-chorus", "", "Kit", false },
   };
   for (size_t i = 0; i < sizeof cs / sizeof cs[0]; i++) {
      murmur_channel *c = &ch.items[ch.count++];
      snprintf(c->space, sizeof c->space, "at:space/%s/social.colibri.beta.channel.%s/%s",
               SPACE_DID, cs[i].text ? "text" : "voice", cs[i].rkey);
      snprintf(c->name, sizeof c->name, "%s", cs[i].name);
      snprintf(c->topic, sizeof c->topic, "%s", cs[i].topic);
      snprintf(c->category, sizeof c->category, "%s", cs[i].category);
      c->text = cs[i].text;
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
         cJSON_AddItemToArray(att, cJSON_CreateObject());
      }
      cJSON_AddItemToArray(arr, m);
   }
   char *json = cJSON_PrintUnformatted(root);
   static murmur_message_list msgs;
   if (!json || !murmur_colibri_parse_messages(json, strlen(json), CH_GENERAL, murmur_time_now(),
                                               &msgs)) {
      printf("FAIL: mock messages did not parse\n");
      g_failures++;
   } else {
      murmur_colibri_cache_save_messages(ME_DID, &msgs);
   }
   free(json);
   cJSON_Delete(root);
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
   (void) murmur_session_init();

   g_tv = murmur_render_create(MURMUR_SURFACE_TV, font, false);
   g_drc = murmur_render_create(MURMUR_SURFACE_DRC, font, false);
   if (!g_tv || !g_drc || !murmur_render_has_font(g_tv)) {
      printf("FAIL: renderers or font\n");
      return 1;
   }

   shoot_entropy();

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
   g_session.busy = false;
   g_session.pair_url[0] = '\0';
   g_session.pair_code[0] = '\0';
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
   printf("%s\n", g_failures ? "mockups: FAILED" : "mockups: ok");
   return g_failures ? 1 : 0;
}
