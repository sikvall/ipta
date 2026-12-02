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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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

/* Convert civil date (YYYY-MM-DD) to days since Unix epoch (1970-01-01). */
static int64_t days_from_civil(int y, int m, int d)
{
	int era;
	unsigned yoe, doy, doe;

	y -= (m <= 2);
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = (unsigned)(y - era * 400);
	doy = (153u * (unsigned)(m + (m > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)d - 1u;
	doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
	return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

static int parse_2digits(const char *s)
{
	if (!isdigit((unsigned char)s[0]) || !isdigit((unsigned char)s[1]))
		return -1;
	return (s[0] - '0') * 10 + (s[1] - '0');
}

static int parse_4digits(const char *s)
{
	int hi = parse_2digits(s);
	int lo = (hi >= 0) ? parse_2digits(s + 2) : -1;

	if (hi < 0 || lo < 0)
		return -1;
	return hi * 100 + lo;
}

static int parse_hms(const char *s, const char *end, int *hh, int *mi, int *ss)
{
	int h, m, sec;

	if (end - s < 8 || s[2] != ':' || s[5] != ':')
		return 0;
	h = parse_2digits(s);
	m = parse_2digits(s + 3);
	sec = parse_2digits(s + 6);
	if (h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 60)
		return 0;
	*hh = h;
	*mi = m;
	*ss = sec;
	return 1;
}

static int parse_month_3(const char *s, const char *end)
{
	static const char *const months[12] = {
		"Jan", "Feb", "Mar", "Apr", "May", "Jun",
		"Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
	};
	int i;

	if (end - s < 3)
		return -1;
	for (i = 0; i < 12; i++) {
		if (strncasecmp(s, months[i], 3) == 0)
			return i;
	}
	return -1;
}

static int is_weekday_3(const char *s, const char *end)
{
	static const char *const days[7] = {
		"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
	};
	int i;

	if (end - s < 3)
		return 0;
	for (i = 0; i < 7; i++) {
		if (strncasecmp(s, days[i], 3) == 0)
			return 1;
	}
	return 0;
}

/* Try parsing ISO-8601 / RFC 3339 / RFC 5424 timestamp at p:
 * YYYY-MM-DD[T| ]HH:MM:SS[.frac][Z|+HH[:MM]|-HH[:MM]] */
static int parse_iso_timestamp(const char *p, const char *ipt_pos,
			       char *time_out, size_t time_out_size, time_t *ts_out)
{
	int year, mon, day, hh, mi, ss;
	const char *cur;

	if (ipt_pos - p < 19)
		return 0;
	if (p[4] != '-' || p[7] != '-' ||
	    (p[10] != 'T' && p[10] != 't' && p[10] != ' '))
		return 0;

	year = parse_4digits(p);
	mon = parse_2digits(p + 5);
	day = parse_2digits(p + 8);
	if (year < 1970 || mon < 1 || mon > 12 || day < 1 || day > 31)
		return 0;
	if (!parse_hms(p + 11, ipt_pos, &hh, &mi, &ss))
		return 0;

	copy_token(time_out, time_out_size, p + 11, 8);
	cur = p + 19;

	/* Skip optional fractional seconds (.123456 or ,123) */
	if (cur < ipt_pos && (*cur == '.' || *cur == ',')) {
		cur++;
		while (cur < ipt_pos && isdigit((unsigned char)*cur))
			cur++;
	}

	/* Explicit UTC ('Z') */
	if (cur < ipt_pos && (*cur == 'Z' || *cur == 'z')) {
		int64_t days = days_from_civil(year, mon, day);
		int64_t epoch = days * 86400 + (int64_t)hh * 3600 + (int64_t)mi * 60 + ss;
		*ts_out = (time_t)epoch;
		return 1;
	}

	/* Explicit numeric timezone offset (+/-HH[:MM]) */
	if (cur < ipt_pos && (*cur == '+' || *cur == '-')) {
		int sign = (*cur == '-') ? -1 : 1;
		int tz_hh;
		int tz_mm = 0;

		cur++;
		if (ipt_pos - cur >= 2) {
			tz_hh = parse_2digits(cur);
			if (tz_hh >= 0 && tz_hh <= 23) {
				cur += 2;
				if (cur < ipt_pos && *cur == ':')
					cur++;
				if (ipt_pos - cur >= 2 &&
				    isdigit((unsigned char)cur[0]) &&
				    isdigit((unsigned char)cur[1])) {
					int parsed_mm = parse_2digits(cur);
					if (parsed_mm >= 0 && parsed_mm <= 59)
						tz_mm = parsed_mm;
				}
				{
					int64_t days = days_from_civil(year, mon, day);
					int64_t tz_off = (int64_t)sign * ((int64_t)tz_hh * 3600 + (int64_t)tz_mm * 60);
					int64_t epoch = days * 86400 + (int64_t)hh * 3600 + (int64_t)mi * 60 + ss - tz_off;
					*ts_out = (time_t)epoch;
					return 1;
				}
			}
		}
	}

	/* No timezone designator: interpret in local timezone */
	{
		struct tm tm_val;
		time_t t;

		memset(&tm_val, 0, sizeof(tm_val));
		tm_val.tm_year = year - 1900;
		tm_val.tm_mon = mon - 1;
		tm_val.tm_mday = day;
		tm_val.tm_hour = hh;
		tm_val.tm_min = mi;
		tm_val.tm_sec = ss;
		tm_val.tm_isdst = -1;
		t = mktime(&tm_val);
		*ts_out = (t != (time_t)-1) ? t : 0;
	}
	return 1;
}

/* Try parsing RFC 3164 ("May  4 06:35:08") or ctime/dmesg -T ("[Wed Dec  2 23:01:59 2026]"). */
static int parse_bsd_timestamp(const char *p, const char *ipt_pos, time_t ref_time,
			       char *time_out, size_t time_out_size, time_t *ts_out)
{
	const char *cur = p;
	int has_weekday = 0;
	int mon, day, hh, mi, ss;
	int explicit_year = -1;

	if (cur < ipt_pos && *cur == '[')
		cur++;
	while (cur < ipt_pos && *cur == ' ')
		cur++;

	if (is_weekday_3(cur, ipt_pos) && cur + 3 < ipt_pos && cur[3] == ' ') {
		has_weekday = 1;
		cur += 4;
		while (cur < ipt_pos && *cur == ' ')
			cur++;
	}

	mon = parse_month_3(cur, ipt_pos);
	if (mon < 0 || cur + 3 >= ipt_pos || cur[3] != ' ')
		return 0;
	cur += 4;
	while (cur < ipt_pos && *cur == ' ')
		cur++;

	if (cur >= ipt_pos || !isdigit((unsigned char)*cur))
		return 0;
	day = *cur - '0';
	cur++;
	if (cur < ipt_pos && isdigit((unsigned char)*cur)) {
		day = day * 10 + (*cur - '0');
		cur++;
	}
	if (day < 1 || day > 31 || cur >= ipt_pos || *cur != ' ')
		return 0;
	while (cur < ipt_pos && *cur == ' ')
		cur++;

	if (!parse_hms(cur, ipt_pos, &hh, &mi, &ss))
		return 0;

	copy_token(time_out, time_out_size, cur, 8);
	cur += 8;

	/* Optional 4-digit year after HH:MM:SS when ctime/weekday format is present */
	if (has_weekday && cur < ipt_pos && *cur == ' ') {
		while (cur < ipt_pos && *cur == ' ')
			cur++;
		if (ipt_pos - cur >= 4) {
			int y = parse_4digits(cur);
			if (y >= 1970 && (cur + 4 == ipt_pos || !isdigit((unsigned char)cur[4])))
				explicit_year = y;
		}
	}

	{
		struct tm ref_tm;
		struct tm tm_val;
		int year;
		time_t t;

		if (explicit_year > 0) {
			year = explicit_year - 1900;
		} else {
			if (!localtime_r(&ref_time, &ref_tm))
				return 1;
			year = ref_tm.tm_year;
		}

		memset(&tm_val, 0, sizeof(tm_val));
		tm_val.tm_year = year;
		tm_val.tm_mon = mon;
		tm_val.tm_mday = day;
		tm_val.tm_hour = hh;
		tm_val.tm_min = mi;
		tm_val.tm_sec = ss;
		tm_val.tm_isdst = -1;
		t = mktime(&tm_val);

		/* Handle New Year rollover for yearless RFC 3164 logs (e.g. Dec 31 read on Jan 1) */
		if (explicit_year < 0 && t != (time_t)-1 && t > ref_time + 86400) {
			memset(&tm_val, 0, sizeof(tm_val));
			tm_val.tm_year = year - 1;
			tm_val.tm_mon = mon;
			tm_val.tm_mday = day;
			tm_val.tm_hour = hh;
			tm_val.tm_min = mi;
			tm_val.tm_sec = ss;
			tm_val.tm_isdst = -1;
			t = mktime(&tm_val);
		}

		*ts_out = (t != (time_t)-1) ? t : 0;
	}
	return 1;
}

/* Extract HH:MM:SS and Unix timestamp from syslog prefix before "IPT: ". */
static int extract_syslog_timestamp(const char *line, const char *ipt_pos, time_t ref_time,
				    char *time_out, size_t time_out_size, time_t *ts_out)
{
	const char *p = line;
	const char *q;

	*ts_out = 0;

	while (p < ipt_pos && (*p == ' ' || *p == '\t'))
		p++;

	/* Skip optional syslog <PRI> and optional RFC 5424 version digit */
	if (p < ipt_pos && *p == '<') {
		q = p + 1;
		while (q < ipt_pos && isdigit((unsigned char)*q))
			q++;
		if (q < ipt_pos && *q == '>') {
			p = q + 1;
			if (p + 1 < ipt_pos && isdigit((unsigned char)p[0]) && p[1] == ' ')
				p += 2;
			while (p < ipt_pos && (*p == ' ' || *p == '\t'))
				p++;
		}
	}

	if (parse_iso_timestamp(p, ipt_pos, time_out, time_out_size, ts_out))
		return 1;
	if (parse_bsd_timestamp(p, ipt_pos, ref_time, time_out, time_out_size, ts_out))
		return 1;

	/* Fallback scan for embedded ISO timestamp or bare HH:MM:SS before IPT: */
	for (q = p; q + 8 <= ipt_pos; q++) {
		int hh, mi, ss;

		if (isdigit((unsigned char)q[0]) && ipt_pos - q >= 19 && q[4] == '-' &&
		    parse_iso_timestamp(q, ipt_pos, time_out, time_out_size, ts_out))
			return 1;

		if (parse_hms(q, ipt_pos, &hh, &mi, &ss)) {
			struct tm ref_tm;

			copy_token(time_out, time_out_size, q, 8);
			if (localtime_r(&ref_time, &ref_tm)) {
				struct tm tm_val = ref_tm;
				time_t t;

				tm_val.tm_hour = hh;
				tm_val.tm_min = mi;
				tm_val.tm_sec = ss;
				tm_val.tm_isdst = -1;
				t = mktime(&tm_val);
				if (t != (time_t)-1 && t > ref_time + 3600) {
					tm_val = ref_tm;
					tm_val.tm_mday -= 1;
					tm_val.tm_hour = hh;
					tm_val.tm_min = mi;
					tm_val.tm_sec = ss;
					tm_val.tm_isdst = -1;
					t = mktime(&tm_val);
				}
				if (t != (time_t)-1)
					*ts_out = t;
			}
			return 1;
		}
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

int parse_ipt_line_at(const char *line, struct ipt_packet *pkt, time_t ref_time)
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

	if (ref_time <= 0)
		ref_time = time(NULL);

	if (!extract_syslog_timestamp(line, ipt_pos, ref_time,
				      pkt->time_str, sizeof(pkt->time_str),
				      &pkt->timestamp)) {
		struct tm tm_now;
		if (localtime_r(&ref_time, &tm_now)) {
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

int parse_ipt_line(const char *line, struct ipt_packet *pkt)
{
	return parse_ipt_line_at(line, pkt, time(NULL));
}
