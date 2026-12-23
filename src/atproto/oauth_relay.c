#include "atproto/oauth_relay.h"

#include <cJSON.h>

#include <stdio.h>
#include <string.h>

bool
murmur_relay_body(const char *state, char *out, size_t out_size)
{
   cJSON *body = cJSON_CreateObject();
   if (!body || !cJSON_AddStringToObject(body, "state", state ? state : "")) {
      cJSON_Delete(body);
      return false;
   }
   const bool ok = cJSON_PrintPreallocated(body, out, (int) out_size, false);
   cJSON_Delete(body);
   return ok;
}

/* Copy an optional string; false when it is not a string or does not fit. */
static bool
take(const cJSON *root, const char *key, char *out, size_t out_size)
{
   const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
   if (!item) {
      return true;
   }
   if (!cJSON_IsString(item) || strlen(item->valuestring) >= out_size) {
      return false;
   }
   snprintf(out, out_size, "%s", item->valuestring);
   return true;
}

murmur_relay_status
murmur_relay_parse(const char *json, size_t len, murmur_relay_answer *out)
{
   memset(out, 0, sizeof(*out));
   cJSON *root = json ? cJSON_ParseWithLength(json, len) : NULL;
   const cJSON *status = cJSON_GetObjectItemCaseSensitive(root, "status");
   murmur_relay_status result = MURMUR_RELAY_UNREACHABLE;

   if (cJSON_IsString(status) && strcmp(status->valuestring, "pending") == 0) {
      result = MURMUR_RELAY_PENDING;
   } else if (cJSON_IsString(status) && strcmp(status->valuestring, "consumed") == 0) {
      result = MURMUR_RELAY_CONSUMED;
   } else if (cJSON_IsString(status) && strcmp(status->valuestring, "complete") == 0 &&
              take(root, "code", out->code, sizeof(out->code)) &&
              take(root, "iss", out->iss, sizeof(out->iss)) &&
              take(root, "error", out->error, sizeof(out->error)) &&
              (out->code[0] || out->error[0])) {
      result = MURMUR_RELAY_COMPLETE;
   }
   if (result != MURMUR_RELAY_COMPLETE) {
      memset(out, 0, sizeof(*out));
   }
   cJSON_Delete(root);
   return result;
}
