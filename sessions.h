#ifndef _SESSIONS_H_
#define _SESSIONS_H_

#include <stdint.h>

#define SESSIONS 4
#define SESSION_ID_LENGTH 12

extern __xdata char session_id[SESSIONS][SESSION_ID_LENGTH + 1];
extern __xdata uint32_t last_session_use[SESSIONS];

/* No session at boot */
void session_init(void) __banked;
/* Sets authenticated if the cookie in session belongs to a live session */
void session_check(void) __banked;
/* Starts a session at now and writes its id to outbuf at slen */
void session_new(void) __banked;
/* Forgets every session; used when the pre-shared key changes. */
void session_clear(void) __banked;
/* 1 when the nonce was already accepted, otherwise remembers it. */
uint8_t replay_login(__xdata uint8_t *nonce) __banked;
uint8_t replay_enc(__xdata uint8_t *nonce) __banked;
void auth_reset_replay(void) __banked;

#endif
