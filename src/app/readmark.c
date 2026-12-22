#include "app/readmark.h"

#include <stdio.h>
#include <string.h>

void
murmur_readmark_reset(murmur_readmark *mark)
{
   if (mark) {
      memset(mark, 0, sizeof(*mark));
   }
}

bool
murmur_readmark_see(murmur_readmark *mark, const char *channel, const char *cursor,
                    uint32_t now_ms)
{
   if (!mark) {
      return false;
   }
   if (!channel || !channel[0] || !cursor || !cursor[0]) {
      mark->cursor[0] = '\0';
      return false;
   }
   if (strcmp(mark->channel, channel) != 0) {
      murmur_readmark_reset(mark);
      snprintf(mark->channel, sizeof mark->channel, "%s", channel);
   }
   if (strcmp(mark->cursor, cursor) != 0 || now_ms - mark->last_ms > MURMUR_READMARK_GAP_MS) {
      snprintf(mark->cursor, sizeof mark->cursor, "%s", cursor);
      mark->since_ms = now_ms;
   }
   mark->last_ms = now_ms;
   /* Placements are TIDs, so they order as strings. */
   return now_ms - mark->since_ms >= MURMUR_READMARK_DWELL_MS &&
          strcmp(mark->cursor, mark->sent) > 0;
}

void
murmur_readmark_sent(murmur_readmark *mark)
{
   if (mark) {
      memcpy(mark->sent, mark->cursor, sizeof mark->sent);
   }
}
