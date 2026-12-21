#!/usr/bin/env bash
# Murmur's protocol, OAuth and crypto belong in Wolfram (AGENTS.md §13, "Shared
# logic lives in Wolfram"). This fails when src/ grows its own:
#
#   - HTTP transport (libcurl easy/multi calls). Reading curl's version string
#     for the diagnostics screen is allowed.
#   - The OAuth pairing method names, which only Wolfram's wf_oauth_pair_run
#     may speak.
#   - Hand-rolled XRPC URLs ("/xrpc/").
#   - mbedTLS outside the two files that carry Cobalt's DRBG and its at-rest
#     session encryption, and the entropy provisioning that seeds them.
#   - Query parsing for signed media links (query_param): wolfram/media_url.h
#     does it, and Murmur's copy was removed when it moved.
#
# Usage: tools/check-shared-logic.sh [source dir]   (default: src)
set -u
root="${1:-src}"
fail=0

report() {
  echo "check-shared-logic: $1" >&2
  echo "$2" | sed 's/^/  /' >&2
  fail=1
}

hits=$(grep -rnE 'curl_(easy|multi)_[a-z]+\(' "$root" 2>/dev/null)
[ -n "$hits" ] && report "HTTP transport belongs in Wolfram" "$hits"

hits=$(grep -rnE 'oauth\.(begin|poll)|pairing\.(begin|poll)' "$root" 2>/dev/null)
[ -n "$hits" ] && report "OAuth pairing is wf_oauth_pair_run's" "$hits"

hits=$(grep -rn '/xrpc/' "$root" 2>/dev/null | grep -vE ':[0-9]+: *(/?\*|//)')
[ -n "$hits" ] && report "XRPC URLs are built by Wolfram" "$hits"

hits=$(grep -rnE 'mbedtls_[a-z0-9_]+\(' "$root" 2>/dev/null |
       grep -vE "^$root/(util/rng\.[ch]|cache/session_store\.c|atproto/atproto\.c|util/entropy\.h):")
[ -n "$hits" ] && report "crypto belongs in Wolfram (or the allowed RNG/store files)" "$hits"

hits=$(grep -rnE 'murmur_colibri_(send_via_pds|host_mismatch|parse_host_mode|canonical_space)|MURMUR_HOST_(NATIVE|POLYFILL|MIGRATING|UNKNOWN)' "$root" 2>/dev/null)
[ -n "$hits" ] && report "Colibri write routing and space references are wolfram/colibri_host.h's" "$hits"

hits=$(grep -rnE 'query_param\(' "$root" 2>/dev/null)
[ -n "$hits" ] && report "signed-link query parsing is wolfram/media_url.h's" "$hits"

[ "$fail" = 0 ] && echo "check-shared-logic ... ok"
exit "$fail"
