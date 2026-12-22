#pragma once

/*
 * Read cursors waiting to be written: one per channel, the newest only, with a
 * few spaced retries after a failure. Pure, so the host tests cover it; the
 * session holds it under its lock.
 */

#include "atproto/colibri.h"

#include <stdbool.h>
#include <stdint.h>

#define MURMUR_READQUEUE_SLOTS    8
#define MURMUR_READQUEUE_ATTEMPTS 4
/* The first retry delay. It doubles each time. */
#define MURMUR_READQUEUE_RETRY_MS 5000u

typedef struct {
   bool used;
   char channel[MURMUR_SPACE_REF_MAX];
   char cursor[MURMUR_RKEY_MAX];
   int attempts;     /* how many writes of it have failed */
   uint32_t due_ms;  /* meaningful only after a failure */
} murmur_read_item;

typedef struct {
   murmur_read_item items[MURMUR_READQUEUE_SLOTS];
} murmur_readqueue;

void murmur_readqueue_reset(murmur_readqueue *q);

/* Queue `cursor` for `channel`. An older cursor than the one waiting changes
 * nothing. False only when every slot holds another channel. */
bool murmur_readqueue_put(murmur_readqueue *q, const char *channel, const char *cursor);

/* Take the first item due at `now_ms` out of the queue. */
bool murmur_readqueue_take(murmur_readqueue *q, uint32_t now_ms, murmur_read_item *out);

/* Put back an item whose write failed, to be tried later. It is dropped after
 * MURMUR_READQUEUE_ATTEMPTS, or when a newer one has been queued meanwhile.
 * It replaces an older one queued meanwhile. */
void murmur_readqueue_failed(murmur_readqueue *q, const murmur_read_item *item, uint32_t now_ms);

/* How long until something is due: 0 for now. False when nothing is waiting. */
bool murmur_readqueue_wait(const murmur_readqueue *q, uint32_t now_ms, uint32_t *ms);
