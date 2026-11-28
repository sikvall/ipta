/**********************************************************************
 * dns_cache.c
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

#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <mysql.h>
#include "ipta.h"

int dns_dump_cache(struct ipta_db_info *db)
{
	MYSQL *con = NULL;
	MYSQL_RES *result = NULL;
	MYSQL_ROW row = 0;
	int retval = RETVAL_OK;
	char *query = NULL;

	if(!is_valid_sql_identifier(db->table)) {
		fprintf(stderr, "! Invalid DNS table name '%s'.\n", db->table);
		return RETVAL_ERROR;
	}

	con = open_db(db);
	if(!con) {
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	query = malloc(QUERY_STRING_SIZE);
	if(!query) {
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	snprintf(query, QUERY_STRING_SIZE,
		 "SELECT INET_NTOA(ip),host FROM `%s` ORDER BY ip;",
		 db->table);
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Error retrieving result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	// Produce output for the results, row by row
	while((row = mysql_fetch_row(result))) {
		// Filter out NULLs and entries that are just IP numbers and do not reverse
		if(row[0] && row[1] && strcmp(row[0], row[1]))
			printf("%20s    %-50s\n", row[0], row[1]);
	}
	mysql_free_result(result);
	result = NULL;

clean_exit:
	if(result)
		mysql_free_result(result);
	if(con)
		mysql_close(con);
	free(query);

	return retval;
}



/*****************************************************************************
 * dns_cache_create_table creates a new table and populates it with
 * the necessary parts to be used later as a dns_cache for the ipta
 * system
 *****************************************************************************/
