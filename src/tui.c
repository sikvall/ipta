/**********************************************************************
 * tui.c
 *
 * Interactive ncursesw live dashboard for ipta (-I / --interactive).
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
 * compiled binary with the "--licence" option which will display the
 * licence.
 *
 * Any modifications to this source MUST retain this header. You are
 * however allowed to add below your own changes and redistribute, as
 * long as you do not violate any terms and condition in the LICENCE.
 **********************************************************************/

#include <stdio.h>
#include "ipta.h"

#ifndef HAVE_NCURSESW

int tui_run(const char *filename, struct ipta_flags *flags, struct ipta_db_info *dnsdb)
{
	(void)filename;
	(void)flags;
	(void)dnsdb;
	fprintf(stderr,
		"! Error: interactive mode (-I / --interactive) requires ncursesw support.\n"
		"  Install libncurses-dev (or ncurses-devel) and rebuild with:\n"
		"    ./configure --enable-tui && make\n");
	return RETVAL_ERROR;
}

#else /* HAVE_NCURSESW */

#include <arpa/inet.h>
#include <errno.h>
#include <langinfo.h>
#include <libgen.h>
#include <locale.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if defined(__has_include)
#  if __has_include(<ncursesw/ncurses.h>)
#    include <ncursesw/ncurses.h>
#  else
#    include <ncurses.h>
#  endif
#else
#  include <ncursesw/ncurses.h>
#endif

#include "logparse.h"

/* Bounded hash-table & buffer capacities */
#define IP_HASH_CAP        32768
#define IP_MAX_ENTRIES     16384
#define PORT_HASH_CAP      8192
#define PORT_MAX_ENTRIES   4096
#define SUBNET_HASH_CAP    16384
#define SUBNET_MAX_ENTRIES 8192
#define SMALL_TABLE_CAP    64
#define STREAM_CAP         512
#define RATE_WINDOW_SECS   900
#define SPARK_MAX_WIDTH    60
#define SEEN_PORTS_CAP     32
#define SEEN_SRCS_CAP      32
#define RDNS_QUEUE_CAP     512

/* Color pair IDs */
#define CP_HEADER  1
#define CP_BORDER  2
#define CP_DROP    3
#define CP_INVALID 4
#define CP_CBLK    5
#define CP_ACCEPT  6
#define CP_BAR     7
#define CP_PAUSED  8
#define CP_DIM     9

enum tui_view {
	VIEW_OVERVIEW = 1,
	VIEW_SCANNERS = 2,
	VIEW_BREAKDOWN = 3,
	VIEW_STREAM = 4
};

enum ip_sort_mode {
	SORT_DENIED = 0,
	SORT_TOTAL = 1,
	SORT_PORTS = 2,
	SORT_RECENT = 3,
	SORT_MODE_COUNT = 4
};

enum rdns_status {
	RDNS_NONE = 0,
	RDNS_QUEUED = 1,
	RDNS_RESOLVED = 2,
	RDNS_FAILED = 3
};

struct ip_entry {
	int used;
	uint32_t ip;
	char ip_str[16];
	char host[HOSTNAME_MAX_LEN];
	int rdns_state;
	unsigned long total_hits;
	unsigned long denied_hits;
	uint16_t seen_ports[SEEN_PORTS_CAP];
	unsigned int unique_ports;
	int ports_capped;
	char last_action[32];
	time_t last_seen;
};

struct port_entry {
	int used;
	uint16_t port;
	char proto[16];
	char action[32];
	unsigned long hits;
	uint32_t seen_srcs[SEEN_SRCS_CAP];
	unsigned int unique_srcs;
	int srcs_capped;
};

struct subnet_entry {
	int used;
	uint32_t net24;
	char cidr[24];
	unsigned long total_hits;
	unsigned long denied_hits;
	unsigned int unique_ips;
};

struct small_bucket {
	char name[32];
	unsigned long hits;
	unsigned long denied_hits;
};

struct rdns_req {
	uint32_t ip;
	char ip_str[16];
};

struct rdns_res {
	uint32_t ip;
	int ok;
	char host[HOSTNAME_MAX_LEN];
};

struct tui_state {
	const char *filename;
	FILE *logfile;
	ino_t file_ino;
	dev_t file_dev;
	int inotify_fd;
	int watch_dir_wd;

	int use_utf8;
	int use_color;
	enum tui_view view;
	enum ip_sort_mode sort_mode;
	int paused;
	int show_help;
	int filter_no_lo;
	int filter_no_accept;
	int rdns_enabled;
	int stream_scroll;

	time_t start_time;
	unsigned long total_packets;
	unsigned long denied_packets;
	unsigned long accept_packets;
	unsigned long invalid_packets;
	unsigned long drop_packets;
	unsigned long cblk_packets;
	unsigned long other_denied_packets;

	uint32_t rate_counts[RATE_WINDOW_SECS];
	time_t rate_secs[RATE_WINDOW_SECS];

	struct ip_entry *ips;
	unsigned int ip_count;

	struct port_entry *ports;
	unsigned int port_count;

	struct subnet_entry *subnets;
	unsigned int subnet_count;

	struct small_bucket actions[SMALL_TABLE_CAP];
	unsigned int action_count;

	struct small_bucket protos[SMALL_TABLE_CAP];
	unsigned int proto_count;

	struct small_bucket ifaces[SMALL_TABLE_CAP];
	unsigned int iface_count;

	struct ipt_packet stream[STREAM_CAP];
	unsigned int stream_head;
	unsigned int stream_count;

	/* Background rDNS resolver (main thread <-> worker queues) */
	pthread_mutex_t dns_mu;
	pthread_cond_t dns_cv;
	pthread_t dns_thread;
	int dns_thread_started;
	int dns_stop;

	struct rdns_req dns_req_q[RDNS_QUEUE_CAP];
	unsigned int dns_req_head;
	unsigned int dns_req_tail;
	unsigned int dns_req_count;

	struct rdns_res dns_res_q[RDNS_QUEUE_CAP];
	unsigned int dns_res_head;
	unsigned int dns_res_tail;
	unsigned int dns_res_count;
};

static volatile sig_atomic_t g_tui_quit = 0;

static void handle_signal(int sig)
{
	(void)sig;
	g_tui_quit = 1;
}

static uint32_t hash_u32(uint32_t x)
{
	x = ((x >> 16) ^ x) * 0x45d9f3bu;
	x = ((x >> 16) ^ x) * 0x45d9f3bu;
	x = (x >> 16) ^ x;
	return x;
}

static uint32_t hash_port_key(uint16_t port, const char *proto, const char *action)
{
	uint32_t h = 2166136261u ^ (uint32_t)port;
	h *= 16777619u;
	for (; *proto; proto++) {
		h ^= (unsigned char)*proto;
		h *= 16777619u;
	}
	h ^= 0xffu;
	h *= 16777619u;
	for (; *action; action++) {
		h ^= (unsigned char)*action;
		h *= 16777619u;
	}
	return h;
}

/* ---------- Background rDNS worker ---------- */

static void *rdns_worker_fn(void *arg)
{
	struct tui_state *st = (struct tui_state *)arg;

	pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, NULL);
	pthread_setcanceltype(PTHREAD_CANCEL_DEFERRED, NULL);

	for (;;) {
		struct rdns_req req;
		struct sockaddr_in sa;
		char host[NI_MAXHOST];
		char serv[NI_MAXSERV];
		int ok = 0;

		pthread_mutex_lock(&st->dns_mu);
		while (!st->dns_stop && st->dns_req_count == 0) {
			pthread_cond_wait(&st->dns_cv, &st->dns_mu);
		}
		if (st->dns_stop) {
			pthread_mutex_unlock(&st->dns_mu);
			break;
		}
		req = st->dns_req_q[st->dns_req_head];
		st->dns_req_head = (st->dns_req_head + 1) % RDNS_QUEUE_CAP;
		st->dns_req_count--;
		pthread_mutex_unlock(&st->dns_mu);

		memset(&sa, 0, sizeof(sa));
		sa.sin_family = AF_INET;
		sa.sin_addr.s_addr = htonl(req.ip);
		host[0] = '\0';

		if (getnameinfo((struct sockaddr *)&sa, sizeof(sa),
				host, sizeof(host), serv, sizeof(serv),
				NI_NUMERICSERV | NI_NAMEREQD) == 0 && host[0] != '\0') {
			ok = 1;
		}

		pthread_mutex_lock(&st->dns_mu);
		if (st->dns_res_count < RDNS_QUEUE_CAP) {
			struct rdns_res *res = &st->dns_res_q[st->dns_res_tail];
			res->ip = req.ip;
			res->ok = ok;
			snprintf(res->host, sizeof(res->host), "%s", ok ? host : "");
			st->dns_res_tail = (st->dns_res_tail + 1) % RDNS_QUEUE_CAP;
			st->dns_res_count++;
		}
		pthread_mutex_unlock(&st->dns_mu);
	}
	return NULL;
}

