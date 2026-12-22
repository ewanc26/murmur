#include "atproto/readqueue.h"

#include <stdio.h>
#include <string.h>

void
murmur_readqueue_reset(murmur_readqueue *q)
{
   if (q) {
      memset(q, 0, sizeof(*q));
   }
}

static murmur_read_item *
find(murmur_readqueue *q, const char *channel)
{
   for (int i = 0; i < MURMUR_READQUEUE_SLOTS; i++) {
      if (q->items[i].used && strcmp(q->items[i].channel, channel) == 0) {
         return &q->items[i];
      }
   }
   return NULL;
}

static murmur_read_item *
free_slot(murmur_readqueue *q)
{
   for (int i = 0; i < MURMUR_READQUEUE_SLOTS; i++) {
      if (!q->items[i].used) {
         return &q->items[i];
      }
   }
   return NULL;
}

/* Milliseconds until `item` is due, safe across the tick counter wrapping. */
static uint32_t
remaining(const murmur_read_item *item, uint32_t now_ms)
{
   if (item->attempts == 0 || (int32_t) (item->due_ms - now_ms) <= 0) {
      return 0;
   }
   return item->due_ms - now_ms;
}

bool
murmur_readqueue_put(murmur_readqueue *q, const char *channel, const char *cursor)
{
   if (!q || !channel || !channel[0] || !cursor || !cursor[0]) {
      return false;
   }
   murmur_read_item *item = find(q, channel);
   /* Placements are TIDs, so they order as strings. */
   if (item && strcmp(cursor, item->cursor) <= 0) {
      return true;
   }
   if (!item) {
      item = free_slot(q);
   }
   if (!item) {
      return false;
   }
   memset(item, 0, sizeof(*item));
   item->used = true;
   snprintf(item->channel, sizeof item->channel, "%s", channel);
   snprintf(item->cursor, sizeof item->cursor, "%s", cursor);
   return true;
}

bool
murmur_readqueue_take(murmur_readqueue *q, uint32_t now_ms, murmur_read_item *out)
{
   for (int i = 0; q && out && i < MURMUR_READQUEUE_SLOTS; i++) {
      if (q->items[i].used && remaining(&q->items[i], now_ms) == 0) {
         *out = q->items[i];
         q->items[i].used = false;
         return true;
      }
   }
   return false;
}

void
murmur_readqueue_failed(murmur_readqueue *q, const murmur_read_item *item, uint32_t now_ms)
{
   if (!q || !item) {
      return;
   }
   /* Whichever is newer stays: a waiting cursor can be older than the one
    * that failed, after scrolling back. */
   murmur_read_item *slot = find(q, item->channel);
   if (slot && strcmp(slot->cursor, item->cursor) >= 0) {
      return;
   }
   if (item->attempts + 1 >= MURMUR_READQUEUE_ATTEMPTS) {
      return;
   }
   if (!slot) {
      slot = free_slot(q);
   }
   if (!slot) {
      return;
   }
   *slot = *item;
   slot->used = true;
   slot->attempts = item->attempts + 1;
   slot->due_ms = now_ms + (MURMUR_READQUEUE_RETRY_MS << item->attempts);
}

bool
murmur_readqueue_wait(const murmur_readqueue *q, uint32_t now_ms, uint32_t *ms)
{
   bool any = false;
   for (int i = 0; q && ms && i < MURMUR_READQUEUE_SLOTS; i++) {
      if (!q->items[i].used) {
         continue;
      }
      const uint32_t left = remaining(&q->items[i], now_ms);
      if (!any || left < *ms) {
         *ms = left;
         any = true;
      }
   }
   return any;
}
