# Changelog

All notable changes to Murmur. Versions follow [Semantic Versioning](https://semver.org/)
(pre-1.0: minor bumps for features, patch bumps for fixes and polish).
`tools/release.sh` reads the section for a version out of this file to build
the GitHub release notes, so keep the `## [x.y.z] - date` headings exact.

## [Unreleased]

### Added

- The Colibri cache on the SD card now has a size limit: 4 MiB in total. When a save takes it past that, the least recently written cache files are deleted until it fits. Sign-in files and the entropy seed are never touched. ([#51](https://github.com/ewanc26/murmur/issues/51))

- If a QR-code sign-in on the card cannot be read or moved aside, and so blocks a new sign-in, Murmur can erase it for you after asking. ([#64](https://github.com/ewanc26/murmur/pull/64)) The longest sign-out message is no longer cut off, and a refused or failed erase no longer repeats the question instead of signing in. ([#65](https://github.com/ewanc26/murmur/pull/65))
- Each Wii U user now has their own app-password sign-in. The first user to start this version takes over the one saved before. If Murmur cannot tell which user is playing, it says so and does not save a sign-in. If it cannot check who the earlier sign-in belongs to, it leaves it unused and asks for a fresh sign-in; a failed sign-in never removes it, and signing out removes it only for its owner. An earlier sign-in that has been rewritten since it was claimed, its key included, is neither used nor erased. A QR-code sign-in that cannot be read is kept on the card and does not stop a saved app password being used. ([#45](https://github.com/ewanc26/murmur/issues/45), [#62](https://github.com/ewanc26/murmur/pull/62))
- Diagnostics shows memory in use and free, and the log records them at start-up, once a minute and at shutdown, so memory limits can be measured on a console rather than guessed. ([#49](https://github.com/ewanc26/murmur/pull/49))
- The groundwork for signing in by scanning a QR code with your phone: the screen, a typed-code fallback, a session kept in each Wii U user's own folder and revocation on sign-out. **It is not switched on yet.** It needs OAuth support in Wolfram and a relay on croft.click, so this build offers the same ways of signing in as before. ([#45](https://github.com/ewanc26/murmur/issues/45))
- Channels with unread messages have a dot at their right edge, and a count in a chip when messages mention you, as Colibri reports them. A channel is marked read up to the newest message you have actually seen on the TV, not when you open it. If Colibri cannot be asked, the markers stay as they were. ([#14](https://github.com/ewanc26/murmur/issues/14))

### Changed

- Signing in through an OAuth node stops with "Could not set up the OAuth-node client." if its connection cannot be set up. ([#80](https://github.com/ewanc26/murmur/pull/80))

- If Murmur cannot finish setting up its entropy seed on the SD card, it stays offline and says so. ([#75](https://github.com/ewanc26/murmur/pull/75))

- The entropy seed on the SD card is now combined with the console's clock before it is used, and `make bundle` writes a new seed each time it runs. ([#74](https://github.com/ewanc26/murmur/pull/74))

- Fetching the certificate bundle now names any wanted root that is no longer in Mozilla's set, instead of leaving it out silently, and refuses a source holding fewer than 50 certificates. The README says what TLS Murmur uses, and that it has no post-quantum key exchange. ([#66](https://github.com/ewanc26/murmur/pull/66))

- The app password field is now labelled legacy. It still works, and nobody is signed out. ([#45](https://github.com/ewanc26/murmur/issues/45))

### Fixed

- Pressing Y again after a message failed to send no longer risks posting it twice, and a message the server took without answering is now shown as sent. ([#81](https://github.com/ewanc26/murmur/pull/81))
- The log no longer warns that image loaders failed to start when a cache only asked for one, and the memory report shows the total in Cemu as well. ([#79](https://github.com/ewanc26/murmur/pull/79))
- Signing out now says so if the QR-code sign-in's key file could not be erased, instead of reporting a clean card. A key file left as all zeros by an interrupted erase is replaced at the next sign-in, but while a saved session may depend on it, it is kept until you sign out, and a session an earlier build sealed under one still reads. ([#77](https://github.com/ewanc26/murmur/pull/77))

- `make bundle` now refuses a `dist/wiiu/apps/murmur/entropy.bin` that is not 64 bytes and says to delete it. It also puts the `.wuhb` in `dist/` only once a good seed is there. ([#72](https://github.com/ewanc26/murmur/pull/72))

- A failed `openssl rand` during `make bundle` no longer leaves an empty or partial `entropy.bin` that later runs keep. One already left behind is not replaced: `make bundle` now says to delete it (see above); then bundle again and copy the new one over the copy on your SD card. ([#70](https://github.com/ewanc26/murmur/issues/70))

- A failed or refused `make bundle` no longer leaves the earlier `dist/wiiu/apps/murmur.wuhb` in place; it is moved to `build/`. An interrupted certificate fetch no longer leaves temporary files in the top of the repository (any already there can be deleted by hand). ([#69](https://github.com/ewanc26/murmur/pull/69))

- `make bundle` now refuses to package without a usable certificate bundle, instead of producing an app that cannot connect. A plain `make` still builds offline, with a warning. ([#68](https://github.com/ewanc26/murmur/pull/68))

- A refreshed certificate bundle is now repacked into the `.wuhb`, and a killed fetch no longer leaves temporary files where they would be packaged. ([#68](https://github.com/ewanc26/murmur/pull/68))

- `make cacert` no longer deletes the certificate bundle before fetching a new one. A failed or refused fetch now stops with an error and keeps the old bundle. ([#67](https://github.com/ewanc26/murmur/pull/67))

- Building from this machine's own certificate store (`MURMUR_CACERT_SOURCE=system`) works again: the store is kept whole instead of being trimmed to nothing. ([#67](https://github.com/ewanc26/murmur/pull/67))

- A half-erased earlier sign-in is no longer moved into your folder or reported as held. ([#60](https://github.com/ewanc26/murmur/pull/60))

- A saved session that cannot be read is now kept on the card, with its key, instead of being erased or written over. Signing out erases one still in your folder but not kept copies, and says they are there unless it has another warning to give. ([#59](https://github.com/ewanc26/murmur/pull/59))

- A failed sign-in or a sign-out no longer erases the key that an earlier sign-in still waiting on the card needs. ([#58](https://github.com/ewanc26/murmur/pull/58))

- The warning that an older sign-in may come back stays until Murmur can confirm that it will not, even if the SD card cannot be read for a moment. ([#56](https://github.com/ewanc26/murmur/pull/56))

- A send to a PDS that does not serve Spaces writes now retries on the AppView, as Colibri's own client does, instead of failing with "No service configured for com.atproto.space.". ([#36](https://github.com/ewanc26/murmur/issues/36))

## [0.2.1] - 2026-12-04

### Changed

- The first-run seed is derived with SHA-384 rather than SHA-256, which the CNSA 1.0 and 2.0 lists approve. Seeds already on your card are unchanged. ([#22](https://github.com/ewanc26/murmur/issues/22))

## [0.2.0] - 2026-12-04

### Changed

- Murmur has its own mark: the starling murmuration from the screens, on the dusk colours, for the icon, the splash screens and the README. It replaces the Cobalt crystal in blue. ([#26](https://github.com/ewanc26/murmur/pull/26))

- Signing in with the OAuth node builds its session through Wolfram, which applies the certificate bundle and the handshake RNG before the session exists. Nothing you see changes. ([#24](https://github.com/ewanc26/murmur/pull/24))

- Colibri reads and writes that go to the AppView now use Wolfram's routed call, which restores the client's own proxy afterwards. Nothing you see changes. Not yet checked on a console. ([#20](https://github.com/ewanc26/murmur/pull/20))

### Added

- Pictures in messages are shown as Colibri lays them out, and X or a tap opens them full size. Videos, recordings and other files show as a line with their name and size, and link previews and forwarded messages are shown too. Tried in Cemu, not yet on a console. ([#18](https://github.com/ewanc26/murmur/pull/18))

- A Space's channels are shown under its categories, in Colibri's order, with each category's name above its channels. If the categories cannot be fetched, the channels are listed as before. Not yet tried on a console. ([#16](https://github.com/ewanc26/murmur/pull/16))

- Messages one person sends a few minutes apart are shown as one run, with their name once, and a line marks where the day changes (Today, Yesterday, or the date), as in Colibri. ([#8](https://github.com/ewanc26/murmur/pull/8))

### Fixed

- A sign-in error now sits beside the Sign in button instead of running under the button prompts at the bottom of the screen. Found in Cemu. ([#17](https://github.com/ewanc26/murmur/pull/17))

### Changed

- Murmur has a look of its own: a dusk sky with a flock of starlings across the top of every screen, darker cards, and a sunset amber that marks what is selected and the buttons to press. Your own messages in a channel have a pale bar down their left edge. ([#7](https://github.com/ewanc26/murmur/pull/7))

- Home puts Spaces in a large tile with the account you are signed in as, and the other entries beside it, each with an icon. The D-pad moves to the tile that is in that direction. ([#4](https://github.com/ewanc26/murmur/pull/4))
- Spaces each get their initial on a colour of their own, and channels a # (or a people glyph for voice), so a list reads at a glance. ([#4](https://github.com/ewanc26/murmur/pull/4))
- While an OAuth pairing waits, the sign-in screen shows only the link and the code, large enough to read from across the room. ([#4](https://github.com/ewanc26/murmur/pull/4))
- The first-run seed bar is visible before you start, and shows how far you have got. ([#4](https://github.com/ewanc26/murmur/pull/4))
- Diagnostics lists each item with its label in a column of its own, and only the part that is wrong turns red. ([#5](https://github.com/ewanc26/murmur/pull/5))

### Fixed

- An error message no longer covers the newest message in a channel, or the last row of a list. ([#4](https://github.com/ewanc26/murmur/pull/4))
- A long older message at the top of a channel is cut to fit instead of being left out, which had left an empty band above the rest. ([#4](https://github.com/ewanc26/murmur/pull/4))
- Channel badges are a quiet grey with a readable # again, instead of a faint white # on amber that made every channel look half selected, and one Space colour is darker so its initial reads clearly. ([#9](https://github.com/ewanc26/murmur/pull/9))
- An edited message that follows on from the one before no longer has "(edited)" drawn over its text. ([#9](https://github.com/ewanc26/murmur/pull/9))
- The sign-in form fits on both screens, with its button prompts, instead of running off the bottom. ([#4](https://github.com/ewanc26/murmur/pull/4))
- An empty Spaces or channel list no longer offers A to open, since there is nothing to open. ([#5](https://github.com/ewanc26/murmur/pull/5))

## [0.1.0] - 2026-12-03

### Added

- Murmur, a Colibri client for the Wii U, built from Cobalt. Sign in with an app password or a Wolfram OAuth node, list your Spaces and their channels, read a channel's recent messages and send your own from the on-screen keyboard, on the TV and GamePad together or the GamePad alone. Spaces, channels and recent messages are kept on the SD card. Not yet run on a console. ([#1](https://github.com/ewanc26/murmur/pull/1))

[Unreleased]: https://github.com/ewanc26/murmur/compare/v0.2.1...HEAD
[0.2.1]: https://github.com/ewanc26/murmur/compare/v0.2.0...v0.2.1
[0.2.0]: https://github.com/ewanc26/murmur/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/ewanc26/murmur/releases/tag/v0.1.0
