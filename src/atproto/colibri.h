#pragma once

/*
 * Colibri's AppView, flattened for drawing.
 *
 * Colibri (colibri.social) is group chat on AT Protocol Spaces. A Colibri
 * Space -- a "community" on the wire -- holds channels, and each channel is an
 * ATproto space of its own whose messages live in their authors' repos. Murmur
 * reads all of that through Colibri's AppView, which already aggregates the
 * members' repos and checks who may read what, rather than syncing each
 * member's space repo itself: Wolfram's Spaces credential and signing code is
 * hosted-only (WOLFRAM_BUILD_SPACES is refused on console builds), so a Wii U
 * cannot present a space credential to a repo host today. See AGENTS.md §13.
 *
 * Nothing here is invented. Every NSID and field comes from Colibri's
 * published lexicons, `social.colibri.beta.*` in colibri-social/api
 * (packages/lexicons). Wolfram does not vendor those lexicons yet, so they are
 * named here as strings and the calls go through Wolfram's generic XRPC
 * client. When Wolfram grows typed wrappers, this file loses its parsers.
 *
 * Like Cobalt's feed.c, a fetch is flattened once into fixed-size structs
 * with everything pre-formatted, so drawing touches only char arrays and a
 * hostile AppView cannot make the client allocate per frame.
 *
 * Pure: cJSON and wolfram/time.h only, so the host tests cover all of it.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <wolfram/colibri_host.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The hosted AppView's service reference. Requests go to the user's own PDS
 * with `atproto-proxy` set to this, and the PDS mints the service-auth token
 * (Colibri docs, "AppView Specification", Service identity). */
#define MURMUR_COLIBRI_APPVIEW "did:web:api.colibri.social#colibri_appview"

#define MURMUR_NSID_LIST_COMMUNITIES "social.colibri.beta.actor.listCommunities"
#define MURMUR_NSID_LIST_CHANNELS    "social.colibri.beta.community.listChannels"
/* Not in Wolfram (no social.colibri.* lexicon is). From colibri-social/api,
 * packages/lexicons/lexicons/social/colibri/beta/community/listCategories.json. */
#define MURMUR_NSID_LIST_CATEGORIES  "social.colibri.beta.community.listCategories"
/* Not in Wolfram as a call (its parser is wf_colibri_parse_unread_statuses).
 * From colibri-social/api, packages/lexicons/lexicons/social/colibri/beta/channel/listUnreadStatus.json. */
#define MURMUR_NSID_LIST_UNREAD      "social.colibri.beta.channel.listUnreadStatus"
/* Wolfram generates this NSID's types but has no call for it. From
 * colibri-social/api, packages/lexicons/lexicons/social/colibri/beta/channel/putReadCursors.json. */
#define MURMUR_NSID_PUT_READ_CURSORS "social.colibri.beta.channel.putReadCursors"
#define MURMUR_NSID_LIST_MESSAGES    "social.colibri.beta.channel.listMessages"
#define MURMUR_NSID_POLYFILL_STATUS  "social.colibri.beta.polyfill.getStatus"
#define MURMUR_NSID_POLYFILL_WRITES  "social.colibri.beta.polyfill.applyWrites"
#define MURMUR_NSID_MESSAGE          "social.colibri.beta.message"
#define MURMUR_NSID_CHANNEL_TEXT     "social.colibri.beta.channel.text"
/* The PDS's own write into a space repo, for a member whose PDS hosts it. */
#define MURMUR_NSID_SPACE_CREATE     "com.atproto.space.createRecord"

#define MURMUR_ACTOR_DID_MAX        192
#define MURMUR_ACTOR_HANDLE_MAX     256
#define MURMUR_NAME_MAX       128
/* A space-ref is at:space/<authority>/<type>/<skey>; the type alone can be a
 * long NSID, so leave room. */
#define MURMUR_SPACE_REF_MAX  384
#define MURMUR_URI_MAX        512
#define MURMUR_RKEY_MAX       64
#define MURMUR_CURSOR_MAX     256
#define MURMUR_AGE_MAX        24
#define MURMUR_STAMP_MAX      40
/* social.colibri.beta.message caps `text` at 2048; the terminator is ours. */
#define MURMUR_MESSAGE_TEXT_MAX 2049

/* Fixed windows. A longer list is cut, not grown; see AGENTS.md §13. */
#define MURMUR_SPACES_MAX     48
#define MURMUR_CHANNELS_MAX   64
#define MURMUR_MESSAGES_MAX   60

/* --- Spaces (communityView) --- */

