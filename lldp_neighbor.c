/*
 * LLDP neighbour reception.
 *
 * The sending side lives in rtl837x_lldp.c (per-port block/permit, the
 * upstream implementation).  This module only listens: it parses incoming
 * LLDPDUs into a small neighbour table and ages it out, so the CLI and the
 * WebUI can show what is on the other end of a link.
 *
 * Everything is in xdata: internal RAM is full, so no locals or parameters.
 */
#pragma codeseg BANK3
#pragma constseg BANK3

#include <stdint.h>
#include "rtl837x_common.h"
#include "uip/uip.h"
#include "machine.h"

extern __xdata struct uip_eth_addr uip_ethaddr;
extern __xdata uint8_t uip_buf[];
extern __xdata uint16_t uip_len;
extern volatile __xdata uint32_t ticks;
extern __xdata bool lldp_enabled;

#define LLDP_MAX_NEIGHBORS 8
#define LLDP_DEFAULT_TTL 120
#define LLDP_RX_PDU_OFFSET 26	/* RTL frame descriptor + ethernet header */

struct lldp_neighbor {
	uint8_t port;
	uint8_t chassis[6];
	char port_id[16];
	char sysname[16];
	uint8_t ttl;
	uint32_t last_seen;
};

/* Slot view for the HTTP /lldp.json endpoint (struct in rtl837x_common.h) */
__xdata struct lldp_json_view lldp_json;

static __xdata struct lldp_neighbor lldp_table[LLDP_MAX_NEIGHBORS];
static __xdata struct lldp_neighbor * __xdata lldp_slot_p;	/* pointer itself in xdata */

/* Scratch (no locals: internal RAM is full) */
static __xdata uint8_t lldp_i, lldp_j, lldp_n;
static __xdata uint8_t lldp_port, lldp_byte, lldp_tlv_type;
static __xdata uint16_t lldp_len, lldp_pos;
static __xdata uint8_t lldp_slot, lldp_same;
static __xdata uint32_t lldp_oldest;
static __xdata uint8_t lldp_rx_portid[16], lldp_rx_sysname[16];
static __xdata uint8_t lldp_rx_portid_n, lldp_rx_sysname_n, lldp_rx_ttl;

void lldp_neighbor_init(void) __banked
{
	for (lldp_i = 0; lldp_i < LLDP_MAX_NEIGHBORS; lldp_i++)
		lldp_table[lldp_i].chassis[0] = 0;
}

/* Age the table: one call per second. */
void lldp_neighbor_age(void) __banked
{
	for (lldp_i = 0; lldp_i < LLDP_MAX_NEIGHBORS; lldp_i++) {
		lldp_slot_p = &lldp_table[lldp_i];
		if (!lldp_slot_p->chassis[0])
			continue;
		if (lldp_slot_p->ttl > 1) {
			lldp_slot_p->ttl--;
		} else {
			lldp_slot_p->chassis[0] = 0;
			lldp_slot_p->ttl = 0;
		}
	}
}

/* Store/refresh the neighbour described by the RX scratch. */
static void lldp_learn(void)
{
	lldp_slot = LLDP_MAX_NEIGHBORS;
	lldp_oldest = 0xffffffff;

	for (lldp_i = 0; lldp_i < LLDP_MAX_NEIGHBORS; lldp_i++) {
		lldp_slot_p = &lldp_table[lldp_i];
		lldp_same = 1;
		for (lldp_j = 0; lldp_j < 6; lldp_j++)
			if (lldp_slot_p->chassis[lldp_j] != uip_buf[LLDP_RX_PDU_OFFSET + 4 + lldp_j])
				lldp_same = 0;
		if (lldp_same && lldp_slot_p->chassis[0] && lldp_slot_p->port == lldp_port) {
			lldp_slot = lldp_i;
			break;
		}
		if (lldp_slot_p->chassis[0] == 0 && lldp_slot == LLDP_MAX_NEIGHBORS)
			lldp_slot = lldp_i;
		else if (lldp_slot_p->chassis[0] && lldp_slot_p->last_seen < lldp_oldest)
			lldp_oldest = lldp_slot_p->last_seen;
	}
	if (lldp_slot == LLDP_MAX_NEIGHBORS) {
		/* Table full: evict the oldest entry. */
		lldp_oldest = 0xffffffff;
		for (lldp_i = 0; lldp_i < LLDP_MAX_NEIGHBORS; lldp_i++) {
			lldp_slot_p = &lldp_table[lldp_i];
			if (lldp_slot_p->chassis[0] && lldp_slot_p->last_seen < lldp_oldest) {
				lldp_oldest = lldp_slot_p->last_seen;
				lldp_slot = lldp_i;
			}
		}
		if (lldp_slot == LLDP_MAX_NEIGHBORS)
			return;
	}

	lldp_slot_p = &lldp_table[lldp_slot];
	for (lldp_i = 0; lldp_i < 6; lldp_i++)
		lldp_slot_p->chassis[lldp_i] = uip_buf[LLDP_RX_PDU_OFFSET + 4 + lldp_i];
	lldp_slot_p->port = lldp_port;
	for (lldp_i = 0; lldp_i < 16; lldp_i++) {
		lldp_slot_p->port_id[lldp_i] = (char)lldp_rx_portid[lldp_i];
		lldp_slot_p->sysname[lldp_i] = (char)lldp_rx_sysname[lldp_i];
	}
	lldp_slot_p->ttl = lldp_rx_ttl;
	lldp_slot_p->last_seen = ticks;
}

