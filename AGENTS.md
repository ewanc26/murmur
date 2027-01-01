# AGENTS.md

Guidance for AI coding agents working in **murmur**.

— Murmur

**Murmur** is a native Wii U homebrew client for [Colibri](https://colibri.social), group chat on the AT Protocol (Spaces, their channels, and the messages in each). It targets the Aroma homebrew environment and is built with devkitPro/WUT and SDL2.

Murmur is built from **Cobalt** (`ewanc26/cobalt`, the Wii U Bluesky client), not beside it. Sign-in, the entropy seed, the worker thread, the renderer, the keyboard, list navigation and the two-screen layout are Cobalt's code, renamed. When a problem here looks like one Cobalt has already solved, read Cobalt first and copy its solution; Cobalt's AGENTS.md §13 explains most of what this file keeps.

If something here conflicts with the code, the code wins. Update this file to match.

---

## 1. Project Intent

- Give Wii U owners with Aroma a native way to read and write in Colibri Spaces.
- Ship something that works on the real console. Cemu is a pre-check; acceptance is the console. Hardware results come from Ewan only.
- Name: a murmur is a quiet conversation, and a murmuration a flock moving together, which suits group chat on a client named after Cobalt's sibling. The stack's mineral names are Cobalt's line; Murmur is deliberately not one.

## 2. Scope

v0.1 is: sign in (app password, or a Wolfram OAuth node), the first-run entropy seed, the Spaces list, a Space's channels, a channel's recent messages (newest at the bottom, author handle and age), sending a message from Murmur's keyboard, TV + GamePad with D-pad, stick and touch, and an SD card cache of Spaces, channels and recent messages.

Reading media is in scope (Ewan asked for the whole media pipeline, adapted from Colibri's source, on 3 December 2026): pictures and GIFs (first frame) inline and in a full-size viewer, a chip for video, audio and other files, link previews, and forwards.

Out of scope until someone decides otherwise: voice, DMs, moderation, notifications, search, reactions, uploads, video and audio playback (no decoder; Colibri serves no poster), animated playback, spoiler text facets, themes, and paging further back than the first page of messages.

## 3. Target Platform & Toolchain

- **Hardware:** Nintendo Wii U (Espresso tri-core PowerPC CPU, Latte GPU).
- **Homebrew environment:** [Aroma](https://aroma.foryour.cafe/) — the current, actively maintained Wii U CFW/homebrew environment (successor to Tiramisu). Do not target the old Homebrew Launcher/ELF flow; Aroma + RPX/WUHB is the supported path.
- **Toolchain:** devkitPro + **WUT** (Wii U Toolchain), installed via devkitPro's `pacman`. Executables are built as `.rpx` (native Wii U executable format, a modified ELF) and packaged as `.wuhb` for distribution via the Homebrew App Store / Aroma's Wii U Menu integration.
- **Build system:** devkitPro Makefiles (the de facto standard for WUT projects) with `wut_create_rpx`/`wuhbtool` for packaging. CMake is an acceptable alternative if it simplifies dependency management, but don't mix build systems within the repo.
- **Iteration target:** Cemu for fast local iteration and screenshot/UI validation, real hardware for acceptance. Cemu's networking, timing, and GX2 behavior diverge from a real console's — don't treat "works in Cemu" as "works on console" for anything networking-, threading-, or GamePad-timing-sensitive; those still need a real-hardware pass before a milestone is considered done. Expect the hardware deploy loop (build → copy to SD or push via Aroma's FTP server → run on console) to be slower than Cemu's; budget for that. Lean on liberal logging (see §9) so each hardware run still counts even with Cemu catching the obvious mistakes first.
- **Key WUT headers/subsystems you'll touch:**
  - `coreinit` — core OS functions, threading, memory.
  - `proc_ui`/`ProcUI` — process lifecycle; **must** be handled correctly or the app won't back out to the Wii U Menu cleanly.
  - `vpad` — GamePad input (buttons, touch screen, stylus).
  - `padscore` — Wii Remote/Pro Controller input, if supported as a secondary input method.
  - `nsysnet` / BSD-style sockets — networking.
  - `nn::ac` — network/account configuration status (confirm the console actually has a network connection before making requests).
  - `sysapp` — for launching system applications/returning to the menu if needed.
  - `gx2` — graphics; likely used indirectly via SDL2 rather than directly (see §6).

**Important platform quirk:** Aroma intercepts the HOME button before it reaches homebrew applications — `VPAD_BUTTON_HOME` will not arrive in Murmur's input handling. Do not build exit/pause flows that assume you can catch HOME; use `ProcUI`'s foreground/background/exit callbacks instead, and provide an in-app way to quit (e.g. a menu option or dedicated button combo).

## 4. Repository Structure

```
murmur/
├── src/
│   ├── main.c            entry point, frame loop, lifecycle events
│   ├── app/              screens: home, sign-in, entropy, spaces_view, channels_view, channel_view, diagnostics
│   ├── ui/               renderer, theme, keyboard, listnav, rowlist, popup, imagecache and imageview (Cobalt's)
│   ├── input/            VPAD/KPAD/touch
│   ├── net/              nn::ac status, http.c (Cobalt's no-bearer GET for media)
│   ├── atproto/          session (Cobalt's), colibri.c (pure parsing and bodies), session_colibri.c (the jobs)
│   ├── cache/            session_store.c (Cobalt's), colibri_cache.c
│   └── util/             log, paths, rng, entropy, clock, buildinfo
├── tests/                host sweep, link check, unit tests
├── tools/                cacert fetch, asset generator, checks, release scripts
└── romfs/                fonts and the trust store
```

## 5. UI

Cobalt's rules apply unchanged: every screen lays itself out per surface, `murmur_render_set_role()` marks the TV as `READER`, the GamePad as `REMOTE` in split play and `FULL` in Off-TV Play, and there is no second set of screens. Lists use `murmur_listnav` and draw through `ui/rowlist.c` (`murmur_rowlist_draw`), which every Murmur list screen shares; do not copy its row drawing into a screen. A list screen calls `murmur_listnav_move` first and `murmur_listnav_follow` last. Touch drags scroll lists through `murmur_input_drag_list`.

Murmur's look is its own: dusk. `ui/theme.c` holds the one palette (a night-indigo ground warming to plum, cards a shade lighter, sunset amber for selection and button prompts). It is not Cobalt's Wii U menu blue and not Colibri's violet; do not move it towards either. There is no theme switch (themes are out of scope, §2). Cards are flat with a top hairline; a focused card gets the amber ring and, if it is at least a quarter of the screen wide, the amber bar on its left edge. The header band is the dusk ramp with a fixed starling flock baked into it once per size, and an amber horizon line under it. Every text pairing is held to WCAG AA by the `palette contrast` unit test; a palette change that fails it is wrong, not the test. The icon, splash and logo are still Cobalt's mark recoloured; that is Ewan's decision (§10, Assets), and the palette does not change them.

Rows can carry an unread marker (`murmur_row.unread`, `murmur_row.mentions`), drawn at the right edge by `ui/rowlist.c`: a dot for unread, a count in a chip for mentions. Both use the text colours (the chip is `TEXT` on `TILE`, already in the contrast test), never the accent. Rows can carry a badge (`murmur_row.badge`): a Space gets its initial in `MURMUR_COLOUR_BADGE_INK` on one of `MURMUR_BADGE_TINTS` (in `ui/theme.c`) picked from its DID, and a channel a glyph from `MURMUR_FONT_ICON_MEDIUM` in `TEXT_DIM` on the chip colour. A badge never uses the accent: amber means selected. The palette contrast test checks the ink on every tint. Badge corners use `tile_radius`, because the corner texture is built at that radius and a larger one steps.

A row can sit under a heading (`murmur_row.section`). `murmur_rowlist_draw` draws it above the first row of each run and above the first row on screen, so a scrolled list still names its section. Rows sharing a heading must be adjacent: the heading is drawn where it changes, not looked up.

Home is one layout, `home_layout()` in `app_home.c`: Spaces as a hero tile on the left and the other four entries in a 2 x 2 block. The drawing on both surfaces, the GamePad's touch rectangles and the D-pad's `NEIGHBOUR` table all come from it. Change all three together, or the tile a press lands on will not be the one drawn there.

A status strip (the app's notice) reserves its height with `murmur_render_set_bottom_reserve()` before the screen draws, and `murmur_content_bottom()` already allows for it. Lay a screen out against `murmur_content_bottom()`, never against the footer's own position, or its last row runs under the strip. The reserve is cleared by `murmur_render_begin()`.

`app/channel_view.c` is modelled on Cobalt's `app/chat_thread.c`: messages are held oldest-first and drawn up from the bottom, `offset` counts messages skipped from the newest end, and the draft survives a failed send.

Messages group as Colibri's client groups them (`packages/ui/src/utils/message-groups.ts`): `murmur_colibri_message_joins()` is true for the same author, the same UTC day and less than `MURMUR_MESSAGE_GROUP_SECONDS` (five minutes, exclusive) apart, and never when either time is 0. A joined card drops its name line and sits 2 px under the one before. `murmur_colibri_new_day()` puts a day divider between two cards, labelled by `murmur_colibri_day_label()`. `draw_messages` lays out bottom-up first and draws second, because the topmost card on screen must carry its name line even when it continues a run that has scrolled off the top; do not merge the passes. The GamePad as a remote (one line per message) never drops a name line. Days are UTC days, because the console's clock gives Murmur no time zone.

Media sits under a card's text in Colibri's order: the forward (its source and up to three lines of its text beside a rule), the pictures, a chip for each other file, "+N more" when the message had more attachments than `MURMUR_ATTACHMENTS_MAX`, then the link preview card. One function, `media_block()`, both measures and draws it, so the bottom-up layout and the drawing cannot disagree; keep it that way. Pictures follow Colibri's `MediaGrid.tsx`: one picture at its own ratio clamped to 1:2..5:2 (4:3 when none is given) and at most a third of the surface high; several in rows by its `GROUPS` table, each cell 3:2 and filled (`murmur_image_cover_crop`, object-fit cover). Heights come from the declared width and height, never from the texture, so a picture arriving does not move the list. A card too tall to show whole at the top of the screen, a card squeezed while typing, and the GamePad as a remote summarise the media on one line (`murmur_channel_media_summary`) instead. A spoiler tile says "Spoiler" and is not fetched; opening it in the viewer is the reveal. X, and a tap on a picture on the GamePad, open the viewer (`ui/imageview.c`, Cobalt's) on the lowest message on screen whose pictures or summary can be seen; the viewer takes the frame before the popup and the hint pills, and closes if the channel is left.

## 6. Colibri

All XRPC, OAuth and crypto go through Wolfram. Colibri's lexicons (`social.colibri.beta.*`, from `colibri-social/api`, `packages/lexicons`) are not in Wolfram, so `src/atproto/colibri.h` names the NSIDs it uses and nothing else. Do not invent an NSID; take any new one from that repository and flag that Wolfram lacks it.

- **Channel categories are a second read**, `community.listCategories` (`MURMUR_NSID_LIST_CATEGORIES`, not in Wolfram), made after `listChannels` in the same job. `murmur_colibri_apply_categories` orders the list as Colibri's `normalizeChannelLayout` does: a channel goes to the first category that lists it, else to the category its own `category` key names if that exists, else to none, and channels in no category come first. A failed or unreadable categories reply is logged and leaves the list flat; it is never an error on screen. The order and the names are saved in the channel cache.
- **Unread state is a third read**, `channel.listUnreadStatus` (`MURMUR_NSID_LIST_UNREAD`, not in Wolfram as a call; its parser `wf_colibri_parse_unread_statuses` is in v0.60.0), made after the categories read in the same job with `community` and `limit=64`. `murmur_colibri_apply_unread` clears every channel's marker, then sets each status by canonical space ref, so a legacy `at://` status still matches. A failed or unreadable read is logged, never shown, and keeps the last-known markers: the job runs `murmur_colibri_keep_unread` over the fresh list before this read, from the list in memory while it is still that Space's, else from its cache. The state is saved in the channel cache as last known.
- **A read cursor is written only for what was seen on the TV** (#14, decided by Ewan): the placement (`messageView.placement`, else the rkey) of the newest card `draw_messages` drew on the TV surface, held for `MURMUR_READMARK_DWELL_MS` with no popup or picture viewer over it (`app/readmark.c`). Never write on channel open, from the GamePad, or in Off-TV Play. A newest card with lines dropped for want of room does not count; the `MESSAGE_LINES_MAX` ellipsis does, as Murmur never shows more, and so do pictures collapsed to their summary line. A message cached before placements were kept gives no cursor. `channel.putReadCursors` (`MURMUR_NSID_PUT_READ_CURSORS`, on the AppView) is sent through `murmur_session_queue_read`: `atproto/readqueue.c` holds the newest cursor per channel, and the worker writes them without ever making the session busy, after any waiting job, retrying a failure three times. A request already on the wire does delay the next job. Only that channel's marker is taken from the reply. Murmur does **not** write Colibri's `social.colibri.beta.channel.read` record to the personal space, which Colibri's client writes before this call, so do not claim the read state survives an AppView rebuild.
- **Reads go to Colibri's AppView**, `did:web:api.colibri.social#colibri_appview`, through the PDS with `wf_xrpc_client_set_proxy`. `call()` in `session_colibri.c` sends AppView calls through Wolfram's `wf_xrpc_*_via`, which sets the proxy for that one call and restores the client's own afterwards, so a later PDS call cannot inherit it. Wolfram's own Spaces credential path is a compile error on console builds (`WOLFRAM_BUILD_SPACES`), which is why reads do not use it.
- **Writes follow Colibri's own client** (`packages/app/src/data/polyfill/host-mode.ts`, `transport.ts`): ask `polyfill.getStatus`; `polyfill` and `migrating` write with `polyfill.applyWrites` on the AppView, and everything else, including an unknown mode or a failed status call, writes with `com.atproto.space.createRecord` on the PDS. On a host-mismatch answer (`RepoNotHosted`, `MethodNotImplemented`, `SpacesUnsupported`, HTTP 501, from `wf_colibri_host_mismatch`), or `InvalidRequest` "No service configured for com.atproto.space." (`wf_colibri_space_unserved`, #36, Colibri's `SpacesUnsupported`) on either route, refresh the mode and retry once on the other host. `murmur_colibri_send_retry` makes that decision, without looking at the route, as Colibri's `isHostMismatch` does.
- **The record key is a TID minted on the console** (`wf_tid_now`) before the first attempt, so the retry writes the same record. Do not let the server choose it.
- **Space references are canonicalised** to `at:space/...` (`wf_colibri_canonical_space`, from `wolfram/colibri_host.h`) wherever one enters: parsed channels and messages, and at `begin_messages`/`begin_send`. Colibri may serve the legacy `at://<did>/space/...` form, and Wolfram parses only the canonical one.
- **Responses are flattened once, on the worker**, into the fixed-size structs in `colibri.h`. Drawing touches only `char` arrays. Entries missing a required field are skipped, never guessed.
- **Media links are signed per viewer and expire.** The AppView serves each attachment as `url` and, for a resizable image, `previewUrl`, both `blob.get` links carrying `viewer`, `exp` and `sig` (an HMAC over did, cid, space, viewer and exp, in 15-minute buckets, good for about an hour: `apps/appview/src/media-token.ts`). Link-preview images are signed proxy links too. So `net/http.c` fetches them with no bearer, and they are capabilities: never log one whole (log the host), never write one to the SD cache. The signature does not cover `variant`, so a channel asks for `variant=thumbnail` (320 px) and the viewer for `timeline` (1280 px), by rewriting the link (`murmur_colibri_media_variant`), never by building one. The image cache keys on the blob (`<did> <cid> <variant>`, `murmur_media_source`), not on the link, because the link changes at every re-sign; a failed entry is retried only when asked for under a new link.
- **OAuth is a known risk.** Colibri's web client requests its own permission sets. A Wolfram OAuth-node session may not carry them, and the node may not forward `atproto-proxy`. Do not claim OAuth works with Colibri until Ewan has seen it work.

### Console OAuth (#45, `docs/oauth.md`)

- Every protocol step (discovery, PKCE, PAR, DPoP, exchange, refresh, revocation) is behind `atproto/oauth_port.h` and is Wolfram's to implement. No backend is installed: Wolfram v0.60.0 leaves OAuth out of console builds. Do not write a second one here. With no backend the sign-in screen behaves as it did before.
- Murmur's side: `oauth_flow.c` (the wait), `oauth_code.c` (handle, match code, typed code), `oauth_scope.c` (what is asked for and what was granted), `oauth_relay.c` and `session_oauth.c` (the relay call, resume, revoke), `cache/oauth_store.c` (one session for each Wii U user, in their `users/<n>/` folder).
- Change `MURMUR_OAUTH_SCOPE`, the table in `docs/oauth.md` and the hosted client metadata together.
- A rotated refresh token is saved before it is used. `oauth_store.c` must survive a power cut at any point; keep its interrupted-save tests.
- Never log an authorisation URL, `state`, a code or a token.
- Console OAuth has not run against a server or on a console. Do not claim it works.

## 7. The cache

`src/cache/colibri_cache.c` writes Spaces, each Space's channels and each channel's recent messages as small JSON files in the data root (`colibri-spaces.json`, `colibri-ch-<fnv>.json`, `colibri-msg-<fnv>.json`). Each file records a version, the account DID and its key; any mismatch is a miss, so one account never sees another's cache. Writes go to a temporary file and are renamed. A save that would pass the 512 KiB per-file read limit is refused instead of written unreadable. The cache as a whole has a 4 MiB budget (`MURMUR_COLIBRI_CACHE_BUDGET_BYTES`, #51): after each save, the least recently written cache files are evicted until the total fits, the file just written exempt. Eviction matches this module's exact file names (including `.tmp` leftovers) and only regular files, so it never touches the sign-in files, `users/` or the entropy seed in the same directory. The figure is derived from the bounded shapes in `colibri.h`, not measured; a real-card measurement is still owed (#51) and the budget is revisited when it lands. The `begin_*` calls preload from the cache under the session lock, then fetch. Sign-out clears every `colibri-*` file after the session. Media is cached without its links (version 2): kind, key, name, MIME type, size, dimensions, spoiler and alt, the link card's text and the forward's. A channel opened from the cache shows its pictures as loading until the fetch brings fresh links, and never fetches from a cached one. A channel file also keeps each channel's last-known unread state (`unread`, `mentions`); a file from before that has none, which reads as no marker, so the version is unchanged.

## 8. Coding Conventions

- Language: C-first, with C++ acceptable where it meaningfully reduces boilerplate (especially RAII for WUT resource cleanup). Keep C translation units under the existing `src/` module tree and place new C++ translation units only in top-level `cpp/`; the Makefile keeps `SOURCES` and `CPPSOURCES` separate. Don't mix idioms gratuitously within a single file.
- Match the WUT ecosystem's general style: snake_case for functions/variables, explicit resource cleanup (`OSScreen`/GX2/SDL objects freed on every exit path, including error paths — the Wii U does not forgive a leaked GX2 context the way a desktop OS forgives a leaked file handle).
- Every `ProcUI` foreground/background transition must be handled — don't assume the app stays foregrounded for its whole lifetime; the OS can background it (e.g. HOME menu overlays even though the button press itself isn't delivered to the app the same way).
- Log liberally during development (to console via any available debug output, or to a log file on SD) since on-device debugging is much harder than on a desktop target. Strip or gate verbose logging behind a debug build flag before release builds.
- No dynamic memory allocation inside per-frame render/input loops where avoidable — allocate once, reuse buffers. The Wii U's memory model is more forgiving than the Wii's but still nowhere near desktop-class.

### Commits

Murmur follows the same commit conventions as Wolfram and Cobalt (see that repo's `CONTRIBUTING.md`), so the two read as one body of work rather than two houses' styles:

- **`type(scope): description`.** Types in use across both repos: `feat`, `fix`, `docs`, `test`, `refactor`, `style`, `build`, `chore`. The scope is the module — `atproto`, `ui`, `app`, `net`, `cache`, `util`, `input`, `build`, `tests` — and is dropped when a change genuinely spans the repo (`docs: …`, `chore: …`). Description in lowercase, imperative, no trailing full stop.
- **Keep each commit to one module or concern**, on a feature branch.
- **Honest attribution.** Commit trailers must accurately reflect who/what did the work — a `Co-Authored-By:`, `Claude-Session:`, or `Generated with …` trailer is fine when an AI agent materially contributed, and human co-authors get the standard `Co-authored-by:` trailer too. Don't add trailers for contributors who weren't involved, and don't strip real ones — check the message reflects reality before committing.

## 9. Testing & Verification

- `make test` (= `make -C tests all`) runs the compile sweep with and without Wolfram, the link check against a host Wolfram build, the OAuth-node client and send-retry checks (`tests/pairing_main.c`, `tests/send_main.c`, which are skipped with no host Wolfram build and fails with a static-only one) and the unit tests. CI also runs `tools/check-shared-logic.sh` and builds the WUHB with devkitPPC.
- Unit-test every pure function in `atproto/colibri.c` and `cache/colibri_cache.c` when you change it. Nothing that talks to Colibri is tested on the host: there is no mock of Colibri's AppView.
- `make -C tests mockup` draws every screen with the real app and renderer from invented data, on both surfaces and in Off-TV Play, and fails if a screen does not open. It marks the session signed in and fills the SD card cache directly, so it needs no network and no Wolfram build. `python3 tools/make-mockups.py` turns the frames into `docs/mockups/*.png`. When a screen changes visibly, regenerate both and look at them before opening the PR; the guide shows them. They are mockups, never a substitute for the console.
- Cemu needs `otp.bin` and `seeprom.bin` to go online at all. Without them Murmur waits at the network gate; that is not a Murmur bug.
- State exactly what ran and where. Every network flow needs a console pass before it counts as working; file those as `needs-owner` issues.

## 10. Decisions Already Made (keep this current)

These are Cobalt's, and hold here because the code is Cobalt's. Where they mention Cobalt-only features (images, feeds, labels), the reasoning still applies to Murmur's equivalents.

### SDL2 owns ProcUI — do not drive it yourself

The Wii U SDL2 port drives ProcUI internally: `WIIU_VideoInit` calls `ProcUIInitEx` and registers the save/acquire/release callbacks, `WIIU_PumpEvents` calls `ProcUIProcessMessages` and turns the result into `SDL_QUIT` and the `SDL_APP_*` lifecycle events, and `WIIU_VideoQuit` calls `ProcUIShutdown`. (Verified against the symbols in `libSDL2.a`'s `SDL_wiiuvideo.o`.)

So Cobalt must **not** call `ProcUIInit`/`ProcUIProcessMessages`/`ProcUIShutdown`. Two consumers of one message queue means whichever loop runs first eats the foreground-release notifications the other needs — a fast route to an app that will not return to the Wii U Menu. §9's "handle every foreground/background transition" is satisfied by handling `SDL_APP_WILLENTERBACKGROUND` / `SDL_APP_DIDENTERFOREGROUND` in `src/main.c`. Textures do not survive a foreground release, so the text caches are flushed on re-acquire.

### wut owns nn::ac — do not initialise or finalise it

`__init_wut_socket` (linked in as soon as anything references sockets, which curl does) runs `socket_lib_init()`, `AddDevice()`, `ACInitialize()` and `ACConnectAsync()`. `__fini_wut_socket` calls `ACClose()` and `ACFinalize()` at exit.

`src/net/net.c` therefore only *queries* AC and uses synchronous `ACConnect()` as a fallback for wut's async connect not having landed yet. Calling `ACInitialize`/`ACFinalize` here would double-finalize against wut's own teardown.

### Wolfram is required for release builds

Cobalt's Makefile emits a loud  on plain `make` when Wolfram is absent, but `make bundle` hard-fails. A release build without Wolfram is not a supported configuration: every ATProto call fails silently at runtime, and the resulting `.wuhb` is indistinguishable from a working build until a user tries to sign in. `tools/publish.sh` and CI both verify `libwolfram.a` in the linker map before publishing. Do not bypass these checks.

### The Wii U has no usable CSPRNG — everything unpredictable fails closed

devkitPro's mbedTLS for Wii U does define `mbedtls_hardware_poll`, so seeding a DRBG from it compiles and runs. The package source (`wut-packages/mbedtls/mbedtls-2.28.8.patch`) shows it is, per byte:

```c
srand(OSGetSystemTick());
output[i] = rand() & 0xff;
```

and the `PKGBUILD` enables `MBEDTLS_NO_PLATFORM_ENTROPY`, so that is the **only** source in the pool — nothing sits behind it. Every draw from `mbedtls_entropy_func()` on this console is a function of the tick counter.

It also cannot be replaced at link time. The patch puts the function in `library/entropy.c`, the same translation unit that registers it in `mbedtls_entropy_init()`, so a competing definition collides and `ld --wrap` does not redirect an intra-unit reference. This was checked before designing around it.

Three consumers were affected, and all three now fail closed:

- **Wolfram's P-256 signing and key generation.** Wolfram already refuses this class of entropy on the Wii; `src/crypto/wiiu_random.c` does the same on Wii U until the application provisions 64 real bytes via `wf_wiiu_set_entropy_seed()`.
- **libcurl's TLS handshake** — client randoms and ephemeral key agreement for every HTTPS request. curl holds its own mbedTLS entropy context, so Wolfram's seed did not reach it. Fixed via `wf_xrpc_client_set_tls_rng()` (added to Wolfram for this), which installs `CURLOPT_SSL_CTX_FUNCTION` and calls `mbedtls_ssl_conf_rng()` on the config curl hands the callback. curl runs that callback after its own `mbedtls_ssl_conf_rng()` and before `mbedtls_ssl_setup()`, so ours covers the whole handshake — verified against curl 8.7.1, which is what `wiiu-curl` ships.
- **The credential store's device key and CTR nonces** (`src/cache/session_store.c`). A device key drawn from the tick counter is recoverable from the console's uptime when the file was created, and a repeated CTR nonce leaks the XOR of two saved sessions.

All three draw from one seed file. `src/util/rng.c` is Cobalt's own CTR-DRBG, seeded from it and never from `mbedtls_entropy_func()`; `provision_entropy()` in `src/atproto/atproto.c` seeds both it and Wolfram, then rotates.

**First-run seed from touch input.** A `.wuhb` installed from a GitHub release or the Homebrew App Store has no `entropy.bin`, and a seed inside the download would be the same for every console. So when the file is absent, `murmur_app_create` opens the Set up screen (`src/app/entropyview.c`) and the person scribbles on the GamePad. `src/util/entropy_gather.c` hashes touch positions and tick timing, credits a sample only per 4 pixels of movement, and needs 400 samples across 48 distinct 32x32 panel cells, so one-spot scribbling does not count. Device bytes (tick counter, time) are mixed in but earn no credit. It then saves the seed and asks for a restart, rather than starting the generators a second time mid-run. Rules: never log seed bytes; never replace a damaged (wrong-size) file silently, only create one when the file is absent; do not claim an entropy figure, because the amount a stroke carries on this panel has not been measured, and `make bundle` stays the preferred way. A seed file that already exists is never touched by this path.

**Seed derivation (issue #22).** The gather hashes its transcript with `wf_sha384` under the domain tag `murmur-seed-v2`, then makes the 64 seed bytes from two domain-separated SHA-384 digests: 48 bytes from the first, 16 from the second. SHA-256 is not on the CNSA 1.0 or 2.0 lists, so it is not used here. Seeds made under v1 are unaffected: they are read from the card, never re-derived.

Consequences to design around:
- **A missing seed disables networking.** This is a deliberate change from the earlier "not fatal" position, which was written believing curl's TLS was independent of the seed — it is not. `murmur_session_init()` reports a `no entropy seed` blocker and the sign-in screen refuses. If a seed loads but provisioning does not finish, the app's generator is shut down and the blocker is `seed setup failed`. Cobalt could complete a handshake in that state and it would look entirely normal to the user, which is exactly why it must not.
- **Seed provisioning follows Channel Blue** rather than inventing a second scheme. `make bundle` writes a new 64-byte seed with `openssl rand`, each time it runs, into `dist/wiiu/apps/murmur/entropy.bin`; the app reads it from `sd:/wiiu/apps/murmur/entropy.bin` and on every boot does load → seed both DRBGs → rotate → save → commit. The load hashes the file with the console's clock and tick counter (`murmur_entropy_seed_begin`), so each start has its own working seed (this does not replace rotation); the clock adds no entropy and never stands in for a missing file. The ordering is load-bearing: both DRBGs are deterministic, so booting twice on one seed regenerates identical key material *and* identical TLS client randoms, and the commit is withheld unless the replacement actually reached the card.
- The seed is **not distributable**. One per installation; `.gitignore` blocks `entropy.bin` and `dist/`.
- **Cobalt now requires a Wolfram with `wf_xrpc_client_set_tls_rng()`.** An older checkout will fail to compile rather than silently building without the fix, which is the right way round.
- **Worth reporting upstream.** The poll affects every Wii U homebrew using mbedTLS, not just Cobalt. No devkitPro issue for it was found. An honest upstream fix may have to be "fail" rather than "return tick bytes", since no PowerPC-reachable hardware RNG is documented for this console — IOSU gatekeeps the crypto hardware. Note that is *not found*, not *proven absent*; the WiiUBrew `/dev/crypto` page could not be read while checking.

### Memory is measured, not assumed

`util/memreport.c` is Cobalt's memory report without its allocation-failure hooks; `util/heap.c` reads the numbers and is console-only, so the host tests stand in for it. WUT gives newlib's malloc one block of MEM2 at start-up, so the figures come from `mallinfo` and that block's size, not from the system heap's free space. Murmur logs them at start-up, once a minute and at shutdown, and samples once a second while Diagnostics is open. The peak is the most seen by any sample, not a true high-water mark. None of the figures has been checked on a console.

### Each Wii U user has their own sign-in

`util/userdata.c` is Cobalt's, holding `session.dat`, `device.key` and the OAuth files under `users/<n>/`. `main.c` calls `murmur_userdata_init()` before anything reads them. The first identified user adopts the files an older build left in the data root, once, only when `users/legacy-claim` can be written or read; otherwise they are held (`users/legacy-quarantine`, `users/<n>/legacy-refused`) until removed by hand. `murmur_session_store_clear()` removes only the profile's own files and is what automatic failures use; only an explicit sign-out calls `murmur_session_store_sign_out()`, which wipes root sign-in files when the claim read at that moment names this user. `users/legacy-claim` also records the length and a hash of the root `session.dat`, `session.dat.tmp` and `device.key`; a file that no longer matches, or a claim without that record, is held: neither adopted nor wiped. A sign-in proven to be the user's is still wiped when a mark cannot be written, since keeping it would let it be adopted again. An unreadable OAuth session does not stop an app password being resumed, and a new sign-in moves it aside (`murmur_session_replace_oauth()`); only sign-out erases it, or the user's confirmed `murmur_session_discard_oauth()` after a refused sign-in. Reading a sign-in never creates a key. A key file of all zeros, which an erase cut short can leave, is still read with, since an earlier build may have sealed a session under it; it is replaced before sealing only when no session file beside it, and no older session still waiting, may depend on it, and is otherwise kept until sign-out. Clearing the OAuth store reports a key file that will not erase, like its session files. `murmur_session_store_clear()` does not erase a session it cannot read, and adoption does not remove a key it replaces: both go to `users/<n>/kept-<k>/` (`murmur_userdata_keep_aside()`), and a kept session makes sign-out report something left. A sign-in that is kept marks the profile refused while an older one is still waiting (`murmur_userdata_supersede_legacy()`, called when a job ends signed in, and again at start-up when the profile has its own session), as does an owned sign-out before it wipes, root first and key first. `users/legacy-signin-over` records that the older sign-in was taken over or wiped; root sign-in files appearing later are left alone. An unreadable `legacy-done` holds rather than skips. With no user or no folder, `murmur_user_path()` fails and no sign-in is read or saved. Never log, show or put in a path the console's user ID; `cache/oauth_store.c` keeps `oauth.dat`, `oauth.tmp` and `oauth.key` in the same folder; a folder holding only those is occupied, and a saved `oauth.dat` counts as that user's own sign-in. No release wrote the earlier root files named after the user ID, so nothing migrates them. The channel cache stays shared, keyed by account. Not run on a console.

### Font

`romfs/font.ttf` is **M PLUS Rounded 1c Medium** (OFL-1.1, text in `romfs/OFL.txt`): a rounded face close to the Wii U menu's, with Japanese built in. Murmur uses bundled fonts only, never the console's system fonts. `romfs/fallback.ttf` is Noto Emoji (monochrome, OFL-1.1) and covers codepoints it lacks (emoji); see `romfs/FONTS.md`.

### Asset paths are probed, not assumed

`src/util/paths.c` probes candidate content roots for a `content.marker` sentinel and logs every probe, so a failure to find assets on hardware shows up as an explicit list of what was tried rather than a bare "font load failed". `/vol/content` (WUHB) and the SD app directory (bare RPX) are both covered.

### Logging

`src/util/log.c` fans out to every sink wut offers — Cafe OS, UDP on port 4405, Aroma's LoggingModule, and `sd:/wiiu/apps/murmur/murmur.log` (flushed per line so it survives a hang). Given there is no emulator, `nc -ul 4405` from a PC on the same LAN is the fastest debug loop available.

### The trust store is fetched at build time, not committed

devkitPro's `wiiu-curl` is built against mbedTLS and the Wii U has no system certificate store behind it, so without an explicit `CURLOPT_CAINFO` every HTTPS request fails verification. This is the first thing that blocks §12's step 2, and it is not obvious from the failure: curl reports it as a connection error, which reads as a network problem.

`make` therefore runs `tools/fetch_cacert.sh` into `romfs/cacert.pem`, and `src/atproto/session.c` hands that path to `wf_xrpc_client_set_ca_bundle()`. The bundle is git-ignored on purpose — the Mozilla set expires, and a stale copy committed to the repo would fail on console months later looking like a network bug. `make cacert` forces a refresh. An offline build is not a hard failure: it produces a working RPX that simply cannot reach a PDS, and the diagnostics screen reports the trust store as missing.

`tools/publish.sh` always fetches the store from curl.se before it makes the tag, so a failed fetch stops the release before the tag is pushed, and after `make bundle` it checks `romfs/cacert.pem` with `tools/fetch_cacert.sh --check` (present, at least 20 certificates, not older than 30 days) — so a release cannot ship a bundle that fails on a console as a network bug. The diagnostics screen also prints the fetch client's own state (`murmur_http_reason()`), which names a missing store, a missing handshake RNG or a not-initialised client next to the trust-store line.

A trust store fixes certificate *verification* only. Handshake *randomness* is a separate problem on this platform and is dealt with in the entropy section above — both have to be right before the transport is worth trusting.

### Network I/O runs on a worker thread

Wolfram's transport is blocking libcurl. A sign-in against a cold PDS is several seconds of DNS, TLS handshake and server-side password hashing. Doing that on the frame loop would stop the app pumping SDL events — and since SDL owns ProcUI here, a stalled event pump is a stalled ProcUI message queue, i.e. a console sitting on a frozen frame that will not return to the Wii U Menu.

`src/atproto/session.c` therefore owns an SDL worker thread (the jobs themselves are in `session_auth.c`, `session_read.c`, `session_profile.c`, `session_lists.c` and `session_post.c`, sharing `session_internal.h`) with a one-job-at-a-time handoff: the UI submits a request, keeps drawing, and calls `murmur_session_poll()` each frame for the result. If `SDL_CreateThread` fails, requests fall back to running synchronously on the caller — functional, but visibly stalling — and the diagnostics screen reports which mode is live, because "slow" and "hung" look identical from the couch otherwise.

Any future network call belongs behind the same job mechanism. Adding a synchronous one anywhere on the frame path reintroduces the freeze.

### The session layer drives `wf_agent`

It briefly did not. `wf_agent` is the ergonomic entry point but it is opaque, and on a console with no system trust store and no usable entropy source its settings were unreachable — so the first cut composed `wf_session` by hand instead. That was a workaround, and it capped the client at whatever could be rebuilt call by call.

Both gaps were closed in Wolfram rather than around it (§8: extend the shared SDK, do not fork it), so `src/atproto/session.c` now uses `wf_agent` with `wf_agent_set_ca_bundle()` and `wf_agent_set_tls_rng()`. Three things came with that and are worth knowing before changing it:

- The agent installs **its own** transparent refresh-and-retry. Cobalt's hand-rolled refresh handler is gone; do not add another.
- `wf_agent_login()` re-points the client at the account's real PDS from `didDoc#atproto_pds`. Cobalt no longer does this itself.
- An OAuth-node session is not refreshed by the agent. It is built by `wf_agent_new_from_pairing()` from the completed pairing, with the CA bundle and TLS RNG applied before the bearer is set, and the broker owns refresh. Do not build that agent by hand.
- Because refreshes happen inside a request, `publish_session()` reads credentials back **out of** the agent and runs after every job, not just after sign-in. A channel fetch can rotate the tokens.

Still worth fixing in Wolfram:

- **`wf_session_login` returns a bare `wf_status`.** Fixed in part: `wf_agent_last_error` now also reports the session client's envelope, and Cobalt prepends it ("Server said: ...") to failed sign-in messages.
- **`struct wf_agent` is defined twice**, in `agent.c` and `_internal.h`, hand-synced. If they drift, translation units disagree about field offsets with no diagnostic.

### Credentials are stored encrypted, and that is worth less than it sounds

`src/cache/session_store.c` persists the session as AES-256-CTR under a 32-byte `device.key` generated per installation, satisfying §7's "encrypted or at minimum not in plaintext". Sign-out overwrites both files before unlinking so the tokens are not left in free clusters on the card.

Do not oversell it in the README or anywhere else. The key lives beside the file it protects, because the Wii U gives homebrew no keystore and no per-title secret to bind to. It defends against incidental exposure — a log, a screenshot, a stray copy of `session.dat` — and against nothing at all once someone has the whole card. If a future decision depends on this being real at-rest encryption, that decision is wrong.

### Text entry is Cobalt's own keyboard, not swkbd

`src/ui/keyboard.c` draws a QWERTY grid rather than calling the system software keyboard. swkbd is a C++ `nn::` API that composites itself into the app's GX2 render passes, and Cobalt only reaches GX2 through SDL2 — driving it would mean punching through the abstraction everything else is built on. §11 already flagged the swkbd overlay as slow and a GamePad touch keyboard as the faster option, so this is that.

It obeys §5's two-input rule by construction: touch on the GamePad, and a focus moved by D-pad or stick for someone on a Pro Controller. B is backspace; leaving a field is the Cancel key.

A field that takes line breaks passes `multiline` to `murmur_keyboard_open()`: the function row then carries **Ret**, paid for by a narrower space bar so both rows span the same 19 grid units and no other key changes size. Only a post's text is multiline — a handle, password, search query, chat message and image description are one line. The text renderer breaks on `\n` everywhere (cards, compose box, confirm preview, TV draft panel), so a break needs no other support once it is in the buffer; `murmur_text_wrapped_lines()` counts a blank line as a line, which is what keeps card heights right.

### Shared list state is the worker's, and needs the lock

The Spaces, channel and message lists are the worker's own buffers, handed to screens by pointer rather than copied. That is deliberate — copying 50 KB per frame to draw it is the alternative — but it means the UI must hold `murmur_session_lock()` across the *whole* of update and draw, which `app.c` does.

The reason is sharper than general tidiness. The worker edits these in place while a screen is on it: a like rewrites a counts line, a refresh clears and refills the list. A torn read of a counts line is not a one-frame flicker, because `ui/render.c`'s text cache keys on **string contents** — it renders the texture, then copies the key. A string that changes between those two steps gets its texture stored under the wrong key and draws wrongly until it is evicted, up to 128 lookups later.

SDL mutexes are reentrant, so accessors that take the lock internally are safe to call while it is held.

### On-screen prompts are themselves buttons, and only when they name exactly one

The footer pills are not decoration. `murmur_draw_hints` records where the
GamePad drew each keyed pill (`s_hint_hit`/`s_hint_keys`), and
`murmur_hints_tapped()` turns a tap on one into the button press it names — so
a Pro Controller user can read the prompts off the GamePad screen while holding
the pad, which is the whole point of drawing them there.

Three things about it are easy to get wrong, and all three have been wrong here
at least once:

- **A pill is only tappable if it names one specific button.** The key is
  looked up in `hint_key_button()`; `Up/Down`, `A/Left/Right` and `+` name
  ranges or chords, and half-applying one is worse than ignoring the tap. A
  spec with no `": "` at all (`"Working..."`, home's `"TV + GamePad"` status
  word) names nothing and is correctly inert.
- **Segments and pills are not one-to-one.** A spec may mix a bare word with
  keyed prompts (`profile.c`'s `"[Public]  +: tab   X: followers…"`), so rects
  are stored through `hint_seg.pill` — the index assigned when the key was
  parsed — never through the segment index. Indexing both by segment
  desynchronises them and a tap lands on the wrong button.
- **The overlays take the frame first.** `murmur_app_update` routes hint taps
  *after* the imageview and popup gates, not before. Both are drawn over the
  screen's own footer, so a tap on a pill while one is up belongs to the
  overlay; pressing the button as well would dismiss the popup and act on
  whatever was underneath it.

A pill is sized by the surface it is drawn for (`pill_font()`): the GamePad's
are body type and at least 44 px tall, because they are touched, and the TV's
are a caption, because nothing on it is. Screens lay their content out against
`murmur_content_bottom()` — the footer's own top edge — rather than a literal
`height - pad_edge - 28`, which is what keeps the last row out from under a
pill that grew. The header band only takes half the prompts when a row of them
fits there; with finger-sized pills it does not, so the whole row goes along
the bottom instead.

A pill is sized by the surface it is drawn for (`pill_font()`): the GamePad's
are body type and at least 44 px tall, because they are touched, and the TV's
are a caption, because nothing on it is. Screens lay their content out against
`murmur_content_bottom()` — the footer's own top edge — rather than a literal
`height - pad_edge - 28`, which is what keeps the last row out from under a
pill that grew. The header band only takes half the prompts when a row of them
fits there; with finger-sized pills it does not, so the whole row goes along
the bottom instead.

### Shared logic lives in Wolfram

`tools/check-shared-logic.sh` (CI job `shared-logic`, with a self-test that breaks each rule) fails if `src/` grows libcurl calls, the OAuth pairing method names, an XRPC URL, Colibri write routing or space-reference helpers that are Wolfram's, a `query_param` parser for signed media links, or mbedTLS outside `util/rng.*`, `cache/session_store.c`, `atproto/atproto.c` and `util/entropy.h`. Those four are Cobalt's DRBG, at-rest session encryption and entropy provisioning, carried over unchanged. When Wolfram takes one over, delete the local copy and tighten the check in the same PR.

### The user guide

`docs/guide.md` is written from the code, one section per screen. When you change a button binding or a footer prompt, change the guide in the same PR. Its pictures are `docs/mockups/*.png` from the mockup harness (§9).

### Assets

`tools/gen_assets.py` writes the icon, both splash screens and `docs/logo.svg`. The mark is Murmur's own: the figure-of-eight murmuration the band draws across every screen (`ui/render.c` `build_band`, the same LCG pattern), on the dusk ramp, with the amber horizon line under it. Each surface draws the same flock, so the console and the README carry one mark. Change the flock in `gen_assets.py` and the band together, or the two will stop matching.

---

## 11. General Working Rules

- Inspect the README, manifests, CI workflows, and nearby code before editing.
- Preserve existing architecture, naming, formatting, and error-handling conventions.
- Use project scripts for validation; never claim checks you did not run.
- Build incrementally: keep build directories and caches and rebuild only what changed. When a step fails, fix that step and resume; never restart the whole build for one failure. The `make clean` the README asks for before sharing a build still applies.
- Keep changes scoped and update tests or documentation when behavior changes.
- Treat generated files, credentials, deployment configuration, and release metadata as sensitive.
- **The release signing key is Ewan's alone** (#23). Never generate, store, read, request or use it, or any test key standing in for it, and never put it in CI or a repository secret. Ewan signs and releases himself, following `docs/releasing.md`. Change that page when `tools/release.sh` or `tools/publish.sh` changes.

<!-- flow:begin -->
## Unified flow (canonical: ewanc26/wolfram, docs/flow.md)

This block is byte-identical in every repo of the stack and is drift-checked by CI. Do not edit a copy; change it by PR to wolfram, then copy it out.

- Branch from main as `<type>/<slug>`. Types: feat fix docs ci chore refactor test perf build ui release (titles and commits also allow revert). Slug: lowercase `a-z 0-9 . _ -`.
- Commit subjects and PR titles are Conventional Commits: `type(scope): summary`. Keep commits focused. Never push an empty commit.
- Agent commits end with the `Co-Authored-By:` and `Claude-Session:` trailers the session supplies. PR descriptions use `.github/PULL_REQUEST_TEMPLATE.md` (What this changes, Verification, Docs) and end with the session link.
- Nothing goes straight to main. Branch, open a PR, wait for green CI, merge the PR with a rebase merge (never squash, never a merge commit). Required checks: `CI gate` and `flow / conventions`.
- A rebase merge lands every commit on main as written, so each commit stands alone: a conventional subject, builds, passes tests. Write review fixes as real conventional commits (`fix(scope): ...`), never "address review".
- Never force-push, so a PR branch is never rebased locally, and never merge main into a PR branch (a merge commit breaks the rebase merge; the flow check fails it). If a PR is behind or conflicted and GitHub can still rebase-merge it cleanly, merge it once CI is green on the current head. Otherwise cut a fresh branch from main, cherry-pick the commits, open a new PR linking the old one, and close the old one with a comment.
- Never merge red. Never force-push. Never skip, disable or delete a test to get green: read the job log, reproduce, fix the root cause, wait, repeat. A red main is fixed before anything else.
- Keep `CHANGELOG.md` current in every PR: a change outside docs/, .github/, test/, tests/ and *.md adds or edits a line under `## [Unreleased]` (Added, Changed, Fixed, Removed, Security), in the owner's voice, linking its PR or issue. A change no user can see says `Changelog: none — <reason>` in the PR body instead. `flow / changelog` enforces both, and that every tag has a section. Never hand-edit a released section; `tools/release.sh prepare` moves Unreleased.
- Update AGENTS.md, README and docs/ in the same PR as the change. AGENTS.md is imperative and exact; README and docs are user-facing prose.
- File issues through the forms in `.github/ISSUE_TEMPLATE/` (bug, enhancement, documentation, refactor, test, chore, parity gap, duplication, needs-owner); blank issues are off and security reports go through the private advisory link in `config.yml`. The forms are canonical in wolfram and drift-checked; only the area options differ per repo, and `python3 tools/repo_sync.py forms apply` writes them.
- Label every issue: exactly one kind (bug, enhancement, documentation, refactor, test, chore, question) and at least one `area: <x>`. The taxonomy is `.github/labels.yml` (canonical in wolfram, drift-checked as `flow / labels and metadata`); add a label there, never ad hoc. Repository description, homepage, topics and features are `.github/repo-metadata.yml`; the owner applies it with `tools/apply-repo-metadata.sh`, because agents cannot write repository metadata.
- State exactly what was verified and where (host, emulator, hardware). Never claim hardware you did not use.
- Releases go through the repo's own release script only, and only after every consumer in the stack has been verified against the change.
- Anything only the owner can supply (credentials, hardware results, money, irreversible actions): file an issue labelled `needs-owner` and move on.
- READMEs and logos follow `docs/house-style.md` (wolfram), checked by `flow / style`.
- No secrets in the repo or its CI. No Vercel. No registry publishing.
<!-- flow:end -->

## File naming

Source files are named `<scope>/<atom>.<ext>`: the directory is the scope and the file is one atom. This applies to every language, with the language's own extension (for C, `.c` and `.h`; for C++, `.cpp` and `.hpp`).

A screen with its own selection and touch state is an atom of its own: `app/<screen>_view.c` owns that screen's update/draw pair and hit rectangles, and its `.h` declares them. `spaces_view.c`, `channels_view.c` and `channel_view.c` follow this; `app_internal.h` keeps shared app state and helpers, not per-screen prototypes. The home menu and sign-in still live in `app_home.c` because they share the menu lifecycle; split a screen out when it grows its own independent state, not merely to shorten a file.

<!-- allowed-agents -->
## Allowed agents

Only **Claude** (Anthropic) and **Mistral** (Mistral AI) may be used as coding agents in this repository. This rule supersedes any earlier agent-attribution guidance in this file. This limit keeps the repository's contributor list clean: every agent credited in a commit trailer appears as a contributor. It governs commit metadata only, so outside contributors may use any tool, as long as their commits credit only the agents listed here.

- Agent-assisted commits must credit only one of those agents:
  - `Co-Authored-By: Claude <noreply@anthropic.com>`
  - `Co-Authored-By: Mistral Vibe <vibe@mistral.ai>`
- Allowed agent footers are `🤖 Generated with [Claude Code](https://claude.com/claude-code)` and `🤖 Generated with [Mistral Vibe](https://mistral.ai)`.
- Do not add `Co-Authored-By:` trailers, `Generated with` footers, author names, or committer identities for any other agent or AI tool.
- Do not credit another agent in commit metadata.
