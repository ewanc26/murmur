<p align="center">
  <img src="docs/logo.svg" alt="Murmur" width="420">
</p>

<p align="center">
  <a href="https://github.com/ewanc26/murmur/actions/workflows/ci.yml"><img src="https://github.com/ewanc26/murmur/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="https://github.com/ewanc26/murmur/releases/latest"><img src="https://img.shields.io/github/v/release/ewanc26/murmur?sort=semver" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/ewanc26/murmur?label=licence" alt="AGPL-3.0"></a>
  <a href="https://github.com/sponsors/ewanc26"><img src="https://img.shields.io/github/sponsors/ewanc26?logo=githubsponsors&logoColor=white&label=sponsors" alt="Sponsor"></a>
  <a href="https://liberapay.com/ewanc26/"><img src="https://img.shields.io/badge/Liberapay-A60000?logo=liberapay&logoColor=white" alt="Liberapay"></a>
</p>

# Murmur

A native [Colibri](https://colibri.social) client for the Nintendo Wii U, built
as Aroma homebrew with devkitPro/WUT and SDL2.

**Version 0.2.1**

Colibri is group chat on the AT Protocol: Spaces, each with channels, each
channel a stream of messages. Murmur puts that on a Wii U, with the TV showing
the conversation and the GamePad holding the keyboard.

Murmur is [Cobalt](https://github.com/ewanc26/cobalt)'s sibling. It is built
from Cobalt's code rather than beside it: the same sign-in, entropy seed,
worker thread, keyboard, renderer and two-screen layout, with Bluesky's screens
replaced by Colibri's. All of its AT Protocol work goes through
[Wolfram](https://github.com/ewanc26/wolfram), my C AT Protocol SDK.

## Status

**Pre-release. Not yet run on a console.**

Everything here builds with devkitPPC and passes the host tests. It has not
been run on a Wii U, and it has not talked to Colibri from one. Until it has,
treat every network flow below as written, not as working.

### Implemented

- Sign in with an app password, or through a hosted Wolfram OAuth node (see
  [Authentication](#authentication-and-storage) for the catch)
- The first-run entropy seed, scribbled on the GamePad
- The Spaces you belong to, then each Space's channels
- A channel's recent messages, newest at the bottom, with each author's name,
  handle and how long ago they wrote
- Pictures in a message, as Colibri lays them out, and a full-size viewer;
  a chip for each video, audio or other file; link previews and forwards
- Sending a message, typed on Murmur's own keyboard
- TV + GamePad and Off-TV Play, with the D-pad, either stick and touch
- Spaces, channels and the recent messages of each channel kept on the SD card,
  so a screen shows what it had last time while it fetches
- Diagnostics covering paths, networking, TLS, Wolfram, session state and memory use

### Not in 0.1

Voice channels, direct messages, moderation, notifications, search, reactions,
uploads and themes. Videos and audio show as a chip with their name and size,
because there is nothing to play them with; a GIF shows its first frame.
Voice channels are listed but do not open.

## Requirements

- A Wii U with [Aroma](https://aroma.foryour.cafe/) installed. Murmur does not
  help with that and assumes it is already done.
- A network connection the console can use.
- A Bluesky-compatible account that has joined at least one Colibri Space.

## Installing

Download `murmur-<version>.wuhb` from the
[latest GitHub release](https://github.com/ewanc26/murmur/releases/latest) and
place it at:

```
sd:/wiiu/apps/murmur.wuhb
```

Releases are not signed yet. The `.sha256` file beside a download catches a
damaged file, not a replaced one. See [docs/releasing.md](docs/releasing.md).

Or build it yourself with `make bundle`, which creates:

```
dist/wiiu/
└── apps/
    ├── murmur.wuhb
    └── murmur/
        └── entropy.bin
```

### Entropy seed

The Wii U gives homebrew no usable random number source, and without one every
TLS handshake and every stored session key is guessable. So Murmur needs a seed
file, and will not go online without one.

If it cannot finish setting up from the seed, for example because the card
cannot be written, it says `seed setup failed` and stays offline. Check that
the SD card is writable and start Murmur again.

`make bundle` makes one with `openssl rand`. If you install only the `.wuhb`,
the first time Murmur starts it asks you to scribble on the GamePad until a bar
fills, builds a seed from that, saves it, and asks you to start it again. I
have not measured how much randomness a scribble carries, so `make bundle` is
still the better way.

Either way, the seed belongs to one console. It is never shipped in a release,
never shared between consoles, and Murmur rotates it on every start.

## Who is signed in

Each Wii U user on a console has their own app-password sign-in, in
`sd:/wiiu/apps/murmur/users/<n>/`. `<n>` is a number Murmur picks, not the
console's user ID. The first user to start a version that does this takes over
the sign-in an earlier version saved, so they stay signed in. Start it as the
user that sign-in belongs to. If Murmur cannot tell who is playing, it says so
and neither loads nor saves a sign-in. Going back to an earlier version will
look signed out. The channel cache is still shared, and is only read by the
account that wrote it. None of this protects against someone who reads the SD
card.

### An older sign-in that was not used

Murmur records on the SD card which Wii U user takes over the older files. If it
cannot read or write that record, it does not guess: the older sign-in stays
where it is, nobody is signed in with it, and signing out leaves it alone. The
user who ran into this has to sign in again. Diagnostics shows
`older sign-in held` on the Profile row. The same applies if the
older sign-in cannot be read while Murmur is recording who takes it over, and a
later start does not try again by itself.

#### Getting a held sign-in back

Do this only if you are sure the files are yours. Before changing anything, turn
the console off and copy the whole `sd:/wiiu/apps/murmur/` folder somewhere off
the card.

1. Note `<n>`, the number on the Profile row in Diagnostics, then turn the
   console off. Do not sign out in Murmur first: that can erase the older sign-in
   you are trying to get back.
2. If you have signed in since, delete `session.dat`, `oauth.dat`, `oauth.tmp`
   and `oauth.key` from `sd:/wiiu/apps/murmur/users/<n>/`, where they exist, or
   the newer sign-in wins. Leave `device.key` there.
3. From `sd:/wiiu/apps/murmur/users/`, delete whichever of these exist: the
   `legacy-quarantine` folder, the `<n>/legacy-refused` folder, and
   `legacy-claim`.
4. Start Murmur as the user the sign-in belongs to.

If Murmur then says the saved session could not be read, it picked up a key that
does not match. Do not put the whole copy back: that would reuse an old entropy
seed (`entropy.bin`). Turn the console off and, from your copy, put these into
`sd:/wiiu/apps/murmur/users/<n>/` on the card:

- `session.dat` and any `session.dat.tmp`, from the top of your copy;
- `device.key` from `users/<n>/` in your copy.

Delete any `session.dat.tmp`, `oauth.dat`, `oauth.tmp` or `oauth.key` there that did not come from your copy,
then start Murmur again. If it still cannot be read, do the same with the
`device.key` from the top of your copy.

When no saved session can be read, Murmur does not erase what is there or write
over it, unless you sign out or agree to erase it. It moves it, with its key, into a `kept-<number>` folder inside
`users/<n>/`; a key it has to set aside goes there too. That includes an
unfinished save (`session.dat.tmp`), and on a card that will not rename, the
files are copied there and the originals removed, not written over.

A QR-code sign-in that cannot be read does not stop a saved app password being
used: Murmur says so and leaves the files where they are, in case the card reads
them next time. A new sign-in moves them into a kept folder.

Signing out leaves the kept folders alone and says so while one holds a session,
unless it has another warning to give.
Delete them by hand once you no longer need them. If power is lost while files
are being moved, a key and its session can end up in two different folders, so
keep them all. There is room for eight. When they are full, Murmur will not save
a new sign-in over an unreadable one, and a QR-code one that cannot be moved makes
a new sign-in be refused, though a saved app password still works.

When that happens, press Sign in again and Murmur asks whether to erase your
unreadable QR-code sign-in. Cancel is chosen to begin with. If you agree, it erases only `oauth.dat`,
`oauth.tmp` and `oauth.key` from your own folder, leaves saved app passwords,
kept folders and other users' files alone, and then tries the sign-in again,
which may mean approving it on your phone a second time. The erased sign-in is
not revoked, so check your account settings. If it cannot be erased, or a file
cannot be read so Murmur will not erase it, you are not signed in. Restart once;
if it repeats, turn the console off and delete those three files by hand.

To discard the older sign-in instead of recovering it, delete `session.dat`, `session.dat.tmp` and `device.key`
from `sd:/wiiu/apps/murmur/`.

Removing those marks also brings back an older sign-in that you have since
replaced or signed out of, if it is still on the card. Leave
`legacy-signin-over` where it is.

If signing **in** says a sign-in could not be erased, turn the console off and
delete only `oauth.dat`, `oauth.tmp` and `oauth.key` from your folder, so that
the sign-in you just made is kept.

If signing out says a sign-in could not be erased, turn the console off and
delete `session.dat`, `session.dat.tmp`, `device.key`, `oauth.dat`, `oauth.tmp` and
`oauth.key` from `sd:/wiiu/apps/murmur/users/<n>/`, where `<n>` is the number on the Profile row in
Diagnostics. Delete them from `sd:/wiiu/apps/murmur/` too, unless someone has used
an older version since the upgrade, because those files may then be theirs.

Once the take-over has finished, a sign-in that an earlier version writes, for
example after going back to it, is not moved or wiped by later versions. Delete
those files by hand if you no longer want them.

The claim also records what the older sign-in files and their key held. If one
has been written since, for example by someone using an earlier version before the
take-over finished, Murmur cannot tell whose it is: it neither uses nor wipes
it. If you are sure the files are yours, follow the steps under *Getting a held
sign-in back* above.

## Using

[docs/guide.md](docs/guide.md) walks through every screen. In short: sign in
from the home menu, open **Spaces**, pick a Space, pick a channel, press **A**
to write and **Y** to send. **+** refreshes whatever you are looking at, and
**B** goes back.

## Authentication and storage

Murmur signs in exactly as Cobalt does:

- **App password (legacy).** Type your handle and an app password. This is the
  route I expect to work.
- **OAuth through a Wolfram OAuth node.** Leave the password empty and put the
  node's address in the service field. The console shows a pairing link and a
  code; you finish signing in on a phone or computer. **This may not work for
  Colibri yet:** Colibri's own web client asks for its own permission sets when
  it signs in, and a node session may not carry them or forward Colibri's
  AppView proxy header. I have not been able to check either.

Signing in by scanning a QR code with your phone, straight to your own
authorisation server, is built on Murmur's side but **not switched on**: it
needs OAuth support in Wolfram and a relay on croft.click. See
[docs/oauth.md](docs/oauth.md).

The session is stored encrypted on the SD card, under a key that sits beside
it. That protects against a stray copy of the session file, not against
someone holding the whole card. Signing out wipes the session and Murmur's
Colibri cache. The key stays only if an older sign-in still waiting on the card
may need it, and Murmur then says that something is held. It erases the session
even if it cannot be read or all eight `kept-` folders are full: a sign-out that kept it would not be one. Folders kept earlier
are left alone.

### How Murmur talks to Colibri

Reads go to Colibri's AppView (`did:web:api.colibri.social#colibri_appview`),
proxied through your PDS. Sends follow Colibri's own client: Murmur asks the
AppView whether your account's Spaces are hosted natively or polyfilled, writes
to your PDS or to the AppView accordingly, and retries once on the other one if
the first says it is the wrong host (an answer that says Spaces are not served
counts as the wrong host). Each message's record key is made on the
console, so the retry writes the same message rather than a second one.

## Building

### Requirements

- devkitPro with devkitPPC and the WUT SDK
- the Wii U SDL2 and SDL2_ttf portlibs
- Wii U curl and mbedTLS
- a sibling checkout of [Wolfram](https://github.com/ewanc26/wolfram) at the
  version in `wolfram.ref`
- OpenSSL for generating the per-installation entropy seed

### Building Wolfram and Murmur

```sh
git clone https://github.com/ewanc26/wolfram ../wolfram

cd ../wolfram
cmake -S . -B build-wiiu \
  -DCMAKE_TOOLCHAIN_FILE=$PWD/.devdeps/wiiu.cmake \
  -DWOLFRAM_BUILD_WIIU=ON \
  -DWOLFRAM_BUILD_TESTS=OFF \
  -DWOLFRAM_BUILD_EXAMPLES=OFF
cmake --build build-wiiu -j8 --target wolfram

cd ../murmur
make
```

Murmur looks for Wolfram at `../wolfram/build-wiiu`. Set `WOLFRAM_ROOT` and
`WOLFRAM_BUILD` (as an absolute path) to point it elsewhere. A build without
Wolfram boots but cannot sign in, and `make bundle` refuses to make one.

### Build targets

| Command | Purpose |
|---|---|
| `make` | Build the Wii U application |
| `make bundle` | Build the application and write a new entropy seed; refuses without a usable trust store, or with a damaged seed |
| `make test` | Run the host-side test suite |
| `make cacert` | Refresh the bundled TLS trust store |
| `make clean` | Remove generated build and test output |

## TLS trust store

The Wii U curl port has no certificate store, so the build fetches Mozilla's
CA bundle into `romfs/cacert.pem`. It is not committed, because a stale copy
would fail on the console months later looking like a network fault.
`make cacert` refreshes it. If the download fails or what arrives is refused, it
fails and the bundle you had is left as it was.

By default the build keeps only the roots listed in
[`tools/fetch_cacert.sh`](tools/fetch_cacert.sh), because parsing the whole set
on every connection is slow on a Wii U. A listed root that Mozilla has dropped
is left out, and the script names it when it fetches the set.

`MURMUR_CACERT_SOURCE=system` copies this machine's store instead of downloading,
and keeps all of it, which is slower to parse. Later builds reuse that bundle,
so before building anything to share, run `make clean && make cacert && make`
without that variable set.

For a server whose certificates come from somewhere else, keep Mozilla's whole
set. A bundle already fetched is reused, so fetch it again and then rebuild:

```sh
make clean && MURMUR_CACERT_FULL=1 make cacert && make
```

HTTPS goes over TLS 1.2, using devkitPro's curl and mbedTLS (2.28.8 when last
checked, 25 December 2026). That mbedTLS build has P-384, SHA-384 and RSA
enabled, so it has what certificate authorities moving off P-256 need.

**Known limit:** it has no TLS 1.3 and no post-quantum (ML-KEM) key exchange, so
neither does Murmur. A server that required either could not be reached.

## Testing

```sh
make test
```

This runs a compile sweep of every source file with and without Wolfram, a
link check against a host build of Wolfram, and unit tests: Colibri's response
parsing, message bodies and write routing, space-reference canonicalisation,
the SD card cache, the credential store, the keyboard, list navigation, the
entropy gathering and the request handshake.

`make -C tests mockup` draws every screen from invented data on a PC, and
`python3 tools/make-mockups.py` writes the pictures the [guide](docs/guide.md)
uses. They show what the drawing code does, not what a console does.

None of that is a substitute for the console. Murmur is not finished until it
runs on one.

## Repository layout

```
src/
├── main.c        entry point and frame loop
├── app/          screens and application state
├── ui/           rendering, theme, lists and on-screen keyboard
├── input/        VPAD and controller input
├── net/          Wii U network status
├── atproto/      Wolfram-backed session and Colibri calls
├── cache/        credential storage and the Colibri cache
└── util/         logging, paths, entropy and time handling
tools/             asset generation, checks and trust-store fetching
tests/             host checks and unit tests
romfs/             bundled application data and fonts
```

[AGENTS.md](AGENTS.md) holds the architectural notes and platform constraints.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) before making changes.

## Licence

Murmur is licensed under the GNU Affero General Public License v3.0. See
[LICENSE](LICENSE).

Bundled fonts have their own licences; see [romfs/FONTS.md](romfs/FONTS.md).

Copyright (C) 2026 Ewan Croft (ewanc26).