static void rdns_ensure_started(struct tui_state *st)
{
	if (!st->dns_thread_started) {
		st->dns_stop = 0;
		if (pthread_create(&st->dns_thread, NULL, rdns_worker_fn, st) == 0)
			st->dns_thread_started = 1;
	}
}

static void rdns_enqueue(struct tui_state *st, struct ip_entry *ent)
{
	if (!st->rdns_enabled || !ent || ent->ip == 0 || ent->rdns_state != RDNS_NONE)
		return;
	rdns_ensure_started(st);
	if (!st->dns_thread_started)
		return;

	pthread_mutex_lock(&st->dns_mu);
	if (st->dns_req_count < RDNS_QUEUE_CAP) {
		struct rdns_req *req = &st->dns_req_q[st->dns_req_tail];
		req->ip = ent->ip;
		snprintf(req->ip_str, sizeof(req->ip_str), "%s", ent->ip_str);
		st->dns_req_tail = (st->dns_req_tail + 1) % RDNS_QUEUE_CAP;
		st->dns_req_count++;
		ent->rdns_state = RDNS_QUEUED;
		pthread_cond_signal(&st->dns_cv);
	}
	pthread_mutex_unlock(&st->dns_mu);
}

static struct ip_entry *find_ip_entry(struct tui_state *st, uint32_t ip)
{
	uint32_t idx;
	unsigned int probe;

	if (ip == 0)
		return NULL;
	idx = hash_u32(ip) & (IP_HASH_CAP - 1);
	for (probe = 0; probe < IP_HASH_CAP; probe++) {
		struct ip_entry *e = &st->ips[(idx + probe) & (IP_HASH_CAP - 1)];
		if (!e->used)
			return NULL;
		if (e->ip == ip)
			return e;
	}
	return NULL;
}

static void rdns_drain_results(struct tui_state *st)
{
	if (!st->dns_thread_started)
		return;

	pthread_mutex_lock(&st->dns_mu);
	while (st->dns_res_count > 0) {
		struct rdns_res res = st->dns_res_q[st->dns_res_head];
		st->dns_res_head = (st->dns_res_head + 1) % RDNS_QUEUE_CAP;
		st->dns_res_count--;
		pthread_mutex_unlock(&st->dns_mu);

		struct ip_entry *e = find_ip_entry(st, res.ip);
		if (e) {
			if (res.ok) {
				snprintf(e->host, sizeof(e->host), "%s", res.host);
				e->rdns_state = RDNS_RESOLVED;
			} else {
				e->rdns_state = RDNS_FAILED;
			}
		}

		pthread_mutex_lock(&st->dns_mu);
	}
	pthread_mutex_unlock(&st->dns_mu);
}

static void rdns_stop_worker(struct tui_state *st)
{
	if (!st->dns_thread_started)
		return;

	pthread_mutex_lock(&st->dns_mu);
	st->dns_stop = 1;
	pthread_cond_broadcast(&st->dns_cv);
	pthread_mutex_unlock(&st->dns_mu);

	pthread_cancel(st->dns_thread);
	pthread_join(st->dns_thread, NULL);
	st->dns_thread_started = 0;
}

/* ---------- In-memory aggregation ---------- */

static void tui_reset_stats(struct tui_state *st)
{
	st->total_packets = 0;
	st->denied_packets = 0;
	st->accept_packets = 0;
	st->invalid_packets = 0;
	st->drop_packets = 0;
	st->cblk_packets = 0;
	st->other_denied_packets = 0;

	memset(st->rate_counts, 0, sizeof(st->rate_counts));
	memset(st->rate_secs, 0, sizeof(st->rate_secs));

	memset(st->ips, 0, IP_HASH_CAP * sizeof(*st->ips));
	st->ip_count = 0;

	memset(st->ports, 0, PORT_HASH_CAP * sizeof(*st->ports));
	st->port_count = 0;

	memset(st->subnets, 0, SUBNET_HASH_CAP * sizeof(*st->subnets));
	st->subnet_count = 0;

	memset(st->actions, 0, sizeof(st->actions));
	st->action_count = 0;

	memset(st->protos, 0, sizeof(st->protos));
	st->proto_count = 0;

	memset(st->ifaces, 0, sizeof(st->ifaces));
	st->iface_count = 0;

	st->stream_head = 0;
	st->stream_count = 0;
	st->stream_scroll = 0;
}

static void record_small_bucket(struct small_bucket *arr, unsigned int *count,
				const char *name, int is_denied)
{
	unsigned int i;
	const char *label = (name && name[0] != '\0') ? name : "(none)";

	for (i = 0; i < *count; i++) {
		if (strcmp(arr[i].name, label) == 0) {
			arr[i].hits++;
			if (is_denied)
				arr[i].denied_hits++;
			return;
		}
	}
	if (*count < SMALL_TABLE_CAP) {
		struct small_bucket *b = &arr[(*count)++];
		snprintf(b->name, sizeof(b->name), "%s", label);
		b->hits = 1;
		b->denied_hits = is_denied ? 1 : 0;
	}
}

static void record_subnet(struct tui_state *st, uint32_t ip, int is_denied, int is_new_ip)
{
	uint32_t net24 = ip & 0xFFFFFF00u;
	uint32_t idx = hash_u32(net24) & (SUBNET_HASH_CAP - 1);
	unsigned int probe;

	for (probe = 0; probe < SUBNET_HASH_CAP; probe++) {
		struct subnet_entry *s = &st->subnets[(idx + probe) & (SUBNET_HASH_CAP - 1)];
		if (!s->used) {
			if (st->subnet_count >= SUBNET_MAX_ENTRIES)
				return;
			s->used = 1;
			s->net24 = net24;
			snprintf(s->cidr, sizeof(s->cidr), "%u.%u.%u.0/24",
				 (net24 >> 24) & 0xffu,
				 (net24 >> 16) & 0xffu,
				 (net24 >> 8) & 0xffu);
			s->total_hits = 1;
			s->denied_hits = is_denied ? 1 : 0;
			s->unique_ips = 1;
			st->subnet_count++;
			return;
		}
		if (s->net24 == net24) {
			s->total_hits++;
			if (is_denied)
				s->denied_hits++;
			if (is_new_ip)
				s->unique_ips++;
			return;
		}
	}
}

static void record_ip(struct tui_state *st, const struct ipt_packet *pkt,
		      int is_denied, time_t pkt_time)
{
	uint32_t ip = pkt->src_ip_u32;
	uint32_t idx;
	unsigned int probe;

	if (ip == 0)
		return;

	idx = hash_u32(ip) & (IP_HASH_CAP - 1);
	for (probe = 0; probe < IP_HASH_CAP; probe++) {
		struct ip_entry *e = &st->ips[(idx + probe) & (IP_HASH_CAP - 1)];
		if (!e->used) {
			if (st->ip_count >= IP_MAX_ENTRIES)
				return;
			e->used = 1;
			e->ip = ip;
			snprintf(e->ip_str, sizeof(e->ip_str), "%.15s", pkt->src_ip);
			e->total_hits = 1;
			e->denied_hits = is_denied ? 1 : 0;
			if (pkt->dst_port > 0) {
				e->seen_ports[0] = (uint16_t)pkt->dst_port;
				e->unique_ports = 1;
			}
			snprintf(e->last_action, sizeof(e->last_action), "%s", pkt->action);
			e->last_seen = pkt_time;
			st->ip_count++;
			record_subnet(st, ip, is_denied, 1);
			return;
		}
		if (e->ip == ip) {
			e->total_hits++;
			if (is_denied)
				e->denied_hits++;
			if (pkt_time >= e->last_seen) {
				snprintf(e->last_action, sizeof(e->last_action), "%s", pkt->action);
				e->last_seen = pkt_time;
			}
			if (pkt->dst_port > 0 && !e->ports_capped) {
				uint16_t dp = (uint16_t)pkt->dst_port;
				unsigned int k;
				int found = 0;
				for (k = 0; k < e->unique_ports && k < SEEN_PORTS_CAP; k++) {
					if (e->seen_ports[k] == dp) {
						found = 1;
						break;
					}
				}
				if (!found) {
					if (e->unique_ports < SEEN_PORTS_CAP) {
						e->seen_ports[e->unique_ports++] = dp;
					} else {
						e->ports_capped = 1;
					}
				}
			}
			record_subnet(st, ip, is_denied, 0);
			return;
		}
	}
}

