/*
 * stubs_httpd.c — symbols httpd.c references that the tx test does not
 * exercise: the page builders live in page_impl.c, AEAD in crypto/, and
 * telnet in telnetd/.  Plain no-ops keep the test link small.
 */
#include "sdcc_shim.h"
#include <stdint.h>
#include "rtl837x_common.h"
#include "httpd/page_impl.h"
#include "crypto/aead.h"

__xdata uint8_t preshared_key[32];

void send_status(void) {}
void send_mtu(void) {}
void send_ping(void) {}
void send_arp(void) {}
void send_qos(void) {}
void send_acl(void) {}
void send_sfp_eeprom(uint8_t slot) { (void)slot; }

uint8_t aead_encrypt(__xdata uint8_t *key, __xdata uint8_t *nonce,
                     __xdata uint8_t *aad, uint16_t aad_len,
                     __xdata uint8_t *plaintext, uint16_t len,
                     __xdata uint8_t *ciphertext, __xdata uint8_t *tag) __reentrant __banked
{
	(void)key; (void)nonce; (void)aad; (void)aad_len;
	(void)plaintext; (void)len; (void)ciphertext; (void)tag;
	return 1;
}

uint8_t aead_decrypt(__xdata uint8_t *key, __xdata uint8_t *nonce,
                     __xdata uint8_t *aad, uint16_t aad_len,
                     __xdata uint8_t *ciphertext, uint16_t len,
                     __xdata uint8_t *plaintext, __xdata uint8_t *tag) __reentrant __banked
{
	(void)key; (void)nonce; (void)aad; (void)aad_len;
	(void)ciphertext; (void)len; (void)plaintext; (void)tag;
	return 1;
}

void telnetd_appcall(void) __banked {}
