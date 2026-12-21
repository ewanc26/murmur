#!/usr/bin/env bash
# Prove tools/check-shared-logic.sh can fail: one deliberate violation per rule,
# each in a scratch tree of its own, and a clean tree that must pass.
set -u
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
status=0

expect() {  # expect <pass|fail> <name> <file> <content>
  local dir="$tmp/$2"
  mkdir -p "$dir/$(dirname "$3")"
  printf '%s\n' "$4" >"$dir/$3"
  if "$here/check-shared-logic.sh" "$dir" >/dev/null 2>&1; then got=pass; else got=fail; fi
  if [ "$got" != "$1" ]; then
    echo "selftest: $2 should $1, did $got" >&2
    status=1
  fi
}

expect pass clean       app/x.c   'const char *v = curl_version_info(CURLVERSION_NOW)->version;'
expect fail transport   net/x.c   'curl_easy_perform(h);'
expect fail pairing     app/x.c   'const char *m = "oauth.begin";'
expect fail xrpc        net/x.c   'snprintf(u, n, "%s/xrpc/%s", host, nsid);'
expect fail crypto      app/x.c   'mbedtls_sha256(in, n, out, 0);'
expect pass crypto_ok   util/rng.c 'mbedtls_ctr_drbg_seed(&d, f, NULL, s, n);'
expect fail colibri_routing app/x.c   'if (murmur_colibri_send_via_pds(mode)) return;'
expect fail media_query app/x.c   'const char *c = query_param(url, "cid", &n);'

[ "$status" = 0 ] && echo "check-shared-logic selftest ... ok"
exit "$status"