typedef struct {
   char did[MURMUR_ACTOR_DID_MAX];
   char handle[MURMUR_ACTOR_HANDLE_MAX];
   char name[MURMUR_NAME_MAX];
   /* The AppView that manages this Space. When it is not Colibri's own, the
    * user's AppView forwards for it (Colibri docs, Federation), so Murmur
    * still talks to one AppView; it only shows the fact. */
   char managing_app[MURMUR_ACTOR_DID_MAX];
   /* Listed in `unavailable`: its AppView did not answer. Kept in the list
    * and shown as unreachable, as the lexicon asks. */
   bool unavailable;
} murmur_space;

typedef struct {
   murmur_space items[MURMUR_SPACES_MAX];
   int count;
} murmur_space_list;

/* --- Channels (channelView) --- */

typedef struct {
   char space[MURMUR_SPACE_REF_MAX];   /* the channel's identity */
   char name[MURMUR_NAME_MAX];
   char topic[MURMUR_NAME_MAX];
   /* The category the channel is drawn under, by name; empty for none. The
    * record key is what channelView.category carries, kept to place it. */
   char category[MURMUR_NAME_MAX];
   char category_rkey[MURMUR_RKEY_MAX];
   /* A text channel. Voice channels are listed but cannot be opened. */
   bool text;
   /* From listUnreadStatus, applied after the list is parsed. Cached as last
    * known; the next fetch replaces them. */
   bool unread;
   int mentions;
} murmur_channel;

typedef struct {
   char community[MURMUR_ACTOR_DID_MAX];     /* whose channels these are */
   murmur_channel items[MURMUR_CHANNELS_MAX];
   int count;
} murmur_channel_list;

/* --- Media (attachmentView, linkEmbed, forwardView) ---
 *
 * Shapes from Colibri's lexicons (social.colibri.beta.channel.defs and
 * embed.defs in colibri-social/api) and sorted as the client's
 * splitAttachments does (packages/app/src/data/adapters/attachments.ts).
 *
 * Every url here is a link the AppView signed for this viewer (viewer, exp and
 * sig in its query, good for about an hour), which is why an image can be
 * fetched without the session's bearer token. They are capabilities: never
 * written to the SD card cache and never logged whole.
 */

/* A signed blob link: AppView origin, did, cid, a URL-encoded space, viewer,
 * exp and sig. About 600 bytes in practice. */
#define MURMUR_MEDIA_URL_MAX   1024
/* "<did> <cid>": what an attachment is, whatever link it was served under.
 * Colibri re-signs in 15-minute buckets, so the url changes and this does not. */
#define MURMUR_MEDIA_KEY_MAX   (MURMUR_ACTOR_DID_MAX + 128)
#define MURMUR_MEDIA_NAME_MAX  128
#define MURMUR_MEDIA_MIME_MAX  64
#define MURMUR_MEDIA_ALT_MAX   512
/* Attachments kept per message. Colibri's grid shows up to ten; a television
 * card shows four and "+N" for the rest (attachment_total). */
#define MURMUR_ATTACHMENTS_MAX 4
#define MURMUR_EMBED_TEXT_MAX  256
#define MURMUR_FORWARD_TEXT_MAX 1024

typedef enum {
   MURMUR_MEDIA_IMAGE = 0,
   MURMUR_MEDIA_GIF,   /* drawn still, first frame, with a GIF pill */
   MURMUR_MEDIA_VIDEO, /* no decoder: a chip */
   MURMUR_MEDIA_AUDIO, /* a chip */
   MURMUR_MEDIA_FILE,  /* a chip */
} murmur_media_kind;

typedef struct {
   murmur_media_kind kind;
   char url[MURMUR_MEDIA_URL_MAX];     /* full size; empty once loaded from the cache */
   char preview[MURMUR_MEDIA_URL_MAX]; /* inline rendition; empty when there is none */
   char key[MURMUR_MEDIA_KEY_MAX];     /* "<did> <cid>"; empty when the url had neither */
   char name[MURMUR_MEDIA_NAME_MAX];
   char mime[MURMUR_MEDIA_MIME_MAX];
   int64_t size;                       /* bytes, 0 when not given */
   int width, height;                  /* intrinsic, 0 when not given */
   bool spoiler;
   char alt[MURMUR_MEDIA_ALT_MAX];
} murmur_attachment;

