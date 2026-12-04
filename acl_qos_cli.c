/* ACL and QoS command handlers.
 *
 * They need a lot of scratch, so they live in BANK4: BANK2 (cmd_parser)
 * and BANK3 (the ACL/QoS engines) are both close to their 48K limits. */
#pragma codeseg BANK4
#pragma constseg BANK4

#include <stdint.h>
#include "rtl837x_common.h"
#include "rtl837x_qos.h"
#include "rtl837x_acl.h"
#include "machine.h"
#include "cmd_parser.h"

extern __xdata uint8_t cmd_buffer[CMD_BUF_SIZE];
extern __xdata uint8_t cmd_words_b[];
extern __xdata uint8_t cmd_words_len;
/* qc_cmp() and qc_atoi_byte() live in cmd_parser (BANK2).  Calling
 * them from this BANK4 file would run the wrong bank (they are not
 * __banked), so keep local copies. */
static uint8_t qc_cmp(uint8_t start, __code const uint8_t *cmd)
{
	uint8_t i, j = 0;

	if (cmd_words_len == 0 || start > cmd_words_len - 1)
		return 0;
	i = cmd_words_b[start];
	do {
		uint8_t c = cmd[j];
		uint8_t b = cmd_buffer[i];
		if (c == 0) {
			if (b == ' ' || b == 0)
				return 1;
			break;
		}
		if (b != c)
			break;
		j++;
		i++;
	} while (i < CMD_BUF_SIZE);
	return 0;
}

static __xdata uint8_t qc_port, qc_v1, qc_v2;
static __xdata uint8_t ac_port, ac_action, ac_i, ac_b, ac_nib, ac_tpl;
static __xdata uint16_t ac_val, ac_prefix;
static __xdata uint32_t ac_ipval;
inline uint8_t isnumber(uint8_t l)
{
	l -= '0';
	return (l <= 9);
}

extern __xdata uint8_t atoi_results_u8;

static uint8_t qc_atoi_byte(uint8_t idx)
{
	uint8_t cnt = 0, num = 0;
	uint8_t *ptr = &cmd_buffer[idx];

	while (1) {
		uint8_t val = *ptr++ - '0';
		if (val > 9)
			break;
		if (num > 25 || (num == 25 && val > 5) || cnt >= 3)
			return 0;
		num = (num * 10) + val;
		cnt++;
	}
	atoi_results_u8 = num;
	return cnt;
}

inline uint8_t ishex(uint8_t l)
{
	if (l - '0' < 10)
		return 1;
	l |= 0x20;
	l -= 'a';
	return (l <= 5);
}

inline uint8_t hexval(uint8_t l)
{
	if (l - '0' < 10)
		return l - '0';
	l |= 0x20;
	return l - 'a' + 10;
}

