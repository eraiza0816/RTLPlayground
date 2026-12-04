/*
 * stubs_extra.c — additional firmware symbols the table tests pull in
 * through httpd/page_impl.c (SFP editor, ping, LLDP, QoS/ACL, PSK).
 * They are plain data/stub functions: the tests exercise the table
 * builders, not these features.
 */
#include "sdcc_shim.h"
#include <stdint.h>
#include "rtl837x_common.h"
#include "rtl837x_acl.h"
#include "ping.h"

__xdata uint8_t preshared_key[32];
__xdata uint32_t service_seconds;

__xdata struct lldp_json_view lldp_json;

__xdata uint8_t ping_state;
__xdata uint8_t ping_dst[4];
__xdata uint8_t ping_sent;
__xdata uint8_t ping_rcvd;
__xdata uint16_t ping_min_rtt;
__xdata uint16_t ping_max_rtt;
__xdata uint16_t ping_sum_rtt;

__xdata uint8_t qos_mode;
__xdata uint8_t qos_pcp_map[8];
__xdata uint8_t qos_dscp_map[64];

__xdata struct acl_json_rule acl_json_data;

uint8_t acl_rule_json_get(__xdata uint8_t idx) __banked
{
	(void)idx;
	return 0;
}

uint8_t lldp_neighbor_get(__xdata uint8_t n) __banked
{
	(void)n;
	return 0;
}

int8_t sfp_slot_sds(uint8_t slot)
{
	return (int8_t)(slot - 1);
}

uint8_t uip_arp_entry_next(__xdata uint8_t * __xdata ip, __xdata uint8_t * __xdata mac,
			   __xdata uint8_t * __xdata age) __banked
{
	(void)ip;
	(void)mac;
	(void)age;
	return 0;
}

void send_bad_request(void)
{
}