typedef struct {
   char uri[MURMUR_URI_MAX];
   char title[MURMUR_EMBED_TEXT_MAX];
   char site[MURMUR_NAME_MAX];        /* siteName, else the host */
   char description[MURMUR_EMBED_TEXT_MAX];
   char image[MURMUR_MEDIA_URL_MAX];  /* signed proxy link; empty when none */
   int image_width, image_height;
} murmur_link_embed;

/* What a media item is, from its MIME type, as the client's mediaKindOf and
 * splitAttachments decide it. */
murmur_media_kind murmur_colibri_media_kind(const char *mime);

/* The "<did> <cid>" of a signed blob link, or false when the link carries
 * neither (an embed proxy link, say). */
bool murmur_colibri_media_key(const char *url, char *out, size_t cap);

/* The link with its variant set to `variant` ("thumbnail", "timeline"), or
 * false when it does not fit. The AppView's signature covers did, cid, space,
 * viewer and exp but not the variant, so a signed link stays valid. */
bool murmur_colibri_media_variant(const char *url, const char *variant, char *out, size_t cap);

/* The link's exp (unix seconds), or 0 when it has none. */
int64_t murmur_colibri_media_expiry(const char *url);

/* --- Messages (messageView) --- */

typedef struct {
   char uri[MURMUR_URI_MAX];
   char rkey[MURMUR_RKEY_MAX];
   /* Where it sits in the channel (messageView.placement), a TID. Empty when
    * not served. Read cursors are placements. */
   char placement[MURMUR_RKEY_MAX];
   char author_did[MURMUR_ACTOR_DID_MAX];
   char author_handle[MURMUR_ACTOR_HANDLE_MAX];
   char author_name[MURMUR_NAME_MAX];
   char text[MURMUR_MESSAGE_TEXT_MAX];
   char created_at[MURMUR_STAMP_MAX];  /* as sent, for the cache */
   int64_t created;                    /* epoch seconds, 0 when unparseable */
   char age[MURMUR_AGE_MAX];           /* "5m", formatted at flatten time */
   bool edited;

   /* Files, the forward's after the message's own, in the order sent. */
   murmur_attachment attachments[MURMUR_ATTACHMENTS_MAX];
   int attachment_count;               /* kept */
   int attachment_total;               /* sent; more than kept means "+N" */

   /* The first link preview the author and moderators left showing. */
   murmur_link_embed embed;
   bool has_embed;

   /* A forward: where it came from (empty when the AppView does not know)
    * and the frozen copy of its text. */
   bool forwarded;
   char forward_source[MURMUR_NAME_MAX];
   char forward_text[MURMUR_FORWARD_TEXT_MAX];

   /* Any of the above: drawn as a one-line marker where media is not. */
   bool has_extra;
} murmur_message;

typedef struct {
   char channel[MURMUR_SPACE_REF_MAX]; /* whose messages these are */
   /* Oldest first, so the newest is at the bottom of the screen and at
    * items[count - 1]. The AppView serves newest first; flatten reverses. */
   murmur_message items[MURMUR_MESSAGES_MAX];
   int count;
} murmur_message_list;

void murmur_space_list_reset(murmur_space_list *list);
void murmur_channel_list_reset(murmur_channel_list *list);
void murmur_message_list_reset(murmur_message_list *list);

/*
 * Parse a listCommunities response. Entries missing a required field (`did`,
 * `name`) are skipped, not guessed. Returns false only when the body is not
 * the expected object; an empty list is success.
 */
bool murmur_colibri_parse_spaces(const char *json, size_t len, murmur_space_list *out);

/* Parse a listChannels response for `community`. Same rules. */
bool murmur_colibri_parse_channels(const char *json, size_t len, const char *community,
                                   murmur_channel_list *out);

/*
 * Parse a listMessages page (newest first, as served) into `out`, oldest
 * first. `now` is epoch seconds for the relative ages. Messages without a
 * `uri`, `author.did` or `createdAt` are skipped.
 */
bool murmur_colibri_parse_messages(const char *json, size_t len, const char *channel,
                                   int64_t now, murmur_message_list *out);

/* A message body is sendable: non-empty after trimming, and within the
 * lexicon's 2048 bytes. */
bool murmur_colibri_text_valid(const char *text);

/*
 * The JSON body for sending `text` into `channel` at time `created_at`
 * (RFC 3339, UTC) under record key `rkey` (a TID the caller mints, as the
 * Colibri client does, so a retry on the other host writes the same record).
 * `repo` is the author's DID, used only by the PDS form. Returns a heap
 * string the caller frees, or NULL.
 *
 *   PDS:      com.atproto.space.createRecord {space, repo, collection, rkey, record}
 *   AppView:  polyfill.applyWrites {space, writes: [{$type: #create, collection, rkey, value}]}
 *
 * The record matches the client's buildMessageRecord for a plain message:
 * $type, text and createdAt. Facets, replies and attachments are out of
 * scope for v0.1.
 */
