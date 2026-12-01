/**********************************************************************
 * logparse.c
 *
 * Anders "Ichimusai" Sikvall
 * anders@sikvall.se
 *
 * This source file is part of the ipta package and is maintained by
 * the package owner, see http://ichimusai.org/ipta/ for more info
 * about this. Any changes, patches, diffs etc that you would like to
 * offer should be sent by email to ichi@ichimusai.org for review
 * before they will be applied to the main code base.
 *
 * As usual this software is offered "as is" and placed in the public
 * domain. You are free to copy, modify, spread and make use of this
 * software. For the terms and conditions for this software you should
 * refer to the "LICENCE" file in the source directory or run a
 * compiled binary with the "--licence" option which will display
 * the licence.
 *
 * Any modifications to this source MUST retain this header. You are
 * however allowed to add below your own changes and redistribute, as
 * long as you do not violate any terms and condition in the LICENCE.
 **********************************************************************/

#include <arpa/inet.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ipta.h"
#include "logparse.h"

static void copy_token(char *dst, size_t dst_size, const char *src, size_t len)
{
	if (dst_size == 0)
		return;
	if (len >= dst_size)
		len = dst_size - 1;
	memcpy(dst, src, len);
	dst[len] = '\0';
}

/* Extract HH:MM:SS from typical syslog prefix ("May  4 06:35:08 ...") or ISO8601. */
static int extract_syslog_time(const char *line, const char *ipt_pos, char *out, size_t out_size)
{
	const char *p = line;

	while (p + 8 <= ipt_pos) {
		if (isdigit((unsigned char)p[0]) && isdigit((unsigned char)p[1]) &&
		    p[2] == ':' &&
		    isdigit((unsigned char)p[3]) && isdigit((unsigned char)p[4]) &&
		    p[5] == ':' &&
		    isdigit((unsigned char)p[6]) && isdigit((unsigned char)p[7])) {
			copy_token(out, out_size, p, 8);
			return 1;
		}
		p++;
	}
	return 0;
}

static int parse_port_val(const char *s, size_t len)
{
	char buf[16];
	char *end = NULL;
	long v;

	if (len == 0 || len >= sizeof(buf))
		return 0;
	memcpy(buf, s, len);
	buf[len] = '\0';
	v = strtol(buf, &end, 10);
	if (end == buf || *end != '\0' || v < 0 || v > 65535)
		return 0;
	return (int)v;
}

int parse_ipt_line(const char *line, struct ipt_packet *pkt)
{
	const char *prefix = IPTA_LINE_PREFIX;
	size_t prefix_len = strlen(prefix);
	const char *ipt_pos;
	const char *p;
	struct in_addr addr;
	int first_token = 1;

	if (!line || !pkt)
		return 0;

	ipt_pos = strstr(line, prefix);
	if (!ipt_pos)
		return 0;
	if (ipt_pos != line && ipt_pos[-1] != ' ' && ipt_pos[-1] != '\t')
		return 0;

	memset(pkt, 0, sizeof(*pkt));

	if (!extract_syslog_time(line, ipt_pos, pkt->time_str, sizeof(pkt->time_str))) {
		time_t now = time(NULL);
		struct tm tm_now;
		if (localtime_r(&now, &tm_now)) {
			snprintf(pkt->time_str, sizeof(pkt->time_str), "%02d:%02d:%02d",
				 tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
		}
	}

	p = ipt_pos + prefix_len;
	while (*p && *p != '\r' && *p != '\n') {
		const char *tok_start;
		size_t tok_len;

		while (*p == ' ' || *p == '\t')
			p++;
		if (*p == '\0' || *p == '\r' || *p == '\n')
			break;

		tok_start = p;
		while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
			p++;
		tok_len = (size_t)(p - tok_start);

		if (first_token) {
			first_token = 0;
			if (tok_len > 7 && strncmp(tok_start, "ACTION=", 7) == 0) {
				copy_token(pkt->action, sizeof(pkt->action), tok_start + 7, tok_len - 7);
			} else {
				copy_token(pkt->action, sizeof(pkt->action), tok_start, tok_len);
			}
			continue;
		}

		if (tok_len >= 7 && strncmp(tok_start, "ACTION=", 7) == 0) {
			copy_token(pkt->action, sizeof(pkt->action), tok_start + 7, tok_len - 7);
		} else if (tok_len >= 3 && strncmp(tok_start, "IN=", 3) == 0) {
			copy_token(pkt->if_in, sizeof(pkt->if_in), tok_start + 3, tok_len - 3);
		} else if (tok_len >= 4 && strncmp(tok_start, "OUT=", 4) == 0) {
			copy_token(pkt->if_out, sizeof(pkt->if_out), tok_start + 4, tok_len - 4);
		} else if (tok_len >= 4 && strncmp(tok_start, "MAC=", 4) == 0) {
			copy_token(pkt->mac, sizeof(pkt->mac), tok_start + 4, tok_len - 4);
		} else if (tok_len >= 4 && strncmp(tok_start, "SRC=", 4) == 0) {
			copy_token(pkt->src_ip, sizeof(pkt->src_ip), tok_start + 4, tok_len - 4);
		} else if (tok_len >= 4 && strncmp(tok_start, "DST=", 4) == 0) {
			copy_token(pkt->dst_ip, sizeof(pkt->dst_ip), tok_start + 4, tok_len - 4);
		} else if (tok_len >= 6 && strncmp(tok_start, "PROTO=", 6) == 0) {
			copy_token(pkt->proto, sizeof(pkt->proto), tok_start + 6, tok_len - 6);
		} else if (tok_len >= 4 && strncmp(tok_start, "SPT=", 4) == 0) {
			pkt->src_port = parse_port_val(tok_start + 4, tok_len - 4);
		} else if (tok_len >= 4 && strncmp(tok_start, "DPT=", 4) == 0) {
			pkt->dst_port = parse_port_val(tok_start + 4, tok_len - 4);
		}
	}

	if (pkt->action[0] == '\0')
		return 0;

	if (pkt->src_ip[0] != '\0' && inet_pton(AF_INET, pkt->src_ip, &addr) == 1)
		pkt->src_ip_u32 = ntohl(addr.s_addr);
	if (pkt->dst_ip[0] != '\0' && inet_pton(AF_INET, pkt->dst_ip, &addr) == 1)
		pkt->dst_ip_u32 = ntohl(addr.s_addr);

	return 1;
}