static void record_port(struct tui_state *st, const struct ipt_packet *pkt)
{
	uint16_t port = (uint16_t)pkt->dst_port;
	const char *proto = pkt->proto[0] ? pkt->proto : "?";
	const char *action = pkt->action;
	uint32_t idx = hash_port_key(port, proto, action) & (PORT_HASH_CAP - 1);
	unsigned int probe;

	for (probe = 0; probe < PORT_HASH_CAP; probe++) {
		struct port_entry *pe = &st->ports[(idx + probe) & (PORT_HASH_CAP - 1)];
		if (!pe->used) {
			if (st->port_count >= PORT_MAX_ENTRIES)
				return;
			pe->used = 1;
			pe->port = port;
			snprintf(pe->proto, sizeof(pe->proto), "%s", proto);
			snprintf(pe->action, sizeof(pe->action), "%s", action);
			pe->hits = 1;
			if (pkt->src_ip_u32 != 0) {
				pe->seen_srcs[0] = pkt->src_ip_u32;
				pe->unique_srcs = 1;
			}
			st->port_count++;
			return;
		}
		if (pe->port == port && strcmp(pe->proto, proto) == 0 &&
		    strcmp(pe->action, action) == 0) {
			pe->hits++;
			if (pkt->src_ip_u32 != 0 && !pe->srcs_capped) {
				unsigned int k;
				int found = 0;
				for (k = 0; k < pe->unique_srcs && k < SEEN_SRCS_CAP; k++) {
					if (pe->seen_srcs[k] == pkt->src_ip_u32) {
						found = 1;
						break;
					}
				}
				if (!found) {
					if (pe->unique_srcs < SEEN_SRCS_CAP) {
						pe->seen_srcs[pe->unique_srcs++] = pkt->src_ip_u32;
					} else {
						pe->srcs_capped = 1;
					}
				}
			}
			return;
		}
	}
}

static void ingest_packet(struct tui_state *st, const struct ipt_packet *pkt,
			  int is_live, time_t now)
{
	int is_accept;
	int is_denied;
	time_t pkt_time;
	const char *iface;

	if (st->filter_no_lo &&
	    (strcmp(pkt->if_in, "lo") == 0 || strcmp(pkt->if_out, "lo") == 0))
		return;

	is_accept = (strcmp(pkt->action, "ACCEPT") == 0);
	if (st->filter_no_accept && is_accept)
		return;

	is_denied = !is_accept;
	pkt_time = (pkt->timestamp > 0) ? pkt->timestamp : now;

	st->total_packets++;
	if (is_accept) {
		st->accept_packets++;
	} else {
		st->denied_packets++;
		if (strcmp(pkt->action, "DROP") == 0)
			st->drop_packets++;
		else if (strcmp(pkt->action, "INVALID") == 0)
			st->invalid_packets++;
		else if (strcmp(pkt->action, "CBLK") == 0)
			st->cblk_packets++;
		else
			st->other_denied_packets++;
	}

	if (pkt->timestamp > 0 || is_live) {
		int slot = (int)(pkt_time % RATE_WINDOW_SECS);
		if (slot < 0)
			slot += RATE_WINDOW_SECS;
		if (st->rate_secs[slot] == pkt_time) {
			st->rate_counts[slot]++;
		} else if (pkt_time > st->rate_secs[slot]) {
			st->rate_secs[slot] = pkt_time;
			st->rate_counts[slot] = 1;
		}
	}

	record_ip(st, pkt, is_denied, pkt_time);
	if (is_denied || !st->filter_no_accept)
		record_port(st, pkt);

	record_small_bucket(st->actions, &st->action_count, pkt->action, is_denied);
	record_small_bucket(st->protos, &st->proto_count, pkt->proto, is_denied);
	iface = pkt->if_in[0] ? pkt->if_in : pkt->if_out;
	record_small_bucket(st->ifaces, &st->iface_count, iface, is_denied);

	st->stream[st->stream_head] = *pkt;
	st->stream_head = (st->stream_head + 1) % STREAM_CAP;
	if (st->stream_count < STREAM_CAP)
		st->stream_count++;
}

/* ---------- File reading & logrotate handling ---------- */

static int open_logfile(struct tui_state *st)
{
	struct stat sb;

	if (st->logfile) {
		fclose(st->logfile);
		st->logfile = NULL;
	}
	st->logfile = fopen(st->filename, "r");
	if (!st->logfile)
		return -1;
	if (fstat(fileno(st->logfile), &sb) == 0) {
		st->file_ino = sb.st_ino;
		st->file_dev = sb.st_dev;
	}
	return 0;
}

static void check_logrotate(struct tui_state *st)
{
	struct stat sb;

	if (!st->logfile) {
		open_logfile(st);
		return;
	}
	if (stat(st->filename, &sb) != 0)
		return;

	off_t cur_pos = ftello(st->logfile);
	if (sb.st_ino != st->file_ino || sb.st_dev != st->file_dev ||
	    (cur_pos >= 0 && sb.st_size < cur_pos)) {
		open_logfile(st);
	}
}

static int drain_logfile(struct tui_state *st, int is_live)
{
	char *line = NULL;
	size_t cap = 0;
	ssize_t nread;
	int count = 0;
	time_t now;
	struct ipt_packet pkt;

	if (!st->logfile)
		return 0;

	now = time(NULL);
	while ((nread = getline(&line, &cap, st->logfile)) != -1) {
		if (parse_ipt_line_at(line, &pkt, now)) {
			ingest_packet(st, &pkt, is_live, now);
			count++;
		}
	}
	clearerr(st->logfile);
	free(line);
	return count;
}

static void reload_logfile(struct tui_state *st)
{
	tui_reset_stats(st);
	if (open_logfile(st) == 0)
		drain_logfile(st, 0);
}

static void setup_inotify(struct tui_state *st)
{
	char path_copy[4096];
	char *dir;

	st->inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	st->watch_dir_wd = -1;
	if (st->inotify_fd < 0)
		return;

	snprintf(path_copy, sizeof(path_copy), "%s", st->filename);
	dir = dirname(path_copy);
	st->watch_dir_wd = inotify_add_watch(
		st->inotify_fd, dir,
		IN_MODIFY | IN_CREATE | IN_MOVED_TO | IN_ATTRIB);
}

static void drain_inotify(struct tui_state *st)
{
	char buf[4096];
	if (st->inotify_fd < 0)
		return;
	while (read(st->inotify_fd, buf, sizeof(buf)) > 0) {
		/* Consume all pending events */
	}
}

/* ---------- Sorting helpers ---------- */

static enum ip_sort_mode g_active_sort = SORT_DENIED;

static int cmp_ip_ptr(const void *a, const void *b)
{
	const struct ip_entry *ea = *(const struct ip_entry *const *)a;
	const struct ip_entry *eb = *(const struct ip_entry *const *)b;

	switch (g_active_sort) {
	case SORT_TOTAL:
		if (eb->total_hits != ea->total_hits)
			return (eb->total_hits > ea->total_hits) ? 1 : -1;
		break;
	case SORT_PORTS:
		if (eb->unique_ports != ea->unique_ports)
			return (eb->unique_ports > ea->unique_ports) ? 1 : -1;
		if (eb->denied_hits != ea->denied_hits)
			return (eb->denied_hits > ea->denied_hits) ? 1 : -1;
		break;
	case SORT_RECENT:
		if (eb->last_seen != ea->last_seen)
			return (eb->last_seen > ea->last_seen) ? 1 : -1;
		break;
	case SORT_DENIED:
	default:
		if (eb->denied_hits != ea->denied_hits)
			return (eb->denied_hits > ea->denied_hits) ? 1 : -1;
		break;
	}
	if (eb->total_hits != ea->total_hits)
		return (eb->total_hits > ea->total_hits) ? 1 : -1;
	return (ea->ip > eb->ip) ? 1 : (ea->ip < eb->ip ? -1 : 0);
}