char *murmur_colibri_send_body(bool via_pds, const char *channel, const char *repo,
                               const char *rkey, const char *text, const char *created_at);

/*
 * Whether a failed send should be retried on the other host. `error` is the
 * XRPC error name, `message` its message and `status` the HTTP status; either
 * string may be NULL. A host mismatch (wf_colibri_host_mismatch) retries, and so
 * does an answer that the server does not serve com.atproto.space.*
 * (wf_colibri_space_unserved). Colibri's client makes the same call on either
 * route (isHostMismatch, SpacesUnsupported), so this does not look at the route.
 */
bool murmur_colibri_send_retry(const char *error, const char *message, long status);

/*
 * Put a parsed channel list into Colibri's sidebar order from a
 * community.listCategories response: channels in no category first, in the
 * order listChannels gave, then each category in display order with its
 * channels in the order it lists them. Placement follows the client's
 * normalizeChannelLayout (packages/app/src/data/channel-layout.ts): a channel
 * belongs to the first category that lists it, else to the category its own
 * `category` field names if that category exists, else to none. Channels a
 * category lists that listChannels did not return are not added. Returns
 * false, leaving `list` as it was, when the response cannot be read.
 */
bool murmur_colibri_apply_categories(const char *json, size_t len, murmur_channel_list *list);

/*
 * Mark each channel in `list` with its unread state from a listUnreadStatus
 * response. Every channel is first cleared, so a status that is no longer
 * listed clears the marker. Statuses are matched on canonical space refs, so
 * a legacy at:// form still matches. Statuses for channels not in the list
 * are ignored. Returns false, leaving `list` as it was, when the response
 * cannot be read.
 */
bool murmur_colibri_apply_unread(const char *json, size_t len, murmur_channel_list *list);

/*
 * Give each channel in `list` the marker the same channel has in `last`, matched
 * on canonical space refs. A channel `last` does not have keeps its own. Run on
 * a freshly parsed list before murmur_colibri_apply_unread, so a failed or
 * unreadable unread read leaves the last-known markers in place.
 */
void murmur_colibri_keep_unread(murmur_channel_list *list, const murmur_channel_list *last);

/* The read cursor a message stands for: its placement, else (when it has none)
 * its record key, as Colibri's placementOf does. "" when that is not a TID. */
const char *murmur_colibri_message_placement(const murmur_message *msg);

/*
 * The putReadCursors body for having read `channel` up to `cursor`:
 * {community, cursors: [{channel: <space key>, cursor}]}. The community is the
 * space ref's authority. Returns a heap string the caller frees, or NULL when
 * the ref or the cursor is not usable.
 */
char *murmur_colibri_read_body(const char *channel, const char *cursor);

/*
 * Take `channel`'s marker from a putReadCursors response. Only that channel
 * changes: the response need not list every channel. False, leaving `list` as
 * it was, when the response cannot be read or does not mention the channel.
 */
bool murmur_colibri_apply_read(const char *json, size_t len, const char *channel,
                               murmur_channel_list *list);

/*
 * Grouping, as Colibri's client does it (packages/ui/src/utils/message-groups.ts):
 * a message continues the one before it when both are by the same author, on
 * the same day, and less than MURMUR_MESSAGE_GROUP_SECONDS apart. A message
 * whose time is unknown (created == 0) never joins and never starts a day.
 * Days are UTC days: the console's clock carries no time zone Murmur can read.
 */
#define MURMUR_MESSAGE_GROUP_SECONDS (5 * 60)

bool murmur_colibri_message_joins(const murmur_message *prev, const murmur_message *cur);

/* `cur` is on a later (or earlier) day than `prev`, so a day divider goes
 * between them. False when either time is unknown. */
bool murmur_colibri_new_day(const murmur_message *prev, const murmur_message *cur);

/* The divider's text for the day `when` falls on, seen at `now`: "Today",
 * "Yesterday", or "3 December 2026". Empty when `when` is 0. */
void murmur_colibri_day_label(int64_t when, int64_t now, char *out, size_t cap);

/* Copy a parsed message list into the screen's buffer only if it is for the
 * same channel; keeps a late page from landing on the wrong channel. */
bool murmur_message_list_same_channel(const murmur_message_list *a, const char *channel);

#ifdef __cplusplus
}
#endif