int dns_cache_create_table(struct ipta_db_info *db) 
{
	char *query_string = NULL;
	MYSQL *con = NULL;
	int retval = RETVAL_OK;

	if(!is_valid_sql_identifier(db->table)) {
		fprintf(stderr, "! Invalid DNS table name '%s'.\n", db->table);
		return RETVAL_ERROR;
	}
	
	query_string = calloc(1, QUERY_STRING_SIZE);
	if(NULL == query_string) {
		fprintf(stderr, "! Error, unable to allocate memory. Quitting!\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	con = open_db(db);
	if(!con) {
		fprintf(stderr, "! Error, unable to open database.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	// Create the query needed to create the database table
	snprintf(query_string, QUERY_STRING_SIZE,
		 "CREATE TABLE `%s` ("			      \
		 "ip INT(10) UNSIGNED PRIMARY KEY NOT NULL,"	\
		 "host VARCHAR(256) DEFAULT NULL,"		\
		 "ttl TIMESTAMP DEFAULT CURRENT_TIMESTAMP);",
		 db->table);
	
	// Attempt to create the table
	if(mysql_query(con, query_string)) {
		fprintf(stderr, 
			"! Unable to create table.\n"	\
			"  Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	fprintf(stderr, "+ Table %s created in database %s.\n",
		db->table, db->name);

	// Table is created, clean up and exit nicely
	retval = RETVAL_OK;
	
	// Return resources, clean up and return to caller with retval
clean_exit:
	free(query_string);
	if(con) 
		mysql_close(con);

	return retval;
}


/***********************************************************************
 * dns_cache_add
 *
 * Adds a record to the ipta DNS cache system.
 *
 ***********************************************************************/
int dns_cache_add(struct ipta_db_info *db, const char *ip_address, const char *hostname) 
{
	char *query_string = NULL;
	char *esc_ip = NULL;
	char *esc_host = NULL;
	size_t ip_len, host_len;
	MYSQL *con = NULL;
	int retval = RETVAL_OK;
	int written;

	if(!ip_address || !hostname || !is_valid_sql_identifier(db->table)) {
		fprintf(stderr, "! Invalid arguments to dns_cache_add.\n");
		return RETVAL_ERROR;
	}
	
	query_string = calloc(1, QUERY_STRING_SIZE);
	if(!query_string) {
		fprintf(stderr, "! Unable to allocate memory!\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	ip_len = strlen(ip_address);
	host_len = strlen(hostname);
	esc_ip = malloc(ip_len * 2 + 1);
	esc_host = malloc(host_len * 2 + 1);
	if(!esc_ip || !esc_host) {
		fprintf(stderr, "! Unable to allocate memory!\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	/* Initialize database object */
	con = open_db(db);
	if(con == NULL) {
		fprintf(stderr, "! Unable to initialize MySQL connection.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	mysql_real_escape_string(con, esc_ip, ip_address, (unsigned long)ip_len);
	mysql_real_escape_string(con, esc_host, hostname, (unsigned long)host_len);
	
	// Attempt to update the key
	written = snprintf(query_string, QUERY_STRING_SIZE,
			   "REPLACE INTO `%s` (ip, host, ttl) VALUES ("	\
			   "INET_ATON('%s'), '%s', NOW());",
			   db->table, esc_ip, esc_host);
	if(written < 0 || written >= QUERY_STRING_SIZE) {
		fprintf(stderr, "! Query string too long in dns_cache_add.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	if(mysql_query(con, query_string)) {
		fprintf(stderr, 
			"! Unable to perform insertion into table.\n"	\
			"  Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
clean_exit:
	free(esc_ip);
	free(esc_host);
	free(query_string);
	if(con)
		mysql_close(con);
	return retval;
}





/***********************************************************************
 * dns_cache_get
 *
 * DESCRIPTION
 *
 * Takes a db_info object, a pointer to a string containing an IP
 * address in dotted format notation, a destination buffer and its size
 * where the hostname will be written if found, and a ttl in hours.
 *
 * Returns RETVAL_OK if found, RETVAL_WARN if not found, or RETVAL_ERROR
 * on database/argument error.
 ***********************************************************************/
int dns_cache_get(struct ipta_db_info *db, const char *ip_address, 
		  char *hostname, size_t hostname_size, int ttl) 
{
	char *query_string = NULL;
	char *esc_ip = NULL;
	size_t ip_len;
	MYSQL *con = NULL;
	int retval = RETVAL_OK;
	MYSQL_RES *result = NULL;
	MYSQL_ROW row = 0;
	int written;

	if(!hostname || hostname_size == 0) {
		return RETVAL_ERROR;
	}
	hostname[0] = '\0';

	if(!ip_address || !is_valid_sql_identifier(db->table) || ttl < 0) {
		return RETVAL_ERROR;
	}
	
	// Allocate memory
	query_string = malloc(QUERY_STRING_SIZE);
	ip_len = strlen(ip_address);
	esc_ip = malloc(ip_len * 2 + 1);
	if(!query_string || !esc_ip) {
		fprintf(stderr, "! Allocation failed!\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	// Initialize database object
	con = open_db(db);
	if(con == NULL) {
		fprintf(stderr, "! Unable to initialize MySQL connection.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	mysql_real_escape_string(con, esc_ip, ip_address, (unsigned long)ip_len);
	
	// Attempt to query database
	written = snprintf(query_string, QUERY_STRING_SIZE,
			   "SELECT host FROM `%s` "			\
			   "WHERE ip=INET_ATON('%s') "			\
			   "AND ttl > NOW() - INTERVAL %d HOUR;",
			   db->table, esc_ip, ttl);
	if(written < 0 || written >= QUERY_STRING_SIZE) {
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	if(mysql_query(con, query_string)) {
		fprintf(stderr, 
			"! Querying database failed.\n"
			"  Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Failed to retrieve result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	row = mysql_fetch_row(result);
	if(row && row[0]) {
		snprintf(hostname, hostname_size, "%s", row[0]);
		retval = RETVAL_OK;
	} else {
		hostname[0] = '\0';
		retval = RETVAL_WARN;
	}
	
clean_exit:
	free(esc_ip);
	free(query_string);
	if(result)
		mysql_free_result(result);
	if(con)
		mysql_close(con);
	
	return retval;
}


/***********************************************************************
 * Drop any record that has an expired TTL in the database when this
 * function is called.
 *
 * RETURNS
 *
 * RETVAL_OK on success, RETVAL_ERROR on failure.
 ***********************************************************************/
int dns_cache_prune(struct ipta_db_info *db, int ttl) 
{ 
	MYSQL *con = NULL;
	int retval = RETVAL_OK;
	char *query = NULL;

	if(!is_valid_sql_identifier(db->table) || ttl < 0) {
		fprintf(stderr, "! Invalid arguments to dns_cache_prune.\n");
		return RETVAL_ERROR;
	}
	
	con = open_db(db);
	if(!con) {
		fprintf(stderr, "! Unable to open database.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	query = calloc(1, QUERY_STRING_SIZE);
	if(!query) {
		fprintf(stderr, "! Error, unable to allocate memory.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	snprintf(query, QUERY_STRING_SIZE,
		 "DELETE FROM `%s` "			\
		 "WHERE ttl < NOW() - INTERVAL %d HOUR;",
		 db->table, ttl);

	if(mysql_query(con, query)) {
		fprintf(stderr, "! Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	retval = RETVAL_OK;
	
clean_exit:
	free(query);
	if(con)
		mysql_close(con);

	return retval;
}

/**********************************************************************
 * Delete a table pointed out by the struct and return success
 * RETVAL_OK if all went well or error code if there was a problem.
 **********************************************************************/
int dns_cache_delete_table(struct ipta_db_info *db) 
{
	MYSQL *con = NULL;
	int retval = RETVAL_OK;
	char *query = NULL;

	if(!is_valid_sql_identifier(db->table)) {
		fprintf(stderr, "! Invalid DNS table name '%s'.\n", db->table);
		return RETVAL_ERROR;
	}
	
	con = open_db(db);
	if(!con) {
		fprintf(stderr, "! Unable to open database.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	query = calloc(1, QUERY_STRING_SIZE);
	if(!query) {
		fprintf(stderr, "! Error, unable to allocate memory.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	snprintf(query, QUERY_STRING_SIZE, "DROP TABLE `%s`;", db->table);

	if(mysql_query(con, query)) {
		fprintf(stderr, "! Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	retval = RETVAL_OK;
	
clean_exit:
	free(query);
	if(con)
		mysql_close(con);

	return retval;
}


/***********************************************************************
 * Clear the entire table which removes all records but lets the table
 * remain to be populated by new records.
 ***********************************************************************/
int dns_cache_clear_table(struct ipta_db_info *db) 
{
	MYSQL *con = NULL;
	int retval = RETVAL_OK;
	char *query = NULL;

	if(!is_valid_sql_identifier(db->table)) {
		fprintf(stderr, "! Invalid DNS table name '%s'.\n", db->table);
		return RETVAL_ERROR;
	}

	con = open_db(db);
	if(!con) {
		fprintf(stderr, "! Unable to open database.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	query = calloc(1, QUERY_STRING_SIZE);
	if(!query) {
		fprintf(stderr, "! Error, unable to allocate memory.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	snprintf(query, QUERY_STRING_SIZE, "DELETE FROM `%s`;", db->table);

	if(mysql_query(con, query)) {
		fprintf(stderr, "! Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	retval = RETVAL_OK;

clean_exit:
	free(query);
	if(con)
		mysql_close(con);

	return retval;
}
