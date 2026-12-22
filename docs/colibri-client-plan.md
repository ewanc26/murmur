# Completing Murmur as a Colibri client

Status: consultation, written 3 December 2026. Nothing here is built yet. It answers three questions: what protocol-level code Murmur still holds that belongs in Wolfram, what a complete Colibri client needs that Murmur lacks, and in what order to close the gap. Blockers are flagged where they apply.

Rule (from Ewan): the OAuth node and any other protocol-level code goes in Wolfram. Murmur consumes it from there. Murmur keeps the screens, the console-specific storage and the fixed-size structs it draws from.

## 1. Where Murmur stands

Working on the code path, and verified only in Cemu and in mockups (nothing has run on a console):

- Sign-in with an app password, or through an OAuth node.
- First-run entropy seed, Spaces, channels with categories, and each channel's first page of messages.
- Sending plain text from Murmur's keyboard.
- Media reading: pictures, GIF first frames, viewer, file chips, link previews, forwards (PR #18, open).
- SD card cache of Spaces, channels and messages.
- Diagnostics.

Not done: everything in section 3.

## 2. Protocol-level code in Murmur that should move to Wolfram

I read `src/atproto/`, `src/net/`, `src/cache/` and `src/util/` for this. The table gives each item, where it lives now, and what Wolfram already offers.

| # | What | Where in Murmur | Wolfram today | Verdict |
|---|------|-----------------|---------------|---------|
| 1 | OAuth pairing: begin, poll, parse, sleep and cancel loop | `session_auth.c` (`pair_*`, `wf_oauth_pair_run`) | Already in Wolfram (`oauth_pairing.h`). Murmur supplies only hooks. | Already moved. Keep the hooks (UI state) in Murmur. |
| 2 | Turning the node's result into a session: `new_wf_agent(poll.service)` builds the agent by hand from the node's service URL | `session_auth.c` (after `wf_oauth_pair_run`) | No single call takes a pairing result and returns an agent | **Move.** Add a Wolfram call that builds an agent from a pairing result. |
| 3 | Node client: `wf_xrpc_client_new(in->service)` made in Murmur to drive the pairing | `session_auth.c:170` | Wolfram creates the client inside `wf_oauth_pair_run`'s caller | **Move.** Let Wolfram take the node URL and own the client. |
| 4 | AppView routing: `call()` sets `wf_xrpc_client_set_proxy` for the AppView route and clears it afterwards | `session_colibri.c:28–44` | `wf_xrpc_client_set_proxy` exists, but there is no "call through this route" helper | **Move.** Add a Wolfram helper that performs one call through a named service and always clears the proxy. |
| 5 | Colibri lexicon NSIDs | `colibri.h` (`MURMUR_NSID_*`) | Not in Wolfram | **Move.** New Wolfram Colibri module. Names come from `colibri-api/packages/lexicons`. Flag each one as missing from Wolfram. |
| 6 | Colibri response parsing: spaces, channels, categories, messages, host mode | `colibri.c` (`murmur_colibri_parse_*`, `murmur_colibri_apply_categories`) | Not in Wolfram | **Move the parsing**, into the Wolfram Colibri module, typed. Murmur maps the typed result into its fixed-size structs. |
| 7 | Write routing and host-mismatch rules (done: `wolfram/colibri_host.h`, Murmur now calls it) (`polyfill.getStatus`, PDS versus AppView, retry once) | `colibri.c` (`murmur_colibri_send_via_pds`, `murmur_colibri_host_mismatch`, `murmur_colibri_send_body`) and `session_colibri.c` | Not in Wolfram | **Move.** This is protocol behaviour and belongs with the Colibri module. |
| 8 | Canonical space references (`at:space/...`) (done: `wf_colibri_canonical_space`) | Wolfram parses only the canonical form | **Move.** Wolfram should canonicalise on input. |
| 9 | Media signed-link handling: variant rewriting, expiry parsing, blob key (done: `wf_media_url_set_variant`, `wf_media_url_expiry`, `wf_media_url_key`, Wolfram v0.60.0) | `colibri.c`, now thin wrappers (`murmur_colibri_media_*`) | In Wolfram | **Done.** Murmur keeps the rule that links are capabilities: never logged whole, never cached. The query parser is gone from Murmur, and `tools/check-shared-logic.sh` now fails if it returns. |
| 10 | No-bearer HTTPS GET for media, with the TLS RNG hook | `net/http.c` builds a client on a placeholder URL and calls `wf_xrpc_client_new` to do a plain GET | Wolfram has `wf_http_get_limited` for exactly this | **Move.** Replace the placeholder client with `wf_http_get_limited`, and delete `http.c`'s own transport setup. |
| 11 | TID for record keys | `session_colibri.c:313` calls `wf_tid_now` | Already in Wolfram | Already moved. Keep. |
| 12 | Session persistence: AES-256-CTR file encryption, device key, nonces | `cache/session_store.c`, `util/rng.c`, `util/entropy*.c` | Wolfram has a credential path but not this store. The DRBG and seed are Cobalt's. | **Decision needed.** AGENTS.md §8 says to delete the local copy when Wolfram takes one over. These are not protocol code. Ewan should say whether the credential store and DRBG belong in Wolfram. |

Items 1, 8 (partly), 11 need no code change beyond what is listed.

What stays in Murmur, because it is not protocol: the screens and their state, the OAuth "Server / OAuth node" field and its message texts, the worker thread and job handoff, the SD card cache layout, the fixed-size structs, the drawing, the entropy gathering from touch, and the rule that signed links are never logged or cached.

## 3. What a complete Colibri client needs

Colibri's web client has roughly 170 screen files. Grouped by how much they matter:

**Reading (next after the console pass):**
- Older messages. Murmur loads only the first page.
- Threads and replies (`channel.thread`). Murmur shows a flat list.
- Reactions: read, then add and remove (`channel.listReactions`, `bridge.addReaction`, `bridge.removeReaction`).
- Unread state and read cursors (`channel.listUnreadStatus`, `channel.putReadCursors`). Done, except the `channel.read` record in the personal space (#14).
- Profiles (`actor.getProfile`) and Space member lists (`com.atproto.memberspace.*`).
- Discover and join Spaces.

**Writing:**
- Replies; edit and delete your own messages (`bridge.editMessage`, `bridge.deleteMessage`).
- Reactions, as above.
- Uploads, which you asked for. Colibri's client uploads through `com.atproto.repo.uploadBlob` on the PDS or `polyfill.uploadBlob` on the AppView, then creates the message with the blob refs. The file source on Wii U is still undecided.
- Create and edit channels and categories.

**Admin and settings:** 94 admin files and 23 settings files. Scope per area; too large for one plan.

**Out of scope until you decide:** voice, DMs, notifications, search, moderation (AGENTS.md §2). Video and audio playback has no decoder on the console.

## 4. Blockers

1. **OAuth node.** The pairing driver already lives in Wolfram, so the code location is mostly right. What remains in Murmur is item 2 and 3 in the table: Murmur still builds the agent and the node client itself. The open question is whether the node's session carries Colibri's permission sets and whether the node forwards `atproto-proxy`. Until someone has seen OAuth work against Colibri, OAuth stays unverified. This blocks any claim that OAuth works with Colibri, not the move itself.
2. **Cemu network check.** Cemu needs `otp.bin` and `seeprom.bin` to go online. Without them, Murmur waits at the network gate, which is not a Murmur bug. Every networked flow needs a console pass before it counts as working. Only Ewan can run that.
3. **Lexicons missing from Wolfram.** The Colibri module (item 5) must take each NSID from `colibri-api`. Each one missing from Wolfram is flagged in the PR that adds it.
4. **Colibri's repos.** We read them. We do not post to them, per their AI policy.
5. **Upload file source** on Wii U (SD browser, fixed folder, or other). Undecided.
6. **CI on PR #18.** `host-tests` failed one check (`async request handshake`, `tests/test_main.c:904`), which passes locally and on `main`. A rerun passed, so it is a flake, not a regression. The race is still unfixed in the test.

## 5. Plan and order

The Wolfram changes come first, because Murmur consumes them. Each Murmur PR deletes its local copy and tightens `tools/check-shared-logic.sh` in the same PR.

**Step 0: close PR #18.** The rerun passed; merge it once its checks are green. Nothing below depends on it.

**Step 1: Wolfram takes the small transport and routing pieces.**
- Wolfram: a call that runs one XRPC request through a named service and always clears the proxy (item 4).
- Murmur: `session_colibri.c` uses it. Delete `call()`'s proxy handling.
- Wolfram: an agent built from a pairing result (item 2), and a client that takes the node URL (item 3).
- Murmur: `session_auth.c` uses both. Delete the hand-built agent.
- Murmur: `net/http.c` uses `wf_http_get_limited` (item 10).
- These are small and reversible. Do them first.

**Step 2: Wolfram Colibri module.**
- NSIDs (item 5), parsing into typed results (item 6), write routing and host-mismatch rules (item 7), canonical space references (item 8), media URL helpers (item 9).
- Murmur keeps only the mapping into its structs and the rules about links.
- Unit tests move with it. Murmur keeps its tests of the mapping.

**Step 3: Console pass for v0.1.** Sign-in (both routes), Spaces, channels, messages, media, and the send path. This is the acceptance gate, and it has not been done. Items in step 1 and 2 change the networking code, so this pass must come after them.

**Step 4: Reading gaps.** Older messages, threads and replies, reactions (read), unread state, profiles, members. Each one needs the Colibri module to have the matching typed call first.

**Step 5: Writing gaps.** Reply, edit and delete, reactions, then uploads once the file source is decided.

**Step 6: Channels and Spaces.** Discover, join, create and edit channels and categories.

**Step 7: Admin and settings.** Scope each area separately.

**Step 8: Out-of-scope areas**, only if you decide they belong in the client.

Decision for you: item 12 (credential store and DRBG). Everything else in section 2 can start without a decision.

## 6. Verification

Each step states where it ran. Wolfram steps run the Wolfram test suite. Murmur steps run `make test`, `make -C tests mockup` and `tools/check-shared-logic.sh`. Networked behaviour is verified in Cemu only after the Cemu network check (blocker 2), and on hardware only by Ewan.
