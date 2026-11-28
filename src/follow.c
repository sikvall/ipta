/**********************************************************************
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
 * software. For the terms and conditions for this software you
 * should refer to the "LICENCE" file in the source directory or run
 * a compiled binary with the "--licence" option which will display
 * the licence.
 *
 * Any modifications to this source MUST retain this header. You are
 * however allowed to add below your own changes and redistribute, as
 * long as you do not violate any terms and condition in the LICENCE.
 **********************************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include "ipta.h"

/***********************************************************************
 * The follow function will follow the file given as argument and
 * interprete it and print each logged packet line by line without
 * storing anything in the database. It's just a realtime look at what
 * is logged in a nicely formatted way.
 *
 * PARAMETERS
 *
 * 	char *filename - path/filename of the file to follow
 *
 * 	struct ipta_flags *flags - a struct containing various flags
 * 		that may affect this mode
 *
 * RETURNS
 *
 * 	RETVAL_OK - on success
 *
 * 	RETVAL_ERROR - on error
 *
 **********************************************************************/

int follow(char *filename, 
	   struct ipta_flags   *flags, 
	   struct ipta_db_info *dnsdb) {
	FILE *logfile = NULL;
	int flag_rdns = FLAG_CLEAR;
	char *line = NULL;
	size_t len = HOSTNAME_MAX_LEN;
	ssize_t read;
	const char prefix[] = IPTA_LINE_PREFIX;
	char *ipt_pos;
	char *log_action;
	char *log_ifin;
	char *log_ifout;
	char *log_mac;
	char *log_src;
	char *log_dst;
	char *log_proto;
	char *log_src_port;
	char *log_dst_port;
	char *token;
	char nullstring[] = "";
	int line_count = 0;
	int packet_count = 0;
	char src_hostname[HOSTNAME_MAX_LEN];
	char dst_hostname[HOSTNAME_MAX_LEN];
	int hostname_len = 30;
	int retval = RETVAL_OK;
	int rdns_ret;
	time_t t = 0;
	struct tm tm;
	

	line = calloc(len, 1);
	if(!line) {
		fprintf(stderr, "! ERROR: Memory allocation failed.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	logfile = fopen(filename, "r");
	if(!logfile) {
		fprintf(stderr, "! ERROR: Unable to open the file %s.\n", filename);
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	// Seek to the end of the file unless we have a flag to show the history as well
	if(flags->scan == 0) {
		if(fseek(logfile, 0L, SEEK_END) != 0) {
			fprintf(stderr, "! Error seeking to end of log file. Exiting.\n");
			retval = RETVAL_ERROR;
			goto clean_exit;
		}
	}

	
	// Set the flag if we want RDNS
	if(flags->rdns)
		flag_rdns = FLAG_SET;


	// Actually this goes on until CTRL-C is pressed (unless scan mode),
	// so in follow mode we loop waiting for new lines.
	while (1) {
		read = getline(&line, &len, logfile);

		if(read == -1) {
			if(flags->scan)
				break;
			clearerr(logfile);
			sleep(1);
			continue;
		} else {
			// Strip trailing CR/LF so tokens do not carry newlines
			line[strcspn(line, "\r\n")] = '\0';

			// We only want lines that contain the prefix as a standalone marker
			ipt_pos = strstr(line, prefix);
			if(ipt_pos && (ipt_pos == line || ipt_pos[-1] == ' ' || ipt_pos[-1] == '\t')) {
				log_action = strtok(ipt_pos + strlen(prefix), " \t");
				if(!log_action)
					continue;

				packet_count++;
	
				// Clear records for next run
				log_ifin = log_ifout = log_mac = log_src = log_dst = 
					log_proto = log_src_port = log_dst_port = nullstring;
				src_hostname[0] = '\0';
				dst_hostname[0] = '\0';
		
				// In here we process the known prefixes and the data from each field in the log
				// string. Fields that are not known are just ignored silently. Anything that is
				// changed or added here needs to reflect the database
	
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
						if(flag_rdns) {
							rdns_ret = get_host_by_addr(log_src, src_hostname, hostname_len, dnsdb);
							if(rdns_ret != RETVAL_OK)
								snprintf(src_hostname, sizeof(src_hostname), "%s", log_src);
						}
						continue;
					}
					if(!strncmp("DST=", token, 4)) {
						log_dst = token + strlen("DST=");
						if(flag_rdns) {
							rdns_ret = get_host_by_addr(log_dst, dst_hostname, hostname_len, dnsdb);
							if(rdns_ret != RETVAL_OK)
								snprintf(dst_hostname, sizeof(dst_hostname), "%s", log_dst);
						}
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

				(void)log_mac;

				if(!(flags->no_lo && (!strcmp(log_ifin, "lo") || !strcmp(log_ifout, "lo")))) {
					if(!(flags->no_accept && !strcmp("ACCEPT", log_action))) {
						
						// Time to print the line in a nice formatted way
						t = time(NULL);
						tm = *localtime(&t);
						if(line_count == 0) {
							printf("\n");
							if(flags->no_counter == FLAG_SET) {
								if(flags->no_follow_header != FLAG_SET) {
printf("Time     IF       Source                          Port Destination                     Port Proto      Action    \n");
printf("-------- -------- ------------------------------ ----- ------------------------------ ----- ---------- ----------\n");
								}

							}
							else {
								if(flags->no_follow_header != FLAG_SET) {
printf("Time     Count    IF       Source                          Port Destination                     Port Proto      Action    \n");
printf("-------- -------- -------- ------------------------------ ----- ------------------------------ ----- ---------- ----------\n");
								}
							}
						}
	
						line_count++;
	
						if(line_count >= 20)
							line_count = 0;
						if(flags->no_counter == FLAG_SET) {
							printf("%02d:%02d:%02d %-8s %-30s %5d %-30s %5d %-10s %-10s\n",
							       tm.tm_hour, tm.tm_min, tm.tm_sec,
							       strcmp("", log_ifin) ? log_ifin : log_ifout,
							       flag_rdns ? src_hostname : log_src,
							       atoi(log_src_port),
							       flag_rdns ? dst_hostname : log_dst,
							       atoi(log_dst_port),
							       log_proto,
							       log_action);
						} else {
							printf("%02d:%02d:%02d %8d %-8s %-30s %5d %-30s %5d %-10s %-10s\n",
							       tm.tm_hour, tm.tm_min, tm.tm_sec,
							       packet_count,
							       strcmp("", log_ifin) ? log_ifin : log_ifout,
							       flag_rdns ? src_hostname : log_src,
							       atoi(log_src_port),
							       flag_rdns ? dst_hostname : log_dst,
							       atoi(log_dst_port),
							       log_proto,
							       log_action);
						}
					}
				}
			}
		}
	}
	
clean_exit:
	if(logfile)
		fclose(logfile);
	free(line);

	return retval;
}
