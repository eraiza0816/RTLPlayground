/*
 * "commit": persist the configuration.
 *
 * The firmware has no separate running-config store: a command that changes
 * something takes effect immediately, and the startup config in flash is only
 * read at boot.  Commit therefore merges the commands issued since boot into
 * the stored configuration and writes the result back.
 *
 * Lines are merged by key (first word, plus the object index for per-object
 * commands) so a later setting replaces the earlier one instead of piling up.
 *
 * All scratch lives in xdata: internal RAM is full, so a file-scope buffer is
 * cheaper there than a function local the linker has to place in DSEG.
 */
#pragma codeseg BANK3

#include "rtl837x_common.h"
#include "rtl837x_flash.h"
#include "cmd_parser.h"

extern __xdata uint8_t flash_buf[FLASH_BUF_SIZE];
extern __xdata struct flash_region_t flash_region;
uint8_t cmd_compare(uint8_t start, __code const uint8_t *cmd);

#define CFG_KEY_MAX 24

static __xdata char cfg_in[CONFIG_LEN];
static __xdata char cfg_out[CONFIG_LEN];
static __xdata uint16_t cfg_out_len;
static __xdata uint16_t cfg_i;
static __xdata uint16_t cfg_off;
static __xdata uint8_t cfg_ok;

static __xdata char c_stp[] = "stp";
static __xdata char c_port[] = "port";
static __xdata char c_lag[] = "lag";
static __xdata char c_name[] = "name";
static __xdata char c_lldp[] = "lldp";

/* Tokenizer scratch */
static __xdata const char * __xdata cfg_pa;
static __xdata const char * __xdata cfg_pb;
static __xdata char cfg_ta[CFG_KEY_MAX], cfg_tb[CFG_KEY_MAX];
static __xdata char cfg_ua[CFG_KEY_MAX], cfg_ub[CFG_KEY_MAX];
static __xdata char cfg_va[CFG_KEY_MAX], cfg_vb[CFG_KEY_MAX];
static __xdata char * __xdata cfg_p;
static __xdata char * __xdata cfg_end;
static __xdata char * __xdata cfg_lp;
static __xdata char * __xdata cfg_le;
static __xdata char * __xdata cfg_pend;
static __xdata uint16_t cfg_len16, cfg_chunk;
static __xdata uint8_t cfg_drop, cfg_n, cfg_i8;
static __xdata uint8_t cfg_oka, cfg_okb, cfg_sa, cfg_sb;

/* strcmp() in this codebase compares xdata against code; compare two xdata
 * strings here. */
static uint8_t cfg_streq(const __xdata char *a, const __xdata char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return !*a && !*b;
}

/* Read the next space separated token into tok; 0 at the end of the line. */
static uint8_t cfg_tok(const __xdata char **p, __xdata char *tok)
{
	cfg_n = 0;
	while (**p == ' ')
		(*p)++;
	if (!**p)
		return 0;
	while (**p && **p != ' ') {
		if (cfg_n < CFG_KEY_MAX - 1)
			tok[cfg_n++] = **p;
		(*p)++;
	}
	tok[cfg_n] = 0;
	return 1;
}

static __code char * __code cfg_indexed_names[] = {
	"vlan", "pvid", "mtu", "lag", "isolate", "storm", "port", 0
};

static uint8_t cfg_indexed(const __xdata char *w)
{
	for (cfg_i8 = 0; cfg_indexed_names[cfg_i8]; cfg_i8++)
		if (!strcmp((__xdata const uint8_t *)w,
			    (__code const uint8_t *)cfg_indexed_names[cfg_i8]))
			return 1;
	return 0;
}

