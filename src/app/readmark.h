#pragma once

/*
 * When a message counts as read: it has been the newest one on the TV, without
 * a break, for MURMUR_READMARK_DWELL_MS. Opening a channel alone writes
 * nothing (issue #14). Pure, so the host tests cover it.
 */

#include "atproto/colibri.h"

#include <stdbool.h>
#include <stdint.h>

#define MURMUR_READMARK_DWELL_MS 2000u
/* A longer silence between two looks (the app in the background, a stalled
 * frame) starts the wait again. */
#define MURMUR_READMARK_GAP_MS 500u

typedef struct {
   char channel[MURMUR_SPACE_REF_MAX];
   char cursor[MURMUR_RKEY_MAX]; /* what is being timed; empty when nothing is */
   char sent[MURMUR_RKEY_MAX];   /* the newest already handed on for `channel` */
   uint32_t since_ms, last_ms;
} murmur_readmark;

void murmur_readmark_reset(murmur_readmark *mark);

/*
 * Call once a frame with the placement of the newest message on the TV, or ""
 * when none is being looked at. True when `cursor` should be written now: it has
 * been there long enough and is newer than what was last handed on. It stays
 * true until murmur_readmark_sent(), so a refused write is tried again.
 */
bool murmur_readmark_see(murmur_readmark *mark, const char *channel, const char *cursor,
                         uint32_t now_ms);

void murmur_readmark_sent(murmur_readmark *mark);