static int cmp_port_ptr(const void *a, const void *b)
{
	const struct port_entry *pa = *(const struct port_entry *const *)a;
	const struct port_entry *pb = *(const struct port_entry *const *)b;

	if (pb->hits != pa->hits)
		return (pb->hits > pa->hits) ? 1 : -1;
	return (int)pa->port - (int)pb->port;
}

static int cmp_subnet_ptr(const void *a, const void *b)
{
	const struct subnet_entry *sa = *(const struct subnet_entry *const *)a;
	const struct subnet_entry *sb = *(const struct subnet_entry *const *)b;

	if (sb->denied_hits != sa->denied_hits)
		return (sb->denied_hits > sa->denied_hits) ? 1 : -1;
	if (sb->total_hits != sa->total_hits)
		return (sb->total_hits > sa->total_hits) ? 1 : -1;
	return (sa->net24 > sb->net24) ? 1 : -1;
}

static int cmp_small_bucket(const void *a, const void *b)
{
	const struct small_bucket *ba = *(const struct small_bucket *const *)a;
	const struct small_bucket *bb = *(const struct small_bucket *const *)b;

	if (bb->hits != ba->hits)
		return (bb->hits > ba->hits) ? 1 : -1;
	return strcmp(ba->name, bb->name);
}

/* ---------- Drawing utilities ---------- */

static int action_color_pair(const char *action)
{
	if (!action)
		return 0;
	if (strcmp(action, "DROP") == 0 || strcmp(action, "REJECT") == 0)
		return CP_DROP;
	if (strcmp(action, "INVALID") == 0)
		return CP_INVALID;
	if (strcmp(action, "CBLK") == 0)
		return CP_CBLK;
	if (strcmp(action, "ACCEPT") == 0)
		return CP_ACCEPT;
	return 0;
}

static void draw_bar(int y, int x, int width, unsigned long val, unsigned long max_val,
		     int use_utf8, int color_pair)
{
	static const char *const blocks[9] = {
		" ", "\xe2\x96\x8f", "\xe2\x96\x8e", "\xe2\x96\x8d",
		"\xe2\x96\x8c", "\xe2\x96\x8b", "\xe2\x96\x8a",
		"\xe2\x96\x89", "\xe2\x96\x88"
	};
	int i;

	if (width <= 0)
		return;

	if (color_pair)
		attron(COLOR_PAIR(color_pair));

	if (max_val == 0 || val == 0) {
		for (i = 0; i < width; i++)
			mvaddch(y, x + i, ' ');
	} else if (use_utf8) {
		double scaled = ((double)val / (double)max_val) * (double)width;
		int eighths = (int)(scaled * 8.0 + 0.5);
		int full = eighths / 8;
		int rem = eighths % 8;
		if (full == 0 && rem == 0 && val > 0)
			rem = 1;
		for (i = 0; i < width; i++) {
			if (i < full)
				mvaddstr(y, x + i, blocks[8]);
			else if (i == full && rem > 0)
				mvaddstr(y, x + i, blocks[rem]);
			else
				mvaddch(y, x + i, ' ');
		}
	} else {
		int filled = (int)(((double)val / (double)max_val) * (double)width + 0.5);
		if (filled == 0 && val > 0)
			filled = 1;
		for (i = 0; i < width; i++)
			mvaddch(y, x + i, (i < filled) ? '#' : ' ');
	}

	if (color_pair)
		attroff(COLOR_PAIR(color_pair));
}

static void draw_box_frame(int y, int x, int h, int w, const char *title, int use_color)
{
	int i;

	if (h < 2 || w < 4)
		return;

	if (use_color)
		attron(COLOR_PAIR(CP_BORDER));

	mvaddch(y, x, ACS_ULCORNER);
	mvaddch(y, x + w - 1, ACS_URCORNER);
	mvaddch(y + h - 1, x, ACS_LLCORNER);
	mvaddch(y + h - 1, x + w - 1, ACS_LRCORNER);

	for (i = 1; i < w - 1; i++) {
		mvaddch(y, x + i, ACS_HLINE);
		mvaddch(y + h - 1, x + i, ACS_HLINE);
	}
	for (i = 1; i < h - 1; i++) {
		mvaddch(y + i, x, ACS_VLINE);
		mvaddch(y + i, x + w - 1, ACS_VLINE);
	}

	if (title && w > 6) {
		attron(A_BOLD);
		mvprintw(y, x + 2, " %.*s ", w - 6, title);
		attroff(A_BOLD);
	}

	if (use_color)
		attroff(COLOR_PAIR(CP_BORDER));
}

static void draw_sparkline(int y, int x, int width, const struct tui_state *st, time_t now)
{
	static const char *const sparks_utf8[8] = {
		"\xe2\x96\x81", "\xe2\x96\x82", "\xe2\x96\x83", "\xe2\x96\x84",
		"\xe2\x96\x85", "\xe2\x96\x86", "\xe2\x96\x87", "\xe2\x96\x88"
	};
	static const char sparks_ascii[] = " .:-=+*#";
	uint32_t vals[SPARK_MAX_WIDTH];
	uint32_t max_v = 1;
	int i;

	if (width <= 0)
		return;
	if (width > SPARK_MAX_WIDTH)
		width = SPARK_MAX_WIDTH;

	for (i = 0; i < width; i++) {
		time_t sec = now - (width - 1 - i);
		int slot = (int)(sec % RATE_WINDOW_SECS);
		if (slot < 0)
			slot += RATE_WINDOW_SECS;
		vals[i] = (st->rate_secs[slot] == sec) ? st->rate_counts[slot] : 0;
		if (vals[i] > max_v)
			max_v = vals[i];
	}

	for (i = 0; i < width; i++) {
		int lvl = (int)(((double)vals[i] / (double)max_v) * 7.0 + 0.5);
		if (lvl > 7)
			lvl = 7;
		if (st->use_utf8)
			mvaddstr(y, x + i, sparks_utf8[lvl]);
		else
			mvaddch(y, x + i, sparks_ascii[lvl]);
	}
}

/* Compute top-style average packets/s over 1m (60s), 5m (300s), and 15m (900s). */
static void compute_rate_averages(const struct tui_state *st, time_t now,
				  double *avg1, double *avg5, double *avg15)
{
	unsigned long sum1 = 0;
	unsigned long sum5 = 0;
	unsigned long sum15 = 0;
	int i;

	for (i = 0; i < RATE_WINDOW_SECS; i++) {
		time_t sec = now - i;
		int slot = (int)(sec % RATE_WINDOW_SECS);
		if (slot < 0)
			slot += RATE_WINDOW_SECS;
		if (st->rate_secs[slot] == sec) {
			uint32_t c = st->rate_counts[slot];
			if (i < 60)
				sum1 += c;
			if (i < 300)
				sum5 += c;
			sum15 += c;
		}
	}
	*avg1 = (double)sum1 / 60.0;
	*avg5 = (double)sum5 / 300.0;
	*avg15 = (double)sum15 / 900.0;
}

static void format_host_trimmed(const char *src, char *dst, size_t dst_size, int max_cols)
{
	size_t len;

	if (max_cols < 1 || dst_size < 2) {
		if (dst_size > 0)
			dst[0] = '\0';
		return;
	}
	if ((size_t)max_cols >= dst_size)
		max_cols = (int)dst_size - 1;

	len = strlen(src);
	if (len <= (size_t)max_cols) {
		memcpy(dst, src, len + 1);
	} else {
		memcpy(dst, src + (len - (size_t)max_cols), (size_t)max_cols + 1);
		dst[0] = '*';
	}
}

/* ---------- Pane renderers ---------- */