void parse_qos(void) __banked
{
	qc_port = 0;
	qc_v1 = 0;
	qc_v2 = 0;

	if (cmd_words_len < 2) {
		qos_status();
		return;
	}

	if (qc_cmp(1, "on")) {
		qos_on();
		return;
	}
	if (qc_cmp(1, "off")) {
		qos_off();
		return;
	}
	if (qc_cmp(1, "status")) {
		qos_status();
		return;
	}
	if (qc_cmp(1, "mode")) {
		if (qc_cmp(2, "pcp")) qos_mode_set(QOS_MODE_PCP);
		else if (qc_cmp(2, "dscp")) qos_mode_set(QOS_MODE_DSCP);
		else if (qc_cmp(2, "both")) qos_mode_set(QOS_MODE_BOTH);
		else print_string("Usage: qos mode pcp|dscp|both\n");
		return;
	}
	if (qc_cmp(1, "pcp")) {
		if (cmd_words_len < 4 || !isnumber(cmd_buffer[cmd_words_b[2]]) ||
		    !isnumber(cmd_buffer[cmd_words_b[3]])) {
			print_string("Usage: qos pcp <0-7> <queue>\n");
			return;
		}
		qc_v1 = cmd_buffer[cmd_words_b[2]] - '0';
		qc_v2 = cmd_buffer[cmd_words_b[3]] - '0';
		qos_pcp_set(qc_v1, qc_v2);
		return;
	}
	if (qc_cmp(1, "dscp")) {
		if (cmd_words_len < 4 || !isnumber(cmd_buffer[cmd_words_b[2]]) ||
		    !isnumber(cmd_buffer[cmd_words_b[3]])) {
			print_string("Usage: qos dscp <0-63> <queue>\n");
			return;
		}
		if (!qc_atoi_byte(cmd_words_b[2])) {
			print_string("Usage: qos dscp <0-63> <queue>\n");
			return;
		}
		qc_v1 = atoi_results_u8;
		if (!qc_atoi_byte(cmd_words_b[3])) {
			print_string("Usage: qos dscp <0-63> <queue>\n");
			return;
		}
		qc_v2 = atoi_results_u8;
		if (qc_v1 > 63 || qc_v2 > 7) {
			print_string("Usage: qos dscp <0-63> <queue 0-7>\n");
			return;
		}
		qos_dscp_set(qc_v1, qc_v2);
		return;
	}
	if (qc_cmp(1, "sched")) {
		if (cmd_words_len < 4) {
			print_string("Usage: qos sched <port> strict|wfq [weight]\n");
			return;
		}
		qc_port = cmd_buffer[cmd_words_b[2]] - '1';
		if (qc_port > 9) {
			print_string("Bad port\n");
			return;
		}
		qc_port = phys_to_log_port(qc_port + 1);
		if (qc_cmp(3, "strict")) {
			qos_sched_set(qc_port, 0, 0);
			return;
		}
		if (qc_cmp(3, "wfq")) {
			if (cmd_words_len >= 5 && isnumber(cmd_buffer[cmd_words_b[4]]) &&
			    qc_atoi_byte(cmd_words_b[4]))
				qc_v1 = atoi_results_u8;
			if (qc_v1 == 0 || qc_v1 > 127) {
				print_string("WFQ weight 1-127\n");
				return;
			}
			qos_sched_set(qc_port, 1, qc_v1);
			return;
		}
		print_string("Usage: qos sched <port> strict|wfq [weight]\n");
		return;
	}

	qos_status();
}


