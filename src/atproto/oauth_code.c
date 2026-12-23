#include "atproto/oauth_code.h"

#include <wolfram/sha384.h>

#include <ctype.h>
#include <stdio.h>
#include <string.h>

bool
murmur_oauth_normalise_handle(const char *typed, char *out, size_t out_size)
{
   if (!out || out_size == 0) {
      return false;
   }
   out[0] = '\0';
   if (!typed) {
      return false;
   }
   while (*typed == ' ') typed++;
   if (*typed == '@') typed++;
   size_t len = strlen(typed);
   while (len > 0 && typed[len - 1] == ' ') len--;
   if (len == 0 || len >= out_size || len > 253) {
      return false;
   }

   bool dot = false;
   for (size_t i = 0; i < len; i++) {
      const unsigned char c = (unsigned char) typed[i];
      if (c == '.') {
         /* No empty labels. */
         if (i == 0 || i == len - 1 || typed[i - 1] == '.') {
            return false;
         }
         dot = true;
      } else if (!isalnum(c) && c != '-') {
         return false;
      }
   }
   if (!dot) {
      return false;
   }
   for (size_t i = 0; i < len; i++) {
      out[i] = (char) tolower((unsigned char) typed[i]);
   }
   out[len] = '\0';
   return true;
}

/* The first four bytes of SHA-384 over the parts, joined by newlines. */
static void
short_hash(const char *const *parts, int count, unsigned char out[4])
{
   wf_sha384 ctx;
   unsigned char digest[WF_SHA384_DIGEST_LEN];
   wf_sha384_init(&ctx);
   for (int i = 0; i < count; i++) {
      if (i > 0) {
         wf_sha384_update(&ctx, "\n", 1);
      }
      wf_sha384_update(&ctx, parts[i], strlen(parts[i]));
   }
   wf_sha384_final(&ctx, digest);
   memcpy(out, digest, 4);
}

void
murmur_oauth_match_code(const char *state, char out[MURMUR_OAUTH_MATCH_SIZE])
{
   const char *parts[] = { "console-match", state ? state : "" };
   unsigned char h[4];
   short_hash(parts, 2, h);
   snprintf(out, MURMUR_OAUTH_MATCH_SIZE, "%02X%02X-%02X%02X", h[0], h[1], h[2], h[3]);
}

bool
murmur_oauth_manual_code(const char *typed, const char *state,
                         const char *issuer, char *code, size_t code_size)
{
   if (!code || code_size == 0) {
      return false;
   }
   code[0] = '\0';
   if (!typed || !state || !issuer) {
      return false;
   }

   char clean[MURMUR_OAUTH_MANUAL_MAX];
   size_t n = 0;
   for (; *typed; typed++) {
      if (*typed == ' ') continue;
      if (n + 1 >= sizeof(clean)) return false;
      clean[n++] = *typed;
   }
   clean[n] = '\0';

   char *dot = strrchr(clean, '.');
   if (!dot || dot == clean || strlen(dot + 1) != 8 ||
       (size_t) (dot - clean) >= code_size) {
      return false;
   }
   *dot = '\0';

   const char *parts[] = { "console-manual", clean, state, issuer };
   unsigned char h[4];
   short_hash(parts, 4, h);
   char expected[9];
   snprintf(expected, sizeof(expected), "%02x%02x%02x%02x", h[0], h[1], h[2], h[3]);
   for (int i = 0; i < 8; i++) {
      if (tolower((unsigned char) dot[1 + i]) != expected[i]) {
         return false;
      }
   }
   snprintf(code, code_size, "%s", clean);
   return true;
}