/* Called from handle_rx()'s else-branch: 1 when the frame was an LLDPDU. */
uint8_t lldp_rx(void) __banked
{
	if (!lldp_enabled)
		return 0;
	/* 01:80:c2:00:00:0e, ethertype 0x88cc */
	if (uip_buf[0] != 0x01 || uip_buf[1] != 0x80 || uip_buf[2] != 0xc2 ||
	    uip_buf[3] != 0x00 || uip_buf[4] != 0x00 || uip_buf[5] != 0x0e)
		return 0;
	if (uip_buf[24] != 0x88 || uip_buf[25] != 0xcc)
		return 0;
	/* Our own frames echo back to the CPU through the flooding path. */
	if (uip_buf[6] == uip_ethaddr.addr[0] && uip_buf[7] == uip_ethaddr.addr[1] &&
	    uip_buf[8] == uip_ethaddr.addr[2] && uip_buf[9] == uip_ethaddr.addr[3] &&
	    uip_buf[10] == uip_ethaddr.addr[4] && uip_buf[11] == uip_ethaddr.addr[5])
		return 1;

	lldp_rx_portid_n = 0;
	lldp_rx_sysname_n = 0;
	lldp_rx_ttl = LLDP_DEFAULT_TTL;

	for (lldp_i = 0; lldp_i < 16; lldp_i++) {
		lldp_rx_portid[lldp_i] = 0;
		lldp_rx_sysname[lldp_i] = 0;
	}

	lldp_pos = LLDP_RX_PDU_OFFSET;
	while (lldp_pos + 1 < uip_len) {
		lldp_byte = uip_buf[lldp_pos];
		lldp_tlv_type = lldp_byte >> 1;
		lldp_len = 0;
		if (lldp_byte & 1)
			lldp_len = 0x100;
		lldp_len |= uip_buf[lldp_pos + 1];
		lldp_pos += 2;
		if (lldp_tlv_type == 0)
			break;
		if (lldp_pos + lldp_len > uip_len)
			break;
		switch (lldp_tlv_type) {
		case 2:				/* Port ID */
			if (uip_buf[lldp_pos] == 5 && lldp_len >= 2) {
				lldp_n = lldp_len - 1;
				if (lldp_n > 15)
					lldp_n = 15;
				lldp_j = lldp_pos + 1;
				for (lldp_i = 0; lldp_i < lldp_n; lldp_i++) {
					lldp_rx_portid[lldp_i] = uip_buf[lldp_j];
					lldp_j++;
				}
				lldp_rx_portid_n = lldp_n;
			}
			break;
		case 3:				/* TTL */
			if (lldp_len >= 2)
				lldp_rx_ttl = uip_buf[lldp_pos + 1];
			break;
		case 5:				/* System Name */
			lldp_n = lldp_len;
			if (lldp_n > 15)
				lldp_n = 15;
			lldp_j = lldp_pos;
			for (lldp_i = 0; lldp_i < lldp_n; lldp_i++) {
				lldp_rx_sysname[lldp_i] = uip_buf[lldp_j];
				lldp_j++;
			}
			lldp_rx_sysname_n = lldp_n;
			break;
		default:
			break;
		}
		lldp_pos += lldp_len;
	}

	lldp_rx_portid[lldp_rx_portid_n] = 0;
	lldp_rx_sysname[lldp_rx_sysname_n] = 0;

	/* Receiving port from the RTL tag pmask (4-bit port number). */
	lldp_port = uip_buf[18] & 0x0f;
	lldp_learn();
	return 1;
}

/* Copy neighbour slot n into lldp_json; 1 when the slot is in use. */
uint8_t lldp_neighbor_get(__xdata uint8_t n) __banked
{
	if (n >= LLDP_MAX_NEIGHBORS)
		return 0;
	lldp_slot_p = &lldp_table[n];
	if (!lldp_slot_p->chassis[0])
		return 0;
	lldp_json.port = lldp_slot_p->port;
	for (lldp_i = 0; lldp_i < 6; lldp_i++)
		lldp_json.chassis[lldp_i] = lldp_slot_p->chassis[lldp_i];
	for (lldp_i = 0; lldp_i < 16; lldp_i++) {
		lldp_json.port_id[lldp_i] = lldp_slot_p->port_id[lldp_i];
		lldp_json.sysname[lldp_i] = lldp_slot_p->sysname[lldp_i];
	}
	lldp_json.ttl = lldp_slot_p->ttl;
	return 1;
}

void lldp_show(void) __banked
{
	print_string("Port  Chassis ID         Port ID      System Name      TTL\n");
	for (lldp_i = 0; lldp_i < LLDP_MAX_NEIGHBORS; lldp_i++) {
		lldp_slot_p = &lldp_table[lldp_i];
		if (!lldp_slot_p->chassis[0])
			continue;
		itoa(lldp_slot_p->port);
		write_char(' ');
		write_char(' ');
		for (lldp_j = 0; lldp_j < 6; lldp_j++) {
			print_byte(lldp_slot_p->chassis[lldp_j]);
			if (lldp_j < 5)
				write_char(':');
		}
		write_char(' ');
		write_char(' ');
		if (lldp_slot_p->port_id[0])
			print_string_x(lldp_slot_p->port_id);
		write_char(' ');
		write_char(' ');
		if (lldp_slot_p->sysname[0])
			print_string_x(lldp_slot_p->sysname);
		write_char(' ');
		write_char(' ');
		itoa(lldp_slot_p->ttl);
		write_char('\n');
	}
}