static void draw_top_ips_pane(struct tui_state *st, int y, int x, int h, int w,
			      int scanners_only)
{
	struct ip_entry **list = NULL;
	unsigned int n = 0;
	unsigned int i;
	int inner_w = w - 2;
	int max_rows = h - 3;
	const char *sort_names[SORT_MODE_COUNT] = { "Denied", "Total", "Ports", "Recent" };
	char title[64];

	if (scanners_only)
		snprintf(title, sizeof(title), "Top Port Scanners (by unique dst ports)");
	else
		snprintf(title, sizeof(title), "Top Source IPs [Sort: %s]", sort_names[st->sort_mode]);

	draw_box_frame(y, x, h, w, title, st->use_color);
	if (max_rows <= 0 || inner_w < 24)
		return;

	if (st->ip_count > 0) {
		list = malloc(st->ip_count * sizeof(*list));
		if (!list)
			return;
		for (i = 0; i < IP_HASH_CAP; i++) {
			if (!st->ips[i].used)
				continue;
			if (scanners_only && st->ips[i].unique_ports < 2)
				continue;
			list[n++] = &st->ips[i];
		}
		g_active_sort = scanners_only ? SORT_PORTS : st->sort_mode;
		qsort(list, n, sizeof(*list), cmp_ip_ptr);
	}

	int host_w = inner_w - 25;
	int bar_w = 0;
	if (host_w > 26) {
		bar_w = host_w - 24;
		if (bar_w > 14)
			bar_w = 14;
		host_w -= (bar_w + 1);
	}
	if (host_w < 10)
		host_w = 10;

	attron(A_BOLD);
	mvprintw(y + 1, x + 1, "%6s %-*s %5s %-6s",
		 scanners_only ? "Hits" : "Count", host_w,
		 st->rdns_enabled ? "Source Host / IP" : "Source IP",
		 "Ports", "Action");
	attroff(A_BOLD);

	unsigned long max_metric = 1;
	if (n > 0) {
		if (scanners_only || st->sort_mode == SORT_PORTS)
			max_metric = list[0]->unique_ports;
		else if (st->sort_mode == SORT_TOTAL)
			max_metric = list[0]->total_hits;
		else
			max_metric = list[0]->denied_hits ? list[0]->denied_hits : list[0]->total_hits;
		if (max_metric == 0)
			max_metric = 1;
	}

	for (i = 0; i < n && (int)i < max_rows; i++) {
		struct ip_entry *e = list[i];
		char disp_host[HOSTNAME_MAX_LEN];
		char port_str[12];
		unsigned long shown_count;
		unsigned long bar_val;
		int row_y = y + 2 + (int)i;
		int cp = st->use_color ? action_color_pair(e->last_action) : 0;

		if (st->rdns_enabled && e->rdns_state == RDNS_NONE)
			rdns_enqueue(st, e);

		const char *label = (st->rdns_enabled && e->rdns_state == RDNS_RESOLVED)
			? e->host : e->ip_str;
		format_host_trimmed(label, disp_host, sizeof(disp_host), host_w);

		if (e->ports_capped)
			snprintf(port_str, sizeof(port_str), "%u+", e->unique_ports);
		else
			snprintf(port_str, sizeof(port_str), "%u", e->unique_ports);

		shown_count = (st->sort_mode == SORT_TOTAL || scanners_only)
			? e->total_hits : e->denied_hits;
		if (scanners_only || st->sort_mode == SORT_PORTS)
			bar_val = e->unique_ports;
		else
			bar_val = shown_count;

		mvprintw(row_y, x + 1, "%6lu %-*.*s %5s ",
			 shown_count, host_w, host_w, disp_host, port_str);
		if (cp)
			attron(COLOR_PAIR(cp));
		printw("%-6.6s", e->last_action);
		if (cp)
			attroff(COLOR_PAIR(cp));

		if (bar_w > 0) {
			int bar_x = x + 1 + 6 + 1 + host_w + 1 + 5 + 1 + 6 + 1;
			if (bar_x + bar_w <= x + w - 1)
				draw_bar(row_y, bar_x, bar_w, bar_val, max_metric,
					 st->use_utf8, st->use_color ? CP_BAR : 0);
		}
	}

	if (n == 0 && max_rows > 0)
		mvprintw(y + 2, x + 2, "(waiting for matching packets...)");

	free(list);
}

static void draw_top_ports_pane(struct tui_state *st, int y, int x, int h, int w)
{
	struct port_entry **list = NULL;
	unsigned int n = 0;
	unsigned int i;
	int inner_w = w - 2;
	int max_rows = h - 3;

	draw_box_frame(y, x, h, w, "Top Targeted Ports", st->use_color);
	if (max_rows <= 0 || inner_w < 26)
		return;

	if (st->port_count > 0) {
		list = malloc(st->port_count * sizeof(*list));
		if (!list)
			return;
		for (i = 0; i < PORT_HASH_CAP; i++) {
			if (!st->ports[i].used)
				continue;
			if (st->filter_no_accept && strcmp(st->ports[i].action, "ACCEPT") == 0)
				continue;
			list[n++] = &st->ports[i];
		}
		qsort(list, n, sizeof(*list), cmp_port_ptr);
	}

	int fixed_w = 32; /* " 6d  5d  5s  7s  4s " */
	int bar_w = inner_w - fixed_w;
	if (bar_w > 22)
		bar_w = 22;
	if (bar_w < 0)
		bar_w = 0;

	attron(A_BOLD);
	mvprintw(y + 1, x + 1, "%6s %5s %-5s %-7s %4s",
		 "Count", "DPort", "Proto", "Action", "Srcs");
	if (bar_w >= 3)
		mvprintw(y + 1, x + 1 + fixed_w, "Bar");
	attroff(A_BOLD);

	unsigned long max_hits = (n > 0 && list[0]->hits > 0) ? list[0]->hits : 1;

	for (i = 0; i < n && (int)i < max_rows; i++) {
		struct port_entry *p = list[i];
		char srcs_str[12];
		int row_y = y + 2 + (int)i;
		int cp = st->use_color ? action_color_pair(p->action) : 0;

		if (p->srcs_capped)
			snprintf(srcs_str, sizeof(srcs_str), "%u+", p->unique_srcs);
		else
			snprintf(srcs_str, sizeof(srcs_str), "%u", p->unique_srcs);

		mvprintw(row_y, x + 1, "%6lu %5u %-5.5s ",
			 p->hits, (unsigned)p->port, p->proto);
		if (cp)
			attron(COLOR_PAIR(cp));
		printw("%-7.7s", p->action);
		if (cp)
			attroff(COLOR_PAIR(cp));
		printw(" %4s", srcs_str);

		if (bar_w > 0 && x + 1 + fixed_w + bar_w <= x + w - 1)
			draw_bar(row_y, x + 1 + fixed_w, bar_w, p->hits, max_hits,
				 st->use_utf8, cp ? cp : (st->use_color ? CP_BAR : 0));
	}

	if (n == 0 && max_rows > 0)
		mvprintw(y + 2, x + 2, "(no port data yet)");

	free(list);
}

static void draw_subnets_pane(struct tui_state *st, int y, int x, int h, int w)
{
	struct subnet_entry **list = NULL;
	unsigned int n = 0;
	unsigned int i;
	int inner_w = w - 2;
	int max_rows = h - 3;

	draw_box_frame(y, x, h, w, "Top /24 Subnets (CIDR)", st->use_color);
	if (max_rows <= 0 || inner_w < 28)
		return;

	if (st->subnet_count > 0) {
		list = malloc(st->subnet_count * sizeof(*list));
		if (!list)
			return;
		for (i = 0; i < SUBNET_HASH_CAP; i++) {
			if (st->subnets[i].used)
				list[n++] = &st->subnets[i];
		}
		qsort(list, n, sizeof(*list), cmp_subnet_ptr);
	}

	int fixed_w = 32;
	int bar_w = inner_w - fixed_w;
	if (bar_w > 22)
		bar_w = 22;
	if (bar_w < 0)
		bar_w = 0;

	attron(A_BOLD);
	mvprintw(y + 1, x + 1, "%6s %-18s %4s", "Denied", "Subnet", "IPs");
	attroff(A_BOLD);

	unsigned long max_hits = (n > 0 && list[0]->denied_hits > 0) ? list[0]->denied_hits : 1;

	for (i = 0; i < n && (int)i < max_rows; i++) {
		struct subnet_entry *s = list[i];
		int row_y = y + 2 + (int)i;
		mvprintw(row_y, x + 1, "%6lu %-18.18s %4u",
			 s->denied_hits, s->cidr, s->unique_ips);
		if (bar_w > 0 && x + 1 + fixed_w + bar_w <= x + w - 1)
			draw_bar(row_y, x + 1 + fixed_w, bar_w, s->denied_hits, max_hits,
				 st->use_utf8, st->use_color ? CP_CBLK : 0);
	}

	if (n == 0 && max_rows > 0)
		mvprintw(y + 2, x + 2, "(no subnet data yet)");

	free(list);
}

