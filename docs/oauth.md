# Console OAuth: design, relay and client metadata

Status: design, 23 December 2026. **The relay, the callback page and the client metadata are not built or deployed.** Nothing here has run against an authorisation server or on a console. The issue is [#45](https://github.com/ewanc26/murmur/issues/45).

This page covers Murmur's sign-in and the parts Murmur shares with Cobalt and Indigo: the hosted client metadata, the callback page and the relay. The protocol itself (discovery, PKCE, PAR, DPoP, token exchange, refresh and revocation) belongs in Wolfram.

## The flow

AT Protocol OAuth is authorisation code and refresh token only, with PKCE, PAR and DPoP required, and no device grant ([spec](https://atproto.com/specs/oauth)). The console has no usable browser, so the person approves on a phone.

1. The person types their handle. Murmur takes a handle, never a DID, a PDS address or an email.
2. The console resolves handle to DID to PDS to authorisation server (`did:plc` and `did:web`).
3. The console makes the PKCE verifier, `state` and ES256 DPoP key. None of them leaves the console except as the protocol requires (the challenge, `state` and public key).
4. The console sends the pushed authorisation request itself.
5. The console shows the authorisation URL as a QR code on the TV and GamePad, with the URL in text under it, and a match code.
6. The person approves on the phone. The authorisation server redirects to the callback page.
7. The page hands `code` and `iss` to the relay, or shows them as one string to type.
8. The console checks `state` and `iss`, exchanges the code, and checks `sub` against the account it started with.

The console only ever holds tokens it exchanged itself. The relay sees a code that cannot be exchanged without the PKCE verifier and the DPoP key.

## Client metadata

One document per client, served over HTTPS from croft.click as static JSON. Each is a public client: there is no client secret or key, because a homebrew binary cannot keep one.

Murmur's, at `https://croft.click/oauth/murmur/client-metadata.json`:

```json
{
  "client_id": "https://croft.click/oauth/murmur/client-metadata.json",
  "client_name": "Murmur for Wii U",
  "client_uri": "https://croft.click",
  "application_type": "native",
  "grant_types": ["authorization_code", "refresh_token"],
  "response_types": ["code"],
  "redirect_uris": ["https://croft.click/oauth/murmur/callback"],
  "token_endpoint_auth_method": "none",
  "dpop_bound_access_tokens": true,
  "scope": "atproto rpc:social.colibri.beta.actor.listCommunities?aud=did:web:api.colibri.social%23colibri_appview rpc:social.colibri.beta.community.listChannels?aud=did:web:api.colibri.social%23colibri_appview rpc:social.colibri.beta.community.listCategories?aud=did:web:api.colibri.social%23colibri_appview rpc:social.colibri.beta.channel.listMessages?aud=did:web:api.colibri.social%23colibri_appview rpc:social.colibri.beta.channel.listUnreadStatus?aud=did:web:api.colibri.social%23colibri_appview rpc:social.colibri.beta.channel.putReadCursors?aud=did:web:api.colibri.social%23colibri_appview rpc:social.colibri.beta.polyfill.getStatus?aud=did:web:api.colibri.social%23colibri_appview rpc:social.colibri.beta.polyfill.applyWrites?aud=did:web:api.colibri.social%23colibri_appview space:social.colibri.beta.channel.text?authority=*&collection=social.colibri.beta.message&action=create"
}
```

- `application_type` is `native`. An HTTPS redirect for a native client must have the same origin as `client_id`, which this has.
- `%23` is written literally in the scope string. Form encoding escapes the `%` again on the wire (`%2523`), and a test of the real request must show that the server reads back `%23`.
- Cobalt and Indigo publish their own documents under `/oauth/cobalt/` and `/oauth/indigo/`, with their own scope lists. Neither ever asks for `transition:generic`.

The specification limits sessions and refresh tokens of untrusted public clients to two weeks. **Expect to approve the console again at least that often.**

## Callback page

`https://croft.click/oauth/<client>/callback`, a static page with no third-party scripts, analytics or fonts, `Referrer-Policy: no-referrer` and `Cache-Control: no-store`.

- The console asks for `response_mode=fragment` when the server's `response_modes_supported` lists it, so the code never reaches a web server log. The page accepts a query string too, for servers that only do that. Request logging must drop query strings on this path.
- The page reads the parameters, then removes them from the address bar (`history.replaceState`) before doing anything else.
- It shows the **match code** and asks whether the console shows the same one. Nothing is sent until the person chooses:
  - **Send to my console**: deposits at the relay.
  - **Type it myself**: sends nothing and shows the manual string.
  - **Cancel**: sends nothing.
- After sending, the page still offers the manual string, in case the console never receives the reply.
- An `error` redirect (such as `access_denied`) is deposited the same way, with `error_description` when there is one, so the console stops waiting.

### Match code

The first four bytes of SHA-384(`"console-match\n" + state`), in upper-case hex, shown as `XXXX-XXXX`.

It is there because a QR code can be sent to anyone. A person who starts a sign-in on their own console and passes the link to someone else receives that person's session if they approve. PKCE does not stop this, because the attacker holds the verifier. The match code gives the person approving a reason to stop when they have no console in front of them. It does not prove anything: an attacker can tell their target the code too. This risk is the same as in the device grant and cannot be designed out here.

### Manual string

`<code>.<check>`, where `check` is the first four bytes of SHA-384(`"console-manual\n" + code + "\n" + state + "\n" + iss`) in lower-case hex.

The console knows the `state` it made and the issuer it discovered. It splits at the last `.`, recomputes the check, and then has a verified `state` and `iss` without the person typing either. A mistyped code fails the check before anything is sent to the token endpoint. Spaces are ignored.

Test vectors, for every client:

| Field | Value |
|---|---|
| `state` | `c29tZS1yYW5kb20tc3RhdGUtdmFsdWUtZm9yLXRlc3Rz` |
| `code` | `cod-0123456789abcdef` |
| `iss` | `https://pds.example.com` |
| match code | `D21F-0EDF` |
| manual string | `cod-0123456789abcdef.47943552` |

## Relay

Two XRPC procedures on `https://croft.click`, so a console calls them with the same transport as everything else. They are croft.click's own names and need lexicons there.

`state` is the session identifier. It is at least 128 random bits, made on the console. The specification forbids putting data in it, and there is none.

### `click.croft.oauth.putCallback`

Called by the callback page. Body: `{"state", "iss", "code"}`, or `{"state", "iss", "error"}` with an optional `error_description`.

- The first deposit for a `state` wins. A second one, before or after the console has read the first, fails with `AlreadyDeposited` until the entry expires.
- Refuse a request whose `Content-Type` is not `application/json`, or whose `Origin` is not `https://croft.click`. Send no CORS headers. This stops other web pages; it does not authenticate anyone.

### `click.croft.oauth.takeCallback`

Called by the console. Body: `{"state"}`. Answers one of:

- `{"status": "pending"}`: nothing to give. Unknown and expired look the same.
- `{"status": "consumed"}`: the entry has been read. The console asking again means its first reply was lost, so it says so and offers the typed code.
- `{"status": "complete", "iss", "code"}` or `{"status": "complete", "iss", "error"}` (and `error_description` if it was deposited): the entry is deleted in the same atomic operation that reads it.

The console polls every 3 seconds, doubles the wait after a `429` up to 30 seconds, and gives up after 5 minutes or when the authorisation request expires, whichever is sooner.

### Storage and limits

- Storage must offer an atomic put-if-absent and an atomic read-and-delete with expiry (for example Redis `SET NX EX` and `GETDEL`, or a Durable Object). Memory in a serverless function and eventually consistent key-value stores do not qualify.
- Key entries by SHA-384(`state`). Entries live 5 minutes. After a read, keep an empty marker until then, so the `state` cannot be used twice.
- Sizes: `state` 16 to 128 characters, `code` up to 512, `iss` up to 255 and `https` only, `error` up to 64, `error_description` up to 512, body up to 2 KiB.
- Limits: 10 deposits a minute for each IP address; 40 reads a minute for each IP address and for each `state`; 10,000 live entries in total, after which deposits are refused. Answer `429` with `Retry-After`.
- `error_description` is text from outside. A console may pass it to its OAuth library but does not show it as it arrives.
- **Never log** request or response bodies, `state`, `code` or query strings, and do not send them to error reporting.

The relay is not trusted with anything but availability. It can drop or delay a sign-in. A false `code` or `iss` fails at the console.

## On the console

### Storage

One file for each Wii U user account, encrypted as the app-password session is, and separate from it. It holds the issuer, the DID and handle, the PDS, the granted scope, both tokens and the DPoP private key. The key beside the file protects against a stray copy only, as AGENTS.md says of the existing store.

- Refresh tokens are single use. A new one is written to the card, completely, before it is used for anything else. A write interrupted at any point leaves either the old file or the new one readable at the next start.
- Only the server refusing the grant (`invalid_grant`) clears a session. A network or server error does not. In [wolfram#411](https://github.com/ewanc26/wolfram/pull/411) (unmerged) that is `WF_ERR_AUTH` from any request.

### Sign-out

Ask the authorisation server to revoke, then delete the local file, whatever the answer. The specification does not require a revocation endpoint. If there is none, or the request fails, Murmur says so, and the person can remove the session in their account's settings.

### App passwords

App-password sign-in stays, marked **legacy**. Nobody is signed out by this change. The OAuth node route is unchanged.

The app-password session is one for the whole console. Signing in with OAuth removes it only when it is the same account, and signing out of OAuth leaves another account's alone. So when an OAuth grant expires, a later start can resume that other account. Murmur says who is signed in.

## Scopes

Murmur asks for one permission for each call it makes. Colibri's permission sets ([`colibri-social/api`](https://github.com/colibri-social/api), `packages/lexicons`, read at `bbe8685`) grant more than Murmur does, so none is requested with `include:`. [Clyde #103](https://github.com/ewanc26/clyde/issues/103) reached the same rule, so the bot and the client describe permissions the same way.

`aud` below is `did:web:api.colibri.social%23colibri_appview`.

| Call Murmur makes | Scope requested | In Colibri's set | Without it |
|---|---|---|---|
| any | `atproto` | none | sign-in fails |
| `actor.listCommunities` | `rpc:social.colibri.beta.actor.listCommunities?aud=…` | `permissionAccount` | sign-in fails |
| `community.listChannels` | `rpc:social.colibri.beta.community.listChannels?aud=…` | `permissionMessaging` | sign-in fails |
| `channel.listMessages` | `rpc:social.colibri.beta.channel.listMessages?aud=…` | `permissionMessaging` | sign-in fails |
| `community.listCategories` | `rpc:social.colibri.beta.community.listCategories?aud=…` | `permissionMessaging` | flat channel list |
| `channel.listUnreadStatus` | `rpc:social.colibri.beta.channel.listUnreadStatus?aud=…` | `permissionMessaging` | no New marks |
| `channel.putReadCursors` | `rpc:social.colibri.beta.channel.putReadCursors?aud=…` | `permissionMessaging` | nothing is marked read |
| `polyfill.getStatus` | `rpc:social.colibri.beta.polyfill.getStatus?aud=…` | `permissionAccount` | sends go to the PDS |
| `polyfill.applyWrites` | `rpc:social.colibri.beta.polyfill.applyWrites?aud=…` | `permissionAccount` | cannot send on a polyfilled account |
| `com.atproto.space.createRecord` | `space:social.colibri.beta.channel.text?authority=*&collection=social.colibri.beta.message&action=create` | `permissionMessaging` (also update, delete, reactions, threads and voice) | cannot send on a native account |

- `permissionAccount` also grants account deletion, which is why its three methods are requested one at a time.
- **Blob access is not requested.** Murmur uploads nothing, and reads media through signed links with no token. When uploads arrive, `blob:` is requested separately.
- Reading unread state and marking read changes no rule: a cursor is still written only for what was seen on the TV.
- The token response must carry `scope` containing `atproto`, or sign-in fails. The person may grant less than was asked. Compare by meaning, not by string: positional and `lxm=` forms are the same, parameter order does not matter, and `%23` is compared decoded.

## Not yet known

- How Wolfram's console sign-in ends up. [wolfram#411](https://github.com/ewanc26/wolfram/pull/411) is not merged or released. As it stands, a `wf_agent` runs on an OAuth session through `wf_agent_set_oauth`, without logout or session-data calls, and the `wf_auth_client` behind it must outlive the agent, on one thread.
- Whether Colibri's AppView accepts these `rpc:` scopes, and whether reading messages through it needs any `space:` permission as well. Neither has been tried with a granted token.
- How a server without Spaces support treats a `space:` scope. If it refuses the whole request, sign-in fails for those accounts, and Murmur will have to ask without it.
- Where the relay runs. croft.click has no store that meets the needs above.
- A short link to type instead of scanning. The authorisation URL is around 200 characters. A link shortener would have to be designed so that it cannot redirect to an arbitrary site.
- Console clocks. DPoP proofs carry the time; Wolfram corrects it from the server's `Date` header.
- The Wii U has no random number source of its own. Every key and `state` here comes from the seeded generator described in AGENTS.md, and nothing works without the seed.
- Proposing the device grant (RFC 8628) to AT Protocol, which would replace the callback page and relay.