/* Would the two lines set the same thing? */
static uint8_t cfg_same_key(void)
{
	if (!cfg_tok(&cfg_pa, cfg_ta) || !cfg_tok(&cfg_pb, cfg_tb))
		return 0;
	if (!cfg_streq(cfg_ta, cfg_tb))
		return 0;

	if (cfg_streq(cfg_ta, c_stp)) {		/* stp <sub> [port|lag N] */
		if (!cfg_tok(&cfg_pa, cfg_ua) || !cfg_tok(&cfg_pb, cfg_ub))
			return 0;
		if (!cfg_streq(cfg_ua, cfg_ub))
			return 0;
		if (cfg_streq(cfg_ua, c_port) || cfg_streq(cfg_ua, c_lag)) {
			if (!cfg_tok(&cfg_pa, cfg_ua) || !cfg_tok(&cfg_pb, cfg_ub))
				return 0;
			if (!cfg_streq(cfg_ua, cfg_ub))
				return 0;
		}
		return 1;
	}

	if (!cfg_indexed(cfg_ta))
		return 1;			/* the first word is the key */

	if (!cfg_tok(&cfg_pa, cfg_ua) || !cfg_tok(&cfg_pb, cfg_ub))
		return 0;
	if (!cfg_streq(cfg_ua, cfg_ub))
		return 0;

	if (cfg_streq(cfg_ta, c_port)) {
		/* port N name / port N lldp are independent of the rest */
		cfg_oka = cfg_tok(&cfg_pa, cfg_va);
		cfg_okb = cfg_tok(&cfg_pb, cfg_vb);
		cfg_sa = cfg_oka && (cfg_streq(cfg_va, c_name) || cfg_streq(cfg_va, c_lldp));
		cfg_sb = cfg_okb && (cfg_streq(cfg_vb, c_name) || cfg_streq(cfg_vb, c_lldp));
		if (cfg_sa || cfg_sb) {
			if (!cfg_sa || !cfg_sb || !cfg_streq(cfg_va, cfg_vb))
				return 0;
		}
	}
	return 1;
}

static __xdata const char * __xdata cfg_lptr;
static __xdata uint16_t cfg_llen;

static void cfg_put(void)
{
	if (cfg_out_len + cfg_llen + 1 >= CONFIG_LEN) {
		cfg_ok = 0;
		return;
	}
	for (cfg_i = 0; cfg_i < cfg_llen; cfg_i++)
		cfg_out[cfg_out_len++] = cfg_lptr[cfg_i];
	cfg_out[cfg_out_len++] = '\n';
}

/* A pre-shared key in the configuration text must not be echoed. */
static uint8_t cfg_is_psk_line(__xdata char *p)
{
	__code const char *k = "preshared_key";
	__xdata uint8_t i;

	for (i = 0; k[i]; i++)
		if (p[i] != k[i])
			break;
	if (!k[i] && (p[i] == ' ' || p[i] == '\n' || p[i] == 0))
		return 1;
	return p[0] == 'p' && p[1] == 's' && p[2] == 'k'
	       && (p[3] == ' ' || p[3] == '\n' || p[3] == 0);
}

static __code const char cfg_hex[] = "0123456789abcdef";

/* The key is appended once, from the live value: the stored lines are
 * history (set/clear, old keys) and must not accumulate in the config. */
static void cfg_put_psk(void)
{
	__xdata uint8_t i;
	__xdata uint8_t set = 0;
	__code const char *prefix = "preshared_key ";

	for (i = 0; i < 32; i++)
		set |= preshared_key[i];
	if (!set)
		return;
	if (cfg_out_len + 14 + 64 + 1 >= CONFIG_LEN) {
		cfg_ok = 0;
		return;
	}
	for (i = 0; i < 14; i++)
		cfg_out[cfg_out_len++] = prefix[i];
	for (i = 0; i < 32; i++) {
		cfg_out[cfg_out_len++] = cfg_hex[preshared_key[i] >> 4];
		cfg_out[cfg_out_len++] = cfg_hex[preshared_key[i] & 0x0f];
	}
	cfg_out[cfg_out_len++] = '\n';
}