static void draw_small_bucket_pane(struct tui_state *st, int y, int x, int h, int w,
				   const char *title, struct small_bucket *arr,
				   unsigned int count, int use_action_colors)
{
	struct small_bucket *ptrs[SMALL_TABLE_CAP];
	unsigned int i;
	int inner_w = w - 2;
	int max_rows = h - 3;

	draw_box_frame(y, x, h, w, title, st->use_color);
	if (max_rows <= 0 || inner_w < 24)
		return;

	for (i = 0; i < count; i++)
		ptrs[i] = &arr[i];
	qsort(ptrs, count, sizeof(*ptrs), cmp_small_bucket);

	int fixed_w = 26; /* "%-10s %6lu %5.1f%% " */
	int bar_w = inner_w - fixed_w;
	if (bar_w > 30)
		bar_w = 30;
	if (bar_w < 0)
		bar_w = 0;

	attron(A_BOLD);
	mvprintw(y + 1, x + 1, "%-10s %6s %6s", "Name", "Hits", "Share");
	attroff(A_BOLD);

	unsigned long max_hits = (count > 0 && ptrs[0]->hits > 0) ? ptrs[0]->hits : 1;
	unsigned long denom = st->total_packets ? st->total_packets : 1;

	for (i = 0; i < count && (int)i < max_rows; i++) {
		struct small_bucket *b = ptrs[i];
		double pct = (100.0 * (double)b->hits) / (double)denom;
		int row_y = y + 2 + (int)i;
		int cp = (st->use_color && use_action_colors) ? action_color_pair(b->name) : 0;

		if (cp)
			attron(COLOR_PAIR(cp));
		mvprintw(row_y, x + 1, "%-10.10s", b->name);
		if (cp)
			attroff(COLOR_PAIR(cp));
		printw(" %6lu %5.1f%%", b->hits, pct);

		if (bar_w > 0 && x + 1 + fixed_w + bar_w <= x + w - 1)
			draw_bar(row_y, x + 1 + fixed_w, bar_w, b->hits, max_hits,
				 st->use_utf8, cp ? cp : (st->use_color ? CP_BAR : 0));
	}
}

static void draw_stream_pane(struct tui_state *st, int y, int x, int h, int w, int scrollable)
{
	int max_rows = h - 3;
	int inner_w = w - 2;
	char title[80];

	if (scrollable)
		snprintf(title, sizeof(title),
			 "Live Packet Stream (%u buffered, scroll: %d) [Up/Dn/PgUp/PgDn/g/G]",
			 st->stream_count, st->stream_scroll);
	else
		snprintf(title, sizeof(title), "Live Packet Stream (latest %u)", st->stream_count);

	draw_box_frame(y, x, h, w, title, st->use_color);
	if (max_rows <= 0 || inner_w < 40)
		return;

	int addr_w = (inner_w - 42) / 2;
	if (addr_w < 15)
		addr_w = 15;
	if (addr_w > 28)
		addr_w = 28;

	attron(A_BOLD);
	mvprintw(y + 1, x + 1, "%-8s %-6s %-*s %5s  %-*s %5s %-5s %-8s",
		 "Time", "IF", addr_w, "Source", "SPort",
		 addr_w, "Destination", "DPort", "Proto", "Action");
	attroff(A_BOLD);

	if (st->stream_count == 0) {
		mvprintw(y + 2, x + 2, "(no packets yet)");
		return;
	}

	int max_scroll = (int)st->stream_count - max_rows;
	if (max_scroll < 0)
		max_scroll = 0;
	if (!scrollable)
		st->stream_scroll = 0;
	if (st->stream_scroll > max_scroll)
		st->stream_scroll = max_scroll;
	if (st->stream_scroll < 0)
		st->stream_scroll = 0;

	int visible = (int)st->stream_count < max_rows ? (int)st->stream_count : max_rows;
	int oldest_idx = (int)st->stream_count - visible - st->stream_scroll;
	if (oldest_idx < 0)
		oldest_idx = 0;

	int r;
	for (r = 0; r < visible; r++) {
		/* stream_head points to next write slot; oldest entry is (head - count) */
		unsigned int base = (st->stream_head + STREAM_CAP - st->stream_count) % STREAM_CAP;
		unsigned int idx = (base + (unsigned int)(oldest_idx + r)) % STREAM_CAP;
		const struct ipt_packet *pkt = &st->stream[idx];
		const char *iface = pkt->if_in[0] ? pkt->if_in : pkt->if_out;
		const char *src_disp = pkt->src_ip;
		char src_buf[HOSTNAME_MAX_LEN];
		char dst_buf[HOSTNAME_MAX_LEN];
		int row_y = y + 2 + r;
		int cp = st->use_color ? action_color_pair(pkt->action) : 0;

		if (st->rdns_enabled && pkt->src_ip_u32 != 0) {
			struct ip_entry *e = find_ip_entry(st, pkt->src_ip_u32);
			if (e && e->rdns_state == RDNS_RESOLVED)
				src_disp = e->host;
		}
		format_host_trimmed(src_disp, src_buf, sizeof(src_buf), addr_w);
		format_host_trimmed(pkt->dst_ip, dst_buf, sizeof(dst_buf), addr_w);

		mvprintw(row_y, x + 1, "%-8.8s %-6.6s %-*.*s %5d  %-*.*s %5d %-5.5s ",
			 pkt->time_str, iface,
			 addr_w, addr_w, src_buf, pkt->src_port,
			 addr_w, addr_w, dst_buf, pkt->dst_port,
			 pkt->proto);
		if (cp)
			attron(COLOR_PAIR(cp));
		printw("%-8.8s", pkt->action);
		if (cp)
			attroff(COLOR_PAIR(cp));
	}
}

static void draw_help_overlay(int rows, int cols, int use_color)
{
	int h = 17;
	int w = 64;
	int y = (rows - h) / 2;
	int x = (cols - w) / 2;
	int r, c;

	if (rows < h + 2 || cols < w + 2)
		return;

	for (r = y; r < y + h; r++)
		for (c = x; c < x + w; c++)
			mvaddch(r, c, ' ');

	draw_box_frame(y, x, h, w, "Interactive Keybindings", use_color);

	mvprintw(y + 2,  x + 3, "q / Ctrl-C      Quit interactive mode");
	mvprintw(y + 3,  x + 3, "p / Space       Pause or resume screen updates");
	mvprintw(y + 4,  x + 3, "1               View 1: Overview (Top IPs + Ports + Stream)");
	mvprintw(y + 5,  x + 3, "2               View 2: Port Scanners & /24 Subnets");
	mvprintw(y + 6,  x + 3, "3               View 3: Actions, Protocols & Interfaces");
	mvprintw(y + 7,  x + 3, "4               View 4: Full-screen scrollable Stream");
	mvprintw(y + 8,  x + 3, "Tab             Cycle through views 1-4");
	mvprintw(y + 9,  x + 3, "s               Cycle Top IPs sort (Denied/Total/Ports/Recent)");
	mvprintw(y + 10, x + 3, "r               Toggle background reverse DNS lookup");
	mvprintw(y + 11, x + 3, "a               Toggle ACCEPT packets (reloads log)");
	mvprintw(y + 12, x + 3, "l               Toggle loopback (lo) filter (reloads log)");
	mvprintw(y + 13, x + 3, "c               Clear all counters and stream buffer");
	mvprintw(y + 14, x + 3, "? / Esc         Close this help window");
}

