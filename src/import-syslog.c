/**********************************************************************
 * import-syslog.c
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

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <mysql.h>
#include <time.h>

#include "ipta.h"

static void escape_field(MYSQL *con, char *dst, size_t dst_size, const char *src)
{
	size_t max_src_len;
	size_t src_len;

	if(!src || dst_size == 0) {
		if(dst_size > 0)
			dst[0] = '\0';
		return;
	}
	max_src_len = (dst_size - 1) / 2;
	src_len = strlen(src);
	if(src_len > max_src_len)
		src_len = max_src_len;
	mysql_real_escape_string(con, dst, src, (unsigned long)src_len);
}

static void format_port_sql(char *dst, size_t dst_size, const char *port_str)
{
	char *endptr = NULL;
	unsigned long val;

	if(!port_str || port_str[0] == '\0') {
		snprintf(dst, dst_size, "NULL");
		return;
	}
	errno = 0;
	val = strtoul(port_str, &endptr, 10);
	if(errno != 0 || endptr == port_str || *endptr != '\0' || val > 65535UL) {
		snprintf(dst, dst_size, "NULL");
		return;
	}
	snprintf(dst, dst_size, "%lu", val);
}

static int flush_insert_batch(MYSQL *con, char *query_string, size_t *qlen, int *row_counter,
			      int lines, time_t starttime)
{
	if(*row_counter == 0)
		return RETVAL_OK;

	if(*qlen + 2 >= QUERY_STRING_SIZE) {
		fprintf(stderr, "! Query buffer overflow while flushing batch.\n");
		return RETVAL_ERROR;
	}
	query_string[(*qlen)++] = ';';
	query_string[*qlen] = '\0';

	fprintf(stderr, "- Processed %d lines in %d seconds, %zu bytes in query  \r",
		lines, (int)(time(NULL) - starttime), *qlen);

	if(mysql_query(con, query_string)) {
		fprintf(stderr, "\n! %s\n", mysql_error(con));
		return RETVAL_ERROR;
	}

	*row_counter = 0;
	*qlen = 0;
	return RETVAL_OK;
}

int import_syslog(struct ipta_db_info *db_info, char *filename)
{
	FILE *logfile = NULL;
	char *line = NULL;
	size_t len = 0;
	ssize_t read;
	int lines = 0;
	int inserted_records = 0;
	int row_counter = 0;
	time_t starttime = 0;
	const char prefix[] = IPTA_LINE_PREFIX;
	char *ipt_pos = NULL;
	char *token = NULL;
	char *log_action = NULL;
	char *log_ifin = NULL;
	char *log_ifout = NULL;
	char *log_mac = NULL;
	char *log_src = NULL;
	char *log_dst = NULL;
	char *log_proto = NULL;
	char *log_src_port = NULL;
	char *log_dst_port = NULL;
	char nullstring[] = "";
	MYSQL *con = NULL;
	char *query_string = NULL;
	size_t qlen = 0;
	int retval = RETVAL_OK;
	
	if(!is_valid_sql_identifier(db_info->table)) {
		fprintf(stderr, "! Invalid table name '%s'.\n", db_info->table);
		return RETVAL_ERROR;
	}

	starttime = time(NULL);
	query_string = malloc(QUERY_STRING_SIZE);
	if(!query_string) {
		fprintf(stderr, "! Failed to allocate memory. Fatal error, exiting.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	// Connect to mysql database
	con = open_db(db_info);
	if(con == NULL) {
		fprintf(stderr, "! Unable to initialize MySQL connection.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	// Open log file and prepare for data
	logfile = fopen(filename, "r");
	if ( logfile == NULL ) {
		fprintf(stderr, "! Error, unable to open syslog file %s.\n", filename);
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
  
	lines = 0;
	inserted_records = 0;
	row_counter = 0;
	
	while ((read = getline(&line, &len, logfile)) != -1) {
		lines++;
		line[strcspn(line, "\r\n")] = '\0';

		ipt_pos = strstr(line, prefix);
		if(ipt_pos && (ipt_pos == line || ipt_pos[-1] == ' ' || ipt_pos[-1] == '\t')) {
			char esc_ifin[64];
			char esc_ifout[64];
			char esc_src[128];
			char esc_dst[128];
			char esc_proto[64];
			char esc_action[64];
			char esc_mac[128];
			char spt_sql[16];
			char dpt_sql[16];
			char src_sql[160];
			char dst_sql[160];
			char row_buf[1024];
			int row_len;

			// Next token after "IPT: " is the action
			log_action = strtok(ipt_pos + strlen(prefix), " \t");
			if(!log_action)
				continue;
			
			// Clear records for next run
			log_ifin = log_ifout = log_mac = log_src = log_dst = 
				log_proto = log_src_port = log_dst_port = nullstring;
			
			while ((token = strtok(NULL, " \t"))) {
				if(!strncmp("ACTION=", token, 7)) {
					log_action = token + strlen("ACTION=");
					continue;
				}
				if(!strncmp("IN=", token, 3)) {
					log_ifin = token + strlen("IN=");
					continue;
				}
				if(!strncmp("OUT=", token, 4)) {
					log_ifout = token + strlen("OUT=");
					continue;
				}
				if(!strncmp("MAC=", token, 4)) {
					log_mac = token + strlen("MAC=");                    
					continue;
				}
				if(!strncmp("SRC=", token, 4)) {
					log_src = token + strlen("SRC=");
					continue;
				}
				if(!strncmp("DST=", token, 4)) {
					log_dst = token + strlen("DST=");
					continue;
				}
				if(!strncmp("PROTO=", token, 6)) {
					log_proto = token + strlen("PROTO=");
					continue;
				}
				if(!strncmp("SPT=", token, 4)) {
					log_src_port = token + strlen("SPT=");
					continue;
				}
				if(!strncmp("DPT=", token, 4)) {
					log_dst_port = token + strlen("DPT=");
					continue;
				}
			}

			escape_field(con, esc_ifin, sizeof(esc_ifin), log_ifin);
			escape_field(con, esc_ifout, sizeof(esc_ifout), log_ifout);
			escape_field(con, esc_src, sizeof(esc_src), log_src);
			escape_field(con, esc_dst, sizeof(esc_dst), log_dst);
			escape_field(con, esc_proto, sizeof(esc_proto), log_proto);
			escape_field(con, esc_action, sizeof(esc_action), log_action);
			escape_field(con, esc_mac, sizeof(esc_mac), log_mac);
			format_port_sql(spt_sql, sizeof(spt_sql), log_src_port);
			format_port_sql(dpt_sql, sizeof(dpt_sql), log_dst_port);

			if(log_src[0] != '\0')
				snprintf(src_sql, sizeof(src_sql), "INET_ATON('%s')", esc_src);
			else
				snprintf(src_sql, sizeof(src_sql), "NULL");

			if(log_dst[0] != '\0')
				snprintf(dst_sql, sizeof(dst_sql), "INET_ATON('%s')", esc_dst);
			else
				snprintf(dst_sql, sizeof(dst_sql), "NULL");

			row_len = snprintf(row_buf, sizeof(row_buf),
					   "\n ( '%s', '%s', %s, %s, %s, %s, '%s', '%s', '%s' )",
					   esc_ifin, esc_ifout, src_sql, spt_sql,
					   dst_sql, dpt_sql, esc_proto, esc_action, esc_mac);
			if(row_len < 0 || (size_t)row_len >= sizeof(row_buf)) {
				fprintf(stderr, "! Formatted log row too long on line %d, skipping.\n", lines);
				continue;
			}

			// Flush batch early if appending this row would exceed buffer size
			if(row_counter > 0 && qlen + (size_t)row_len + 4 >= QUERY_STRING_SIZE) {
				if(flush_insert_batch(con, query_string, &qlen, &row_counter,
						      lines, starttime) != RETVAL_OK) {
					retval = RETVAL_ERROR;
					goto clean_exit;
				}
			}

			if(row_counter == 0) {
				int hdr_len = snprintf(query_string, QUERY_STRING_SIZE,
						       "INSERT INTO `%s` ( if_in, if_out, src_ip, src_prt, dst_ip, "
						       "dst_prt, proto, action, mac) VALUES ",
						       db_info->table);
				if(hdr_len < 0 || (size_t)hdr_len >= QUERY_STRING_SIZE) {
					retval = RETVAL_ERROR;
					goto clean_exit;
				}
				qlen = (size_t)hdr_len;
			} else {
				query_string[qlen++] = ',';
				query_string[qlen++] = '\n';
			}

			memcpy(query_string + qlen, row_buf, (size_t)row_len);
			qlen += (size_t)row_len;
			query_string[qlen] = '\0';
			row_counter++;
			inserted_records++;

			if(row_counter == QUERY_ROW_COUNT) {
				if(flush_insert_batch(con, query_string, &qlen, &row_counter,
						      lines, starttime) != RETVAL_OK) {
					retval = RETVAL_ERROR;
					goto clean_exit;
				}
			}
		}
	}
	
	// Insert any remaining rows not previously inserted
	if(row_counter != 0) {
		if(flush_insert_batch(con, query_string, &qlen, &row_counter,
				      lines, starttime) != RETVAL_OK) {
			retval = RETVAL_ERROR;
			goto clean_exit;
		}
	}
	
	if(mysql_query(con, "COMMIT;")) {
		fprintf(stderr, "%s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	fprintf(stderr, "\n* Processed %d lines in %d seconds\n", 
		lines, (int)(time(NULL) - starttime));
	
	fprintf(stderr, "* Done processing file. %d records inserted in database.\n", inserted_records);
	
clean_exit:
	free(line);
	free(query_string);
	if(con)
		mysql_close(con);
	if(logfile)
		fclose(logfile);
	return retval;
}