/* Merge the startup config and the pending commands into cfg_out. */
static uint8_t cfg_build(void)
{
	cfg_p = cfg_in;
	cfg_pend = cfg_log;

	cfg_out_len = 0;
	cfg_ok = 1;

	while (*cfg_p && cfg_ok) {
		cfg_end = cfg_p;
		cfg_drop = 0;

		while (*cfg_end && *cfg_end != '\n' && *cfg_end != '\r')
			cfg_end++;
		cfg_len16 = (uint16_t)(cfg_end - cfg_p);
		while (*cfg_end == '\n' || *cfg_end == '\r')
			cfg_end++;

		if (cfg_is_psk_line(cfg_p)) {
			cfg_p = cfg_end;
			continue;
		}

		if (cfg_len16) {
			cfg_lp = cfg_pend;
			while (*cfg_lp) {
				cfg_le = cfg_lp;
				while (*cfg_le && *cfg_le != '\n')
					cfg_le++;
				/* cfg_same_key() reads the two lines from here. */
				cfg_pa = cfg_p;
				cfg_pb = cfg_lp;
				if (cfg_le > cfg_lp && cfg_same_key()) {
					cfg_drop = 1;
					break;
				}
				cfg_lp = (*cfg_le) ? cfg_le + 1 : cfg_le;
			}
			if (!cfg_drop) {
				cfg_lptr = cfg_p;
				cfg_llen = cfg_len16;
				cfg_put();
			}
		}
		cfg_p = cfg_end;
	}

	while (*cfg_pend && cfg_ok) {
		cfg_le = cfg_pend;
		while (*cfg_le && *cfg_le != '\n')
			cfg_le++;
		if (cfg_le > cfg_pend && !cfg_is_psk_line(cfg_pend)) {
			cfg_lptr = cfg_pend;
			cfg_llen = (uint16_t)(cfg_le - cfg_pend);
			cfg_put();
		}
		cfg_pend = (*cfg_le) ? cfg_le + 1 : cfg_le;
	}

	if (cfg_ok)
		cfg_put_psk();
	cfg_out[cfg_out_len] = 0;
	return cfg_ok;
}

static void cfg_read_startup(void)
{
	for (cfg_off = 0; cfg_off < CONFIG_LEN; cfg_off += FLASH_BUF_SIZE) {
		flash_region.addr = CONFIG_START + cfg_off;
		flash_region.len = FLASH_BUF_SIZE;
		flash_read_bulk(flash_buf);
		for (cfg_i = 0; cfg_i < FLASH_BUF_SIZE && cfg_off + cfg_i < CONFIG_LEN; cfg_i++)
			cfg_in[cfg_off + cfg_i] = flash_buf[cfg_i];
	}
	cfg_in[CONFIG_LEN - 1] = 0;
}

void parse_commit(void) __banked
{
	cfg_read_startup();

	if (!cfg_build()) {
		print_string("Error: configuration too large for one sector\n");
		return;
	}

	flash_region.addr = CONFIG_START;
	flash_sector_erase();
	for (cfg_off = 0; cfg_off < cfg_out_len; cfg_off += FLASH_PAGE_SIZE) {
		cfg_chunk = cfg_out_len - cfg_off;
		if (cfg_chunk > FLASH_PAGE_SIZE)
			cfg_chunk = FLASH_PAGE_SIZE;
		flash_region.addr = CONFIG_START + cfg_off;
		flash_region.len = cfg_chunk;
		flash_write_bytes((__xdata uint8_t *)cfg_out + cfg_off);
	}
	/* A NUL after the last line so the reader stops here. */
	cfg_out[0] = 0;
	flash_region.addr = CONFIG_START + cfg_out_len;
	flash_region.len = 1;
	flash_write_bytes((__xdata uint8_t *)cfg_out);

	cfg_log_len = 0;
	print_string("Configuration saved ("); itoa_short(cfg_out_len);
	print_string(" bytes)\n");
}

static void print_cfg_masked(__xdata char *p)
{
	__xdata char *e;

	while (*p) {
		e = p;
		while (*e && *e != '\n')
			e++;
		if (cfg_is_psk_line(p)) {
			print_string("preshared_key ********\n");
		} else {
			while (p < e)
				write_char(*p++);
			if (*e == '\n')
				write_char('\n');
		}
		p = (*e) ? e + 1 : e;
	}
}

void show_running_config(void) __banked
{
	cfg_read_startup();
	if (cfg_build())
		print_cfg_masked(cfg_out);
}

void show_startup_config(void) __banked
{
	cfg_read_startup();
	print_cfg_masked(cfg_in);
}

void parse_show(void) __banked
{
	if (cmd_compare(1, "running-config")) {
		show_running_config();
	} else if (cmd_compare(1, "startup-config")) {
		show_startup_config();
	} else {
		print_string("Usage: show running-config|startup-config\n");
	}
}