static void draw_screen(struct tui_state *st)
{
	int rows, cols;
	time_t now = time(NULL);
	long uptime = (long)(now - st->start_time);
	double avg1 = 0.0, avg5 = 0.0, avg15 = 0.0;
	const char *view_names[5] = { "", "1:Overview", "2:Scanners", "3:Breakdown", "4:Stream" };
	const char *sort_names[SORT_MODE_COUNT] = { "Denied", "Total", "Ports", "Recent" };

	compute_rate_averages(st, now, &avg1, &avg5, &avg15);

	getmaxyx(stdscr, rows, cols);
	erase();

	if (rows < 10 || cols < 45) {
		mvprintw(0, 0, "Terminal too small (%dx%d). Need >= 45x10. Press 'q' to quit.", cols, rows);
		refresh();
		return;
	}

	/* Row 0: High-contrast Header bar with top-style 1m, 5m, 15m pkt/s averages */
	if (st->use_color)
		attron(COLOR_PAIR(CP_HEADER) | A_BOLD);
	else
		attron(A_REVERSE | A_BOLD);

	mvhline(0, 0, ' ', cols);

	char left_prefix[48];
	snprintf(left_prefix, sizeof(left_prefix), "ipta 0.3.4 [%s] ", view_names[st->view]);

	char right_info[96];
	if (cols >= 104) {
		snprintf(right_info, sizeof(right_info),
			 "up %02ld:%02ld:%02ld  pkt/s avg: %.2f, %.2f, %.2f",
			 uptime / 3600, (uptime % 3600) / 60, uptime % 60,
			 avg1, avg5, avg15);
	} else {
		snprintf(right_info, sizeof(right_info),
			 "up %02ld:%02ld:%02ld  pkt/s: %.2f, %.2f, %.2f",
			 uptime / 3600, (uptime % 3600) / 60, uptime % 60,
			 avg1, avg5, avg15);
	}

	int spark_w = (cols >= 124) ? 14 : 0;
	int right_total_w = (int)strlen(right_info) + (spark_w ? spark_w + 1 : 0);
	int right_x = cols - right_total_w - 1;
	int left_prefix_w = (int)strlen(left_prefix);

	mvprintw(0, 1, "%s", left_prefix);
	if (right_x > left_prefix_w + 4) {
		int avail_fname = right_x - (1 + left_prefix_w) - 2;
		if (avail_fname > 4) {
			char trimmed_fn[256];
			format_host_trimmed(st->filename, trimmed_fn, sizeof(trimmed_fn), avail_fname);
			mvprintw(0, 1 + left_prefix_w, "%s", trimmed_fn);
		}
		mvprintw(0, right_x, "%s", right_info);
		if (spark_w > 0)
			draw_sparkline(0, cols - spark_w - 1, spark_w, st, now);
	} else if (right_x >= 1) {
		mvprintw(0, right_x, "%s", right_info);
	}

	if (st->use_color)
		attroff(COLOR_PAIR(CP_HEADER) | A_BOLD);
	else
		attroff(A_REVERSE | A_BOLD);

	if (st->paused) {
		if (st->use_color)
			attron(COLOR_PAIR(CP_PAUSED));
		else
			attron(A_REVERSE | A_BOLD);
		mvprintw(0, cols / 2 - 4, " PAUSED ");
		if (st->use_color)
			attroff(COLOR_PAIR(CP_PAUSED));
		else
			attroff(A_REVERSE | A_BOLD);
	}

	/* Row 1: Summary bar */
	unsigned long denom = st->total_packets ? st->total_packets : 1;
	move(1, 1);
	attron(A_BOLD);
	printw("Total: %lu", st->total_packets);
	attroff(A_BOLD);
	printw("  |  ");
	if (st->use_color) attron(COLOR_PAIR(CP_DROP));
	printw("DROP: %lu (%.1f%%)", st->drop_packets, 100.0 * st->drop_packets / denom);
	if (st->use_color) attroff(COLOR_PAIR(CP_DROP));
	printw("  ");
	if (st->use_color) attron(COLOR_PAIR(CP_INVALID));
	printw("INVALID: %lu (%.1f%%)", st->invalid_packets, 100.0 * st->invalid_packets / denom);
	if (st->use_color) attroff(COLOR_PAIR(CP_INVALID));
	printw("  ");
	if (st->use_color) attron(COLOR_PAIR(CP_CBLK));
	printw("CBLK: %lu", st->cblk_packets);
	if (st->use_color) attroff(COLOR_PAIR(CP_CBLK));
	printw("  ");
	if (st->use_color) attron(COLOR_PAIR(CP_ACCEPT));
	printw("ACCEPT: %lu", st->accept_packets);
	if (st->use_color) attroff(COLOR_PAIR(CP_ACCEPT));
	printw("  |  IPs: %u  /24s: %u", st->ip_count, st->subnet_count);

	/* Main content area: rows 2 .. rows-2 */
	int body_y = 2;
	int body_h = rows - 3;

	if (st->view == VIEW_STREAM) {
		draw_stream_pane(st, body_y, 0, body_h, cols, 1);
	} else {
		int top_h = (body_h * 60) / 100;
		if (top_h < 6)
			top_h = 6;
		int bot_h = body_h - top_h;
		if (bot_h < 5 && body_h >= 11) {
			bot_h = 5;
			top_h = body_h - bot_h;
		}

		if (st->view == VIEW_OVERVIEW) {
			if (cols >= 96) {
				int left_w = cols / 2;
				int right_w = cols - left_w;
				draw_top_ips_pane(st, body_y, 0, top_h, left_w, 0);
				draw_top_ports_pane(st, body_y, left_w, top_h, right_w);
			} else {
				int h1 = top_h / 2;
				draw_top_ips_pane(st, body_y, 0, h1, cols, 0);
				draw_top_ports_pane(st, body_y + h1, 0, top_h - h1, cols);
			}
		} else if (st->view == VIEW_SCANNERS) {
			if (cols >= 96) {
				int left_w = cols / 2;
				int right_w = cols - left_w;
				draw_top_ips_pane(st, body_y, 0, top_h, left_w, 1);
				draw_subnets_pane(st, body_y, left_w, top_h, right_w);
			} else {
				int h1 = top_h / 2;
				draw_top_ips_pane(st, body_y, 0, h1, cols, 1);
				draw_subnets_pane(st, body_y + h1, 0, top_h - h1, cols);
			}
		} else if (st->view == VIEW_BREAKDOWN) {
			if (cols >= 96) {
				int w1 = cols / 3;
				int w2 = cols / 3;
				int w3 = cols - w1 - w2;
				draw_small_bucket_pane(st, body_y, 0, top_h, w1,
						       "Actions", st->actions, st->action_count, 1);
				draw_small_bucket_pane(st, body_y, w1, top_h, w2,
						       "Protocols", st->protos, st->proto_count, 0);
				draw_small_bucket_pane(st, body_y, w1 + w2, top_h, w3,
						       "Interfaces", st->ifaces, st->iface_count, 0);
			} else {
				int h1 = top_h / 2;
				draw_small_bucket_pane(st, body_y, 0, h1, cols,
						       "Actions", st->actions, st->action_count, 1);
				draw_small_bucket_pane(st, body_y + h1, 0, top_h - h1, cols,
						       "Protocols", st->protos, st->proto_count, 0);
			}
		}

		if (bot_h >= 4)
			draw_stream_pane(st, body_y + top_h, 0, bot_h, cols, 0);
	}

	/* Footer bar (high-contrast bright white on dark navy blue) */
	if (st->use_color)
		attron(COLOR_PAIR(CP_HEADER) | A_BOLD);
	else
		attron(A_REVERSE | A_BOLD);
	mvhline(rows - 1, 0, ' ', cols);
	mvprintw(rows - 1, 1,
		 "[q]Quit [p]%s [r]rDNS:%s [a]Accept:%s [l]lo:%s [s]%s [1-4]View [c]Clear [?]Help",
		 st->paused ? "Resume" : "Pause",
		 st->rdns_enabled ? "ON" : "OFF",
		 st->filter_no_accept ? "OFF" : "ON",
		 st->filter_no_lo ? "OFF" : "ON",
		 sort_names[st->sort_mode]);
	if (st->use_color)
		attroff(COLOR_PAIR(CP_HEADER) | A_BOLD);
	else
		attroff(A_REVERSE | A_BOLD);

	if (st->show_help)
		draw_help_overlay(rows, cols, st->use_color);

	refresh();
}