void parse_acl(void) __banked
{
	ac_port = 0;
	ac_action = 0;
	ac_i = 0;
	ac_b = 0;
	ac_nib = 0;
	ac_tpl = 0;

	if (cmd_words_len >= 2 && qc_cmp(1, "on")) {
		acl_enable(1);
		return;
	}
	if (cmd_words_len >= 2 && qc_cmp(1, "off")) {
		acl_enable(0);
		return;
	}
	if (cmd_words_len >= 2 && qc_cmp(1, "show")) {
		acl_show();
		return;
	}
	if (qc_cmp(1, "del") && cmd_words_len >= 3) {
		ac_i = cmd_words_b[2];
		ac_val = 0;
		while (isnumber(cmd_buffer[ac_i])) {
			ac_val = ac_val * 10 + (cmd_buffer[ac_i] - '0');
			ac_i++;
		}
		if (ac_val > 95) {
			print_string("ACL rule index 0-95\n");
			return;
		}
		acl_rule_del(ac_val);
		return;
	}

	if (!qc_cmp(1, "add") || cmd_words_len < 5) {
		print_string("Usage: acl add <port> <permit|deny> [mac <aa:bb:cc:dd:ee:ff> | vlan <id> | ip <addr>[/<prefix>]]\n");
		return;
	}

	ac_port = cmd_buffer[cmd_words_b[2]] - '1';
	if (ac_port > 9) {
		print_string("Bad port\n");
		return;
	}
	ac_port = phys_to_log_port(ac_port + 1);

	if (qc_cmp(3, "permit")) ac_action = 0;
	else if (qc_cmp(3, "deny")) ac_action = 1;
	else {
		print_string("Action must be permit or deny\n");
		return;
	}

	if (cmd_words_len >= 5 && qc_cmp(4, "mac") && cmd_words_len >= 6) {
		ac_tpl = ACL_TPL_MAC;
		// Parse aa:bb:cc:dd:ee:ff into acl_field[0..2] (DMAC0-2).
		// field[0] = mac[5] | mac[4]<<8, field[1] = mac[3] | mac[2]<<8,
		// field[2] = mac[1] | mac[0]<<8 (SDK byte order).
		for (ac_b = 0; ac_b < 8; ac_b++) { acl_field[ac_b] = 0; acl_care[ac_b] = 0; }
		ac_i = cmd_words_b[5];
		ac_b = 0;
		while (ac_b < 6 && cmd_buffer[ac_i]) {
			ac_nib = 0;
			if (!ishex(cmd_buffer[ac_i])) break;
			ac_nib = hexval(cmd_buffer[ac_i]);
			ac_i++;
			if (ishex(cmd_buffer[ac_i])) {
				ac_nib = (ac_nib << 4) | hexval(cmd_buffer[ac_i]);
				ac_i++;
			}
			acl_field[(5 - ac_b) / 2] |= ((uint16_t)ac_nib) << ((ac_b & 1) ? 0 : 8);
			acl_care[(5 - ac_b) / 2] = 0xffff;
			if (ac_b < 5 && cmd_buffer[ac_i] == ':') ac_i++;
			ac_b++;
		}
		if (ac_b != 6) {
			print_string("Bad MAC address\n");
			return;
		}
	} else if (cmd_words_len >= 5 && qc_cmp(4, "vlan") && cmd_words_len >= 6) {
		ac_tpl = ACL_TPL_VLAN;
		for (ac_b = 0; ac_b < 8; ac_b++) { acl_field[ac_b] = 0; acl_care[ac_b] = 0; }
		ac_i = cmd_words_b[5];
		ac_val = 0;
		while (isnumber(cmd_buffer[ac_i])) {
			ac_val = ac_val * 10 + (cmd_buffer[ac_i] - '0');
			if (ac_val > 4095) break;
			ac_i++;
		}
		if (ac_val > 4095 || ac_val == 0) {
			print_string("VLAN 1-4095\n");
			return;
		}
		// CTAG field (template 4, field 3): VID in the low 12 bits
		acl_field[3] = ac_val;
		acl_care[3] = 0x0fff;
	} else if (cmd_words_len >= 5 && qc_cmp(4, "ip") && cmd_words_len >= 6) {
		ac_tpl = ACL_TPL_IP;
		// Parse the destination IP (a.b.c.d) with an optional /prefix
		for (ac_b = 0; ac_b < 8; ac_b++) { acl_field[ac_b] = 0; acl_care[ac_b] = 0; }
		ac_i = cmd_words_b[5];
		ac_ipval = 0;
		for (ac_b = 0; ac_b < 4; ac_b++) {
			ac_val = 0;
			if (!isnumber(cmd_buffer[ac_i])) {
				print_string("Bad IP: missing octet\n");
				return;
			}
			while (isnumber(cmd_buffer[ac_i])) {
				ac_val = ac_val * 10 + (cmd_buffer[ac_i] - '0');
				if (ac_val > 255) {
					print_string("Bad IP: octet > 255\n");
					return;
				}
				ac_i++;
			}
			ac_ipval = (ac_ipval << 8) | ac_val;
			if (ac_b < 3 && cmd_buffer[ac_i++] != '.') {
				print_string("Bad IP: expected '.'\n");
				return;
			}
		}
		ac_prefix = 32;
		if (cmd_buffer[ac_i] == '/') {
			ac_i++;
			ac_prefix = 0;
			while (isnumber(cmd_buffer[ac_i])) {
				ac_prefix = ac_prefix * 10 + (cmd_buffer[ac_i] - '0');
				ac_i++;
			}
			if (ac_prefix > 32) {
				print_string("Prefix 0-32\n");
				return;
			}
		} else if (cmd_buffer[ac_i] != '\0' && cmd_buffer[ac_i] != ' ') {
			print_string("Bad IP: trailing chars\n");
			return;
		}
		// DIP: field[2] = low 16 bits, field[3] = high 16 bits.  The
		// care mask must land in the high word for short prefixes.
		acl_field[2] = ac_ipval & 0xffff;
		acl_field[3] = (ac_ipval >> 16) & 0xffff;
		if (ac_prefix == 0) {
			acl_care[2] = 0;
			acl_care[3] = 0;
		} else if (ac_prefix < 16) {
			acl_care[3] = (uint16_t)(0xffffu << (16 - ac_prefix));
			acl_care[2] = 0;
		} else if (ac_prefix == 16) {
			acl_care[3] = 0xffff;
			acl_care[2] = 0;
		} else {
			acl_care[3] = 0xffff;
			acl_care[2] = (uint16_t)(0xffffu << (32 - ac_prefix));
		}
	} else {
		print_string("Usage: acl add <port> <permit|deny> [mac <aa:bb:cc:dd:ee:ff> | vlan <id> | ip <addr>[/<prefix>]]\n");
		return;
	}

	acl_rule_add(ac_port, ac_action, ac_tpl);
}
