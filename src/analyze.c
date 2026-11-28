/**********************************************************************
 * analyze.c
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

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <mysql.h>
#include "ipta.h"

static const char *safe_str(const char *s)
{
	return s ? s : "";
}

static int safe_atoi(const char *s)
{
	return s ? atoi(s) : 0;
}

int analyze(struct ipta_db_info *db, 
	    struct ipta_flags *flags, 
	    int analyze_limit, 
	    struct ipta_db_info *dnsdb) 
{
	char *query = NULL;
	MYSQL *con = NULL;
	MYSQL_RES *result = NULL;
	MYSQL_ROW row = 0;
	char src_ip_hostname[HOSTNAME_MAX_LEN];
	char dst_ip_hostname[HOSTNAME_MAX_LEN];
	int rdns_flg[2];
	int retval = RETVAL_OK;
	const char *icmp_accept_filter = (flags && flags->no_accept) ? "AND action<>'ACCEPT' " : "";
	const char *if_lo_filter = (flags && flags->no_lo) ?
		"AND COALESCE(if_in,'')<>'lo' AND COALESCE(if_out,'')<>'lo' " : "";

	if(!is_valid_sql_identifier(db->table)) {
		fprintf(stderr, "! Invalid table name '%s'.\n", db->table);
		return RETVAL_ERROR;
	}
	
	// Allocate memory for the query string
	query = malloc(QUERY_STRING_SIZE);
	if(!query) {
		fprintf(stderr, "! Memory allocation failed.\n");
		retval = RETVAL_ERROR; 
		goto clean_exit;
	}

	// Open the con to process queries
	con = open_db(db);
	if(!con) {
		fprintf(stderr, "! Unable to initialize MySQL connection.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
  
	// Query 1: Top culprits ordered by source ip, destination port, action taken and protocol
	snprintf(query, QUERY_STRING_SIZE,
		 "SELECT COUNT(*), INET_NTOA(src_ip), MAX(src_prt), INET_NTOA(dst_ip), dst_prt, proto, "
		 "action FROM `%s` WHERE action<>'ACCEPT' AND COALESCE(if_in,'')<>'lo' AND COALESCE(if_out,'')<>'lo' "
		 "GROUP BY src_ip, dst_ip, dst_prt, action, proto ORDER BY COUNT(*) DESC LIMIT %d;",
		 db->table, analyze_limit);
	
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Query not accepted from database.\n");
		fprintf(stderr, "  %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Failed to retrieve result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	printf("\nShowing denied traffic grouped by IP, destination port, action taken and protocol.\n");
	printf(" Count Source IP                 SPort Dest IP                   DPort Proto  Action\n");
	printf("------ ------------------------- ----- ------------------------- ----- ------ ----------\n");
	while((row = mysql_fetch_row(result))) {
		rdns_flg[0] = rdns_flg[1] = FLAG_CLEAR;
		if(flags && flags->rdns) {
			if(row[1] && get_host_by_addr(row[1], src_ip_hostname, 25, dnsdb) == RETVAL_OK)
				rdns_flg[0] = FLAG_SET;
			if(row[3] && get_host_by_addr(row[3], dst_ip_hostname, 25, dnsdb) == RETVAL_OK)
				rdns_flg[1] = FLAG_SET;
		}
		printf("%6d %-25s %5d %-25s %5d %-6s %-10s\n", 
		       safe_atoi(row[0]), rdns_flg[0] ? src_ip_hostname : safe_str(row[1]),
		       safe_atoi(row[2]), rdns_flg[1] ? dst_ip_hostname : safe_str(row[3]),
		       safe_atoi(row[4]), safe_str(row[5]), safe_str(row[6]));
	}
	mysql_free_result(result);
	result = NULL;
	
	// Query 2: ICMP protocol statistics
	snprintf(query, QUERY_STRING_SIZE,
		 "SELECT COUNT(*), INET_NTOA(src_ip), INET_NTOA(dst_ip), action FROM `%s` WHERE proto='ICMP' "
		 "AND COALESCE(if_in,'')<>'lo' AND COALESCE(if_out,'')<>'lo' %s"
		 "GROUP BY src_ip, dst_ip, action ORDER BY COUNT(*) DESC LIMIT %d;",
		 db->table, icmp_accept_filter, analyze_limit);
	
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Query not accepted from database.\n");
		fprintf(stderr, "! %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Failed to retrieve result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	printf("\nShowing ICMP traffic statistics\n");
	printf(" Count Source IP                 Dest IP                   Action    \n");
	printf("------ ------------------------- ------------------------- ----------\n");
	while((row = mysql_fetch_row(result))) {
		rdns_flg[0] = rdns_flg[1] = FLAG_CLEAR;
		if(flags && flags->rdns) {
			if(row[1] && get_host_by_addr(row[1], src_ip_hostname, 25, dnsdb) == RETVAL_OK)
				rdns_flg[0] = FLAG_SET;
			if(row[2] && get_host_by_addr(row[2], dst_ip_hostname, 25, dnsdb) == RETVAL_OK)
				rdns_flg[1] = FLAG_SET;
		}
		printf("%6d %-25s %-25s %-10s\n", 
		       safe_atoi(row[0]), rdns_flg[0] ? src_ip_hostname : safe_str(row[1]),
		       rdns_flg[1] ? dst_ip_hostname : safe_str(row[2]), safe_str(row[3]));
	}
	mysql_free_result(result);
	result = NULL;
	
	// Query 3: Not accepted packets ordered by destination port, action, protocol
	snprintf(query, QUERY_STRING_SIZE,
		 "SELECT COUNT(*), dst_prt, proto, action FROM `%s` "
		 "WHERE COALESCE(if_in,'')<>'lo' AND COALESCE(if_out,'')<>'lo' "
		 "AND action<>'ACCEPT' GROUP BY dst_prt, action, proto ORDER BY COUNT(*) DESC LIMIT %d;",
		 db->table, analyze_limit);
	
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Query not accepted from database.\n");
		fprintf(stderr, "! %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Failed to retrieve result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	printf("\nMost denied ports\n");
	printf(" Count   DPort   Proto    Action       \n");
	printf("------   -----   ------   ----------   \n");
	while((row = mysql_fetch_row(result))) {
		printf("%6d    %5d   %-6s   %-10s\n", 
		       safe_atoi(row[0]), safe_atoi(row[1]), safe_str(row[2]), safe_str(row[3]));
	}
	
	mysql_free_result(result);
	result = NULL;
	
	// Query 4: Shows invalid packets ordered by src ip, destination port, and protocol.
	snprintf(query, QUERY_STRING_SIZE,
		 "SELECT COUNT(*), INET_NTOA(src_ip), MAX(src_prt), INET_NTOA(dst_ip), dst_prt, proto FROM `%s` "
		 "WHERE COALESCE(if_in,'')<>'lo' AND COALESCE(if_out,'')<>'lo' AND action='INVALID' "
		 "GROUP BY src_ip, dst_ip, dst_prt, proto ORDER BY COUNT(*) DESC LIMIT %d;",
		 db->table, analyze_limit);
	
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Query not accepted from database.\n");
		fprintf(stderr, "! %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Failed to retrieve result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	printf("\nMost invalid packets comes from\n");
	printf(" Count   Source IP                   SPort   Dest IP                     DPort   Proto    \n");
	printf("------   -------------------------   -----   -------------------------   -----   ------   \n");
	
	while((row = mysql_fetch_row(result))) {
		rdns_flg[0] = rdns_flg[1] = FLAG_CLEAR;
		if(flags && flags->rdns) {
			if(row[1] && get_host_by_addr(row[1], src_ip_hostname, 25, dnsdb) == RETVAL_OK)
				rdns_flg[0] = FLAG_SET;
			if(row[3] && get_host_by_addr(row[3], dst_ip_hostname, 25, dnsdb) == RETVAL_OK)
				rdns_flg[1] = FLAG_SET;
		}
		printf("%6d   %-25s   %5d   %-25s   %5d   %-6s   \n", 
		       safe_atoi(row[0]), rdns_flg[0] ? src_ip_hostname : safe_str(row[1]),
		       safe_atoi(row[2]), rdns_flg[1] ? dst_ip_hostname : safe_str(row[3]),
		       safe_atoi(row[4]), safe_str(row[5]));
	}
	mysql_free_result(result);
	result = NULL;
	
	// Query 5: Not accepted packets ordered by interface, reason and protocol
	snprintf(query, QUERY_STRING_SIZE,
		 "SELECT COUNT(*), if_in, action, proto FROM `%s` WHERE action<>'ACCEPT' %s"
		 "GROUP BY if_in, action, proto ORDER BY COUNT(*) DESC LIMIT %d;",
		 db->table, if_lo_filter, analyze_limit);
	
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Query not accepted from database.\n");
		fprintf(stderr, "! %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Failed to retrieve result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	printf("\nInterface statistics\n");
	printf(" Count   IF In        Action       Proto\n");
	printf("------   ----------   ----------   -----\n");
	while((row = mysql_fetch_row(result))) {
		printf("%6d   %-10s   %-10s   %-6s   \n", 
		       safe_atoi(row[0]), safe_str(row[1]), safe_str(row[2]), safe_str(row[3]));
	}
	mysql_free_result(result);
	result = NULL;

	// Query 6: Destination ports with denied traffic and their actions
	snprintf(query, QUERY_STRING_SIZE,
		 "SELECT COUNT(*), dst_prt, action FROM `%s` "
		 "WHERE COALESCE(if_in,'')<>'lo' AND COALESCE(if_in,'')<>'' AND action<>'ACCEPT' "
		 "GROUP BY dst_prt, action ORDER BY COUNT(*) DESC LIMIT %d;",
		 db->table, analyze_limit);

	if(mysql_query(con, query)) {
		fprintf(stderr, "! Query not accepted from database.\n");
		fprintf(stderr, "! %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Failed to retrieve result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	printf("\nInvalid and denied packets per port and action taken\n");
	printf(" Count   DPort   Action\n");
	printf("------   -----   ----------\n");
	while((row = mysql_fetch_row(result))) {
		printf("%6d   %5d   %-10s   \n",
		       safe_atoi(row[0]), safe_atoi(row[1]), safe_str(row[2]));
	}
	mysql_free_result(result);
	result = NULL;

clean_exit:

	free(query);
	if(result)
		mysql_free_result(result);
	if(con)
		mysql_close(con);

	return retval;
}
