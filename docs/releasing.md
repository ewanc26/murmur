# Releasing and signing

How I cut a Murmur release and sign it ([#23](https://github.com/ewanc26/murmur/issues/23)).

**No release is signed yet.** There is no release key and no public key in this repository. The `.sha256` file beside a download only shows that it matches the file on the release page, not who published it. The signing commands below have not been run: do the [dry run](#before-the-first-signed-release) first.

## Who holds the key

I do, and nobody else. The private key never goes to CI, a repository secret, a coding agent, or this working tree. No agent generates it, reads it, asks for it or runs a command that uses it. Signing happens by hand, in my own terminal, outside any agent session.

## Algorithm and tool

I plan to use **ML-DSA-87** (FIPS 204). #23 also names LMS, but LMS is stateful: reusing a one-time key, for instance after restoring a backup, breaks it. That is a poor fit for a key kept and backed up by hand. Confirm this choice before generating the key.

It needs OpenSSL 3.5 or later. The `openssl` that ships with macOS is LibreSSL, so name the Homebrew one:

```sh
OPENSSL="$(brew --prefix openssl@3.5)/bin/openssl"
"$OPENSSL" version
"$OPENSSL" list -signature-algorithms | grep ML-DSA-87
```

## Before the first signed release

Dry run the signing commands with a throwaway key on a dummy file. Run this block by itself: it uses a temporary directory, and no release script, `gh` or commit.

```sh
OPENSSL="$(brew --prefix openssl@3.5)/bin/openssl"
(
  set -e
  cd "$(mktemp -d)"
  umask 077
  "$OPENSSL" genpkey -algorithm ML-DSA-87 -aes-256-cbc -out throwaway.pem
  "$OPENSSL" pkey -in throwaway.pem -pubout -out throwaway.pub.pem
  echo test > file
  "$OPENSSL" pkeyutl -sign -rawin -inkey throwaway.pem -in file -out file.sig
  "$OPENSSL" pkeyutl -verify -rawin -pubin -inkey throwaway.pub.pem -in file -sigfile file.sig
  echo changed >> file
  if "$OPENSSL" pkeyutl -verify -rawin -pubin -inkey throwaway.pub.pem -in file -sigfile file.sig; then
    echo "DRY RUN FAILED: a changed file verified"
  else
    echo "dry run passed"
  fi
  rm throwaway.pem
)
```

- [ ] It ends with `dry run passed`, after one successful and one failed verification.

## Create the key, once

Keep the key on encrypted storage outside any repository, and not in a folder that syncs. `genpkey` asks for a passphrase, and the last command prints the public key's fingerprint.

```sh
umask 077
KEY=/Volumes/<encrypted-drive>/murmur-release-key.pem
"$OPENSSL" genpkey -algorithm ML-DSA-87 -aes-256-cbc -out "$KEY"
"$OPENSSL" pkey -in "$KEY" -pubout -out release-key.pub.pem
"$OPENSSL" pkey -pubin -in release-key.pub.pem -outform DER | "$OPENSSL" dgst -sha384
```

- [ ] Make two offline copies of the encrypted key, and keep the passphrase apart from them.
- [ ] Check that one copy restores: derive the public key from it and compare the fingerprint.
- [ ] Commit the **public** key as `docs/release-key.pub.pem`.
- [ ] Publish the fingerprint somewhere that is not GitHub, such as my website, so that someone who does not trust the release page can compare it.

## Sign and publish

`tools/publish.sh` tags, builds and publishes in one step, so the signature is added straight afterwards. Until it is, the release is unsigned.

1. From a clean, up-to-date `main`, run `tools/release.sh <major|minor|patch>`. It runs the tests and opens the release PR.
2. When its checks are green, rebase-merge it. Wait for CI on the merged commit on `main` to pass too, then on `main` run `tools/publish.sh <x.y.z>`. It fetches the trust store before tagging; if that fails, nothing has been pushed and you can run it again.
3. Check that what was uploaded is what was built, then sign it. The `&&` stops at the first failure, before anything is uploaded.

```sh
OPENSSL="$(brew --prefix openssl@3.5)/bin/openssl"
KEY=/Volumes/<encrypted-drive>/murmur-release-key.pem
V=<x.y.z>
FILE=murmur-$V.wuhb
CHECK=$(mktemp -d)
gh release download "v$V" --repo ewanc26/murmur --dir "$CHECK" --pattern "$FILE" &&
cmp "dist/$FILE" "$CHECK/$FILE" &&
"$OPENSSL" pkeyutl -sign -rawin -inkey "$KEY" -in "dist/$FILE" -out "dist/$FILE.sig" &&
"$OPENSSL" pkeyutl -verify -rawin -pubin -inkey docs/release-key.pub.pem \
  -in "dist/$FILE" -sigfile "dist/$FILE.sig" &&
gh release upload "v$V" "dist/$FILE.sig" --repo ewanc26/murmur
```

4. Verify what a user would get, from a fresh download:

```sh
FRESH=$(mktemp -d)
gh release download "v$V" --repo ewanc26/murmur --dir "$FRESH" --pattern "$FILE*"
"$OPENSSL" pkeyutl -verify -rawin -pubin -inkey docs/release-key.pub.pem \
  -in "$FRESH/$FILE" -sigfile "$FRESH/$FILE.sig"
```

It must print `Signature Verified Successfully`.

If `publish.sh` fails after pushing the tag but before creating the release, running it again stops at the existing tag. Fix the cause, delete that unreleased tag (`git tag -d v<x.y.z>` and `git push origin :refs/tags/v<x.y.z>`), and run it again. Never do this to a tag that has a release.

- [ ] After the first signed release, add these verification steps and the fingerprint to the README.

## If the key is lost or exposed

**Lost:** make a new key. `docs/release-key.pub.pem` is always the current public key, so rename the old one to `docs/release-key-<date retired>.pub.pem`, commit the new one under the usual name, and say in the release notes and wherever the fingerprint is published that it changed. Old signatures still verify with the old key.

**Exposed:** say so publicly first, outside GitHub as well, with the date from which the old key cannot be trusted. Then make a new key, check each published `.wuhb` against my own copy, and re-sign those that match. Keep the old public key, renamed to `docs/release-key-<date>-revoked.pub.pem`.

## The Homebrew App Store

Do not expect the signature to protect installs made through the store. A search of the sources of its package library, [libget](https://github.com/fortheusers/libget), on 22 December 2026 found no checksum or signature check of downloads. I have not confirmed this with its maintainers.

## Still to do on #23

- Confirm ML-DSA-87.
- Move the published checksum from SHA-256 to SHA-384 in `tools/publish.sh`.
- Create the key, publish the public key and sign the first release.
- Add verification steps to the README.
