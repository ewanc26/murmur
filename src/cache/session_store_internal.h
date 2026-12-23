#pragma once

/* The sealing primitives session_store.c shares with oauth_store.c, so there is
 * one copy of them and one file that touches mbedTLS. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MURMUR_STORE_KEY_SIZE   32
#define MURMUR_STORE_NONCE_SIZE 16

bool murmur_store_random(unsigned char *out, size_t len, const char *purpose);
/* Load the key at `path`; with `create`, make one when it is absent or bad. */
bool murmur_store_key(const char *path, unsigned char key[MURMUR_STORE_KEY_SIZE], bool create);
/* AES-256-CTR, which is its own inverse. */
bool murmur_store_crypt(const unsigned char key[MURMUR_STORE_KEY_SIZE],
                        const unsigned char nonce[MURMUR_STORE_NONCE_SIZE],
                        unsigned char *data, size_t len);
uint32_t murmur_store_checksum(const unsigned char *data, size_t len);
/* Overwrite a file's bytes, then remove it. True if nothing is left. */
bool murmur_store_shred(const char *path);
void murmur_store_wipe(void *p, size_t n);
