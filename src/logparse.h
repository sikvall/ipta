/**********************************************************************
 * logparse.h
 *
 * Anders "Ichimusai" Sikvall
 * anders@sikvall.se
 *
 * This header file is part of the ipta package and is maintained by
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

#ifndef LOGPARSE_H
#define LOGPARSE_H

#include <stdint.h>
#include <time.h>

struct ipt_packet {
	time_t timestamp;      /* Parsed Unix timestamp (0 if unavailable) */
	char time_str[16];     /* HH:MM:SS from syslog line or wall clock */
	char action[32];
	char if_in[32];
	char if_out[32];
	char mac[64];
	char src_ip[64];
	char dst_ip[64];
	char proto[16];
	int src_port;
	int dst_port;
	uint32_t src_ip_u32;   /* Host byte order IPv4, 0 if unavailable */
	uint32_t dst_ip_u32;   /* Host byte order IPv4, 0 if unavailable */
};

/* Parse a single syslog line for an iptables "IPT: " record.
 * ref_time is used as the reference clock for yearless syslog timestamps
 * (RFC 3164) and fallback wall-clock formatting (0 uses time(NULL)).
 * Returns 1 if parsed successfully, 0 if the line is not an IPT record. */
int parse_ipt_line_at(const char *line, struct ipt_packet *pkt, time_t ref_time);

/* Convenience wrapper calling parse_ipt_line_at(line, pkt, time(NULL)). */
int parse_ipt_line(const char *line, struct ipt_packet *pkt);

#endif /* LOGPARSE_H */