static void handle_key(struct tui_state *st, int ch)
{
	if (st->show_help) {
		if (ch == '?' || ch == 27 || ch == 'q' || ch == 'Q' || ch == '\n' || ch == ' ')
			st->show_help = 0;
		return;
	}

	switch (ch) {
	case 'q':
	case 'Q':
		g_tui_quit = 1;
		break;
	case 'p':
	case 'P':
	case ' ':
		st->paused = !st->paused;
		break;
	case 'r':
	case 'R':
		st->rdns_enabled = !st->rdns_enabled;
		if (st->rdns_enabled)
			rdns_ensure_started(st);
		break;
	case 'a':
	case 'A':
		st->filter_no_accept = !st->filter_no_accept;
		reload_logfile(st);
		break;
	case 'l':
	case 'L':
		st->filter_no_lo = !st->filter_no_lo;
		reload_logfile(st);
		break;
	case 's':
	case 'S':
		st->sort_mode = (enum ip_sort_mode)((st->sort_mode + 1) % SORT_MODE_COUNT);
		break;
	case 'c':
	case 'C':
		tui_reset_stats(st);
		break;
	case '1':
		st->view = VIEW_OVERVIEW;
		break;
	case '2':
		st->view = VIEW_SCANNERS;
		break;
	case '3':
		st->view = VIEW_BREAKDOWN;
		break;
	case '4':
		st->view = VIEW_STREAM;
		st->stream_scroll = 0;
		break;
	case '\t':
		st->view = (enum tui_view)((st->view % 4) + 1);
		if (st->view == VIEW_STREAM)
			st->stream_scroll = 0;
		break;
	case KEY_UP:
	case 'k':
		if (st->view == VIEW_STREAM)
			st->stream_scroll++;
		break;
	case KEY_DOWN:
	case 'j':
		if (st->view == VIEW_STREAM && st->stream_scroll > 0)
			st->stream_scroll--;
		break;
	case KEY_PPAGE:
		if (st->view == VIEW_STREAM)
			st->stream_scroll += 15;
		break;
	case KEY_NPAGE:
		if (st->view == VIEW_STREAM) {
			st->stream_scroll -= 15;
			if (st->stream_scroll < 0)
				st->stream_scroll = 0;
		}
		break;
	case 'g':
		if (st->view == VIEW_STREAM)
			st->stream_scroll = STREAM_CAP;
		break;
	case 'G':
		if (st->view == VIEW_STREAM)
			st->stream_scroll = 0;
		break;
	case '?':
		st->show_help = 1;
		break;
	case KEY_RESIZE:
		clearok(stdscr, TRUE);
		break;
	default:
		break;
	}
}

int tui_run(const char *filename, struct ipta_flags *flags, struct ipta_db_info *dnsdb)
{
	struct tui_state *st = NULL;
	struct sigaction sa;
	struct sigaction old_sigint, old_sigterm;
	const char *codeset;
	int curses_active = 0;
	int retval = RETVAL_OK;

	(void)dnsdb;

	if (!filename) {
		fprintf(stderr, "! Error: Interactive mode requires a log file path.\n");
		return RETVAL_ERROR;
	}

	st = calloc(1, sizeof(*st));
	if (!st) {
		fprintf(stderr, "! Error: Memory allocation failed.\n");
		return RETVAL_ERROR;
	}
	st->ips = calloc(IP_HASH_CAP, sizeof(*st->ips));
	st->ports = calloc(PORT_HASH_CAP, sizeof(*st->ports));
	st->subnets = calloc(SUBNET_HASH_CAP, sizeof(*st->subnets));
	if (!st->ips || !st->ports || !st->subnets) {
		fprintf(stderr, "! Error: Memory allocation failed.\n");
		retval = RETVAL_ERROR;
		goto cleanup;
	}

	pthread_mutex_init(&st->dns_mu, NULL);
	pthread_cond_init(&st->dns_cv, NULL);

	st->filename = filename;
	st->inotify_fd = -1;
	st->watch_dir_wd = -1;
	st->view = VIEW_OVERVIEW;
	st->sort_mode = SORT_DENIED;
	st->start_time = time(NULL);
	if (flags) {
		st->filter_no_lo = flags->no_lo;
		st->filter_no_accept = flags->no_accept;
		st->rdns_enabled = flags->rdns;
	}

	if (open_logfile(st) != 0) {
		fprintf(stderr, "! Error: Unable to open log file '%s': %s\n",
			filename, strerror(errno));
		retval = RETVAL_ERROR;
		goto cleanup;
	}

	/* Replay existing log entries using their timestamps to prime all counters and rate averages */
	drain_logfile(st, 0);
	setup_inotify(st);

	setlocale(LC_ALL, "");
	codeset = nl_langinfo(CODESET);
	st->use_utf8 = (codeset && (strcasecmp(codeset, "UTF-8") == 0 ||
				    strcasecmp(codeset, "UTF8") == 0));

	g_tui_quit = 0;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handle_signal;
	sigaction(SIGINT, &sa, &old_sigint);
	sigaction(SIGTERM, &sa, &old_sigterm);

	if (initscr() == NULL) {
		fprintf(stderr, "! Error: Failed to initialize ncurses screen.\n");
		retval = RETVAL_ERROR;
		goto restore_signals;
	}
	curses_active = 1;
	cbreak();
	noecho();
	keypad(stdscr, TRUE);
	nodelay(stdscr, TRUE);
	curs_set(0);

	if (has_colors() && !getenv("NO_COLOR")) {
		short hdr_fg;
		short hdr_bg;

		start_color();
		use_default_colors();
		/* Use bright white (#FFFFFF, color 15) on deep navy blue (color 18 / COLOR_BLUE)
		 * so header & footer bars stay crisp and high-contrast across terminal themes. */
		hdr_fg = (COLORS >= 16) ? 15 : COLOR_WHITE;
		hdr_bg = (COLORS >= 256) ? 18 : COLOR_BLUE;
		init_pair(CP_HEADER, hdr_fg, hdr_bg);
		init_pair(CP_BORDER, COLOR_CYAN, -1);
		init_pair(CP_DROP, COLOR_RED, -1);
		init_pair(CP_INVALID, COLOR_MAGENTA, -1);
		init_pair(CP_CBLK, COLOR_YELLOW, -1);
		init_pair(CP_ACCEPT, COLOR_GREEN, -1);
		init_pair(CP_BAR, COLOR_CYAN, -1);
		init_pair(CP_PAUSED, COLOR_BLACK, COLOR_YELLOW);
		init_pair(CP_DIM, COLOR_WHITE, -1);
		st->use_color = 1;
	}

	if (st->rdns_enabled)
		rdns_ensure_started(st);

	draw_screen(st);

	while (!g_tui_quit) {
		struct pollfd pfds[2];
		nfds_t nfds = 1;
		int ch;

		pfds[0].fd = STDIN_FILENO;
		pfds[0].events = POLLIN;
		pfds[0].revents = 0;

		if (st->inotify_fd >= 0) {
			pfds[1].fd = st->inotify_fd;
			pfds[1].events = POLLIN;
			pfds[1].revents = 0;
			nfds = 2;
		}

		(void)poll(pfds, nfds, 250);

		if (g_tui_quit)
			break;

		if (nfds == 2 && (pfds[1].revents & POLLIN))
			drain_inotify(st);

		if (!st->paused) {
			check_logrotate(st);
			drain_logfile(st, 1);
		}

		rdns_drain_results(st);

		while ((ch = getch()) != ERR) {
			handle_key(st, ch);
			if (g_tui_quit)
				break;
		}

		if (!g_tui_quit)
			draw_screen(st);
	}

	if (curses_active)
		endwin();

restore_signals:
	sigaction(SIGINT, &old_sigint, NULL);
	sigaction(SIGTERM, &old_sigterm, NULL);

cleanup:
	rdns_stop_worker(st);
	pthread_mutex_destroy(&st->dns_mu);
	pthread_cond_destroy(&st->dns_cv);
	if (st->inotify_fd >= 0)
		close(st->inotify_fd);
	if (st->logfile)
		fclose(st->logfile);
	free(st->ips);
	free(st->ports);
	free(st->subnets);
	free(st);

	return retval;
}

#endif /* HAVE_NCURSESW */
