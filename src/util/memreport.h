#pragma once

/*
 * Memory measurements, so questions about ceilings are answered from a
 * console's log rather than guessed.
 *
 * Nothing here runs per frame: a sample is taken at start-up, at shutdown,
 * once a minute and once a second while Diagnostics is open.
 */

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   size_t used;
   size_t free;
   /* The whole arena, or 0 if unknown. When it is unknown, `free` counts only
    * what is free inside the part malloc already holds. */
   size_t capacity;
   /* One allocation of at least this many bytes fits. There may be a larger
    * hole among the freed blocks; newlib does not say. */
   size_t block;
   /* The most seen used by any sample: not a true high-water mark. */
   size_t peak_used;
} murmur_mem_sample;

/* False, with `out` zeroed, where the platform gives no numbers. */
bool murmur_mem_sample_now(murmur_mem_sample *out);

/* The last sample, taken again if it is a second or more old. NULL if there
 * are no numbers. Main thread only. */
const murmur_mem_sample *murmur_mem_sample_cached(uint32_t now_ms);

void murmur_mem_format(const murmur_mem_sample *sample, char *out, size_t size);

/* One line in the log: "heap (<when>): ...". */
void murmur_mem_log(const char *when);

#ifdef __cplusplus
}
#endif
