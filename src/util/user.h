#pragma once

/*
 * Which Wii U user account is playing, so each keeps its own OAuth session.
 * cpp/user.cpp asks nn::act; host builds supply their own.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The current account's persistent id, or 0 when it cannot be read. */
uint32_t murmur_user_persistent_id(void);

#ifdef __cplusplus
}
#endif
