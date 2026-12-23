#include "atproto/oauth_flow.h"

#include "atproto/oauth_code.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void
wipe(void *p, size_t n)
{
   volatile unsigned char *q = (volatile unsigned char *) p;
   while (n--) *q++ = 0;
}

/* Wait until the relay or the person produces a code for `request`. */
static murmur_oauth_status
wait_for_code(const murmur_oauth_request *request, const murmur_oauth_hooks *h,
              char *code, size_t code_size, char *message, size_t message_size)
{
   uint32_t window = MURMUR_OAUTH_WAIT_MAX_MS;
   if (request->expires_in > 0 && request->expires_in < window / 1000u) {
      window = request->expires_in * 1000u;
   }
   const uint32_t start = h->now_ms(h->userdata);
   uint32_t interval = MURMUR_OAUTH_POLL_MS;
   uint32_t last_poll = start;

   for (;;) {
      if (h->cancelled(h->userdata)) {
         snprintf(message, message_size, "Sign-in was cancelled.");
         return MURMUR_OAUTH_FAILED;
      }

      char typed[MURMUR_OAUTH_MANUAL_MAX];
      if (h->take_manual(typed, sizeof(typed), h->userdata)) {
         const bool ok = murmur_oauth_manual_code(typed, request->state, request->issuer,
                                                  code, code_size);
         wipe(typed, sizeof(typed));
         if (ok) {
            return MURMUR_OAUTH_OK;
         }
         h->note("That code does not match. Check it and type it again.", h->userdata);
      }

      /* Unsigned differences stay right when the millisecond clock wraps. */
      const uint32_t now = h->now_ms(h->userdata);
      if (now - start >= window) {
         snprintf(message, message_size, "The sign-in request expired. Start it again.");
         return MURMUR_OAUTH_FAILED;
      }

      if (now - last_poll >= interval) {
         murmur_relay_answer answer;
         const murmur_relay_status st = h->poll(request->state, &answer, h->userdata);
         last_poll = h->now_ms(h->userdata);
         /* A cancel made while the call was out still counts. */
         if (h->cancelled(h->userdata)) {
            wipe(&answer, sizeof(answer));
            continue;
         }
         if (st == MURMUR_RELAY_CONSUMED) {
            h->note("The reply was lost on the way. Type the code from your phone, or "
                    "cancel and start again.", h->userdata);
         }
         if (st == MURMUR_RELAY_COMPLETE) {
            /* Before anything else: is this the server that was asked? */
            if (strcmp(answer.iss, request->issuer) != 0) {
               wipe(&answer, sizeof(answer));
               snprintf(message, message_size,
                        "The reply came from a different server. Sign-in stopped.");
               return MURMUR_OAUTH_FAILED;
            }
            if (answer.error[0]) {
               wipe(&answer, sizeof(answer));
               snprintf(message, message_size, "Sign-in was not approved.");
               return MURMUR_OAUTH_REJECTED;
            }
            snprintf(code, code_size, "%s", answer.code);
            wipe(&answer, sizeof(answer));
            return MURMUR_OAUTH_OK;
         }
         if (st == MURMUR_RELAY_RATE_LIMITED) {
            interval = interval * 2u > MURMUR_OAUTH_POLL_MAX_MS ? MURMUR_OAUTH_POLL_MAX_MS
                                                                : interval * 2u;
         }
      }

      h->sleep_ms(MURMUR_OAUTH_TICK_MS, h->userdata);
   }
}

murmur_oauth_status
murmur_oauth_flow_run(const murmur_oauth_port *port, const char *handle,
                      const murmur_oauth_hooks *hooks, murmur_oauth_record *record,
                      murmur_oauth_grant *grant, char *message, size_t message_size)
{
   memset(record, 0, sizeof(*record));
   memset(grant, 0, sizeof(*grant));
   message[0] = '\0';
   if (!port) {
      snprintf(message, message_size, "This build cannot sign in with OAuth.");
      return MURMUR_OAUTH_FAILED;
   }

   char account[MURMUR_OAUTH_HANDLE_MAX];
   if (!murmur_oauth_normalise_handle(handle, account, sizeof(account))) {
      snprintf(message, message_size, "Enter a handle, such as you.bsky.social.");
      return MURMUR_OAUTH_FAILED;
   }

   murmur_oauth_request *request = calloc(1, sizeof(*request));
   if (!request) {
      snprintf(message, message_size, "Out of memory.");
      return MURMUR_OAUTH_FAILED;
   }

   murmur_oauth_status st = port->begin(account, MURMUR_OAUTH_CLIENT_ID,
                                        MURMUR_OAUTH_REDIRECT_URI, MURMUR_OAUTH_SCOPE,
                                        request, message, message_size);
   if (st != MURMUR_OAUTH_OK) {
      if (!message[0]) {
         snprintf(message, message_size, "Could not start signing in.");
      }
   } else {
      char match[MURMUR_OAUTH_MATCH_SIZE];
      murmur_oauth_match_code(request->state, match);
      hooks->show(request, match, hooks->userdata);

      char code[MURMUR_OAUTH_AUTHCODE_MAX];
      st = wait_for_code(request, hooks, code, sizeof(code), message, message_size);
      if (st == MURMUR_OAUTH_OK) {
         st = port->complete(request, code, request->issuer, record, message, message_size);
         if (st != MURMUR_OAUTH_OK && !message[0]) {
            snprintf(message, message_size, "The server did not finish signing in.");
         }
      }
      wipe(code, sizeof(code));
   }
   wipe(request, sizeof(*request));
   free(request);

   if (st == MURMUR_OAUTH_OK) {
      *grant = murmur_oauth_check_scope(record->scope);
      if (!grant->sign_in) {
         port->revoke(record);
         snprintf(message, message_size,
                  "Not enough access was granted to read Colibri. Approve every "
                  "permission and try again.");
         st = MURMUR_OAUTH_REJECTED;
      }
   }
   if (st != MURMUR_OAUTH_OK) {
      wipe(record, sizeof(*record));
   }
   return st;
}
