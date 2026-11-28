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
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <sys/stat.h>
//#include <my_global.h>
//#include <mysql.h>
#include "ipta.h"

int is_valid_sql_identifier(const char *name)
{
	size_t i, len;

	if(name == NULL)
		return 0;

	len = strlen(name);
	if(len == 0 || len > 64)
		return 0;

	for(i = 0; i < len; i++) {
		unsigned char c = (unsigned char)name[i];
		if(!(isalnum(c) || c == '_' || c == '-' || c == '$'))
			return 0;
	}
	return 1;
}

static MYSQL *connect_db_server(struct ipta_db_info *db)
{
	MYSQL *con = NULL;

	con = mysql_init(NULL);
	if(con == NULL) {
		fprintf(stderr, "! Error, unable to initiate MySQL.\n");
		return NULL;
	}

	if(mysql_real_connect(con, db->host, db->user, db->pass,
			      NULL, 0, NULL, 0) == NULL) {
		fprintf(stderr, "! Unable to connect to database.\n");
		fprintf(stderr, "  Error: %s\n", mysql_error(con));
		mysql_close(con);
		return NULL;
	}

	return con;
}


/***********************************************************************
 * open_db
 *
 * DESCRIPTION
 *
 * This is a simple helper function that will open the con, select the
 * right database from the parameters given in the ipta_db_info
 * struct. Upon success it will return a MYSQL *con object. In failure
 * it will just return NULL.
 * 
 * PARAMETERS 
 *
 * struct ipta_db_info *db - a pointer to a struct containing
 *                           necessary information.
 *
 * RETURNS
 *
 * Upon Success: A MYSQL *con object pointer.
 *
 * Upon Failure: NULL
 *
 * OBSERVE! 
 *
 * The caller must take care to destroy the con object themselves when
 * done with it because this function will do nothing of the kind.
 ***********************************************************************/
MYSQL *open_db(struct ipta_db_info *db) 
{ 
	MYSQL *con = NULL; 
	char query_string[QUERY_STRING_SIZE];

	if(!is_valid_sql_identifier(db->name)) {
		fprintf(stderr, "! Invalid database name '%s'.\n", db->name);
		return NULL;
	}
	
	con = connect_db_server(db);
	if(con == NULL) {
		return NULL;
	}
	
	// Select the indicated database
	snprintf(query_string, sizeof(query_string), "USE `%s`;", db->name);
	if(mysql_query(con, query_string)) {
		fprintf(stderr, "! Database %s not found, or not possible to connect.\n", db->name);
		fprintf(stderr, "  Error: %s\n", mysql_error(con));
		mysql_close(con);
		return NULL;
	}

	// If all is OK we end up here, NOT destroying the con object
	return con;
}

int create_db(struct ipta_db_info *db)
{
	MYSQL *con = NULL;
	char *query = NULL;
	char esc_user[IPTA_DB_INFO_STRLEN * 2 + 1];
	char esc_pass[IPTA_DB_INFO_STRLEN * 2 + 1];
	int retval = RETVAL_OK;

	if(!is_valid_sql_identifier(db->name)) {
		fprintf(stderr, "! Invalid database name '%s'.\n", db->name);
		return RETVAL_ERROR;
	}

	// Connect to the server without selecting the (not-yet-existing) database
	con = connect_db_server(db);
	if(!con) {
		fprintf(stderr, "! Failed to connect to the database server, exiting.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	query = malloc(QUERY_STRING_SIZE);
	if(!query) {
		fprintf(stderr, "! Allocation failed, must exit.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	snprintf(query, QUERY_STRING_SIZE, "CREATE DATABASE `%s`;", db->name);
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Error, unable to create database '%s'.\n"
			"  Error: %s.\n", db->name, mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	mysql_real_escape_string(con, esc_user, db->user, (unsigned long)strlen(db->user));
	mysql_real_escape_string(con, esc_pass, db->pass, (unsigned long)strlen(db->pass));

	snprintf(query, QUERY_STRING_SIZE,
		 "CREATE USER IF NOT EXISTS '%s'@'localhost' IDENTIFIED BY '%s';",
		 esc_user, esc_pass);
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Error, unable to create user.\n"
			"  Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	snprintf(query, QUERY_STRING_SIZE,
		 "GRANT ALL PRIVILEGES ON `%s`.* TO '%s'@'localhost';",
		 db->name, esc_user);
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Error, unable to grant privileges.\n"
			"  Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	if(mysql_query(con, "FLUSH PRIVILEGES;")) {
		fprintf(stderr, "! Error, unable to flush privileges.\n"
			"  Error: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

clean_exit:
	if(con)
		mysql_close(con);
	free(query);

	return retval;
}



/***********************************************************************
 * create_table
 *
 * The function create_table creates a new table in the existing
 * database with the correct number of columns and their definitions
 * to be used by ipta
 ***********************************************************************/
int create_table(struct ipta_db_info *db)
{
	char *query = NULL;
	MYSQL *con = NULL;
	int retval = RETVAL_OK;

	if(!is_valid_sql_identifier(db->table)) {
		fprintf(stderr, "! Invalid table name '%s'.\n", db->table);
		return RETVAL_ERROR;
	}

	con = open_db(db);
	if(!con) {
		fprintf(stderr, "! Unable to open database connection, giving up!\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	// Just grab some heap
	query = malloc(QUERY_STRING_SIZE);
	if(query == NULL) {
		fprintf(stderr, "! ERROR: Unable to allocate memory, exiting!\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	// Create the SQL to create the table.
	snprintf(query, QUERY_STRING_SIZE,
		 "CREATE TABLE `%s` ("					\
		 "id int(11) PRIMARY KEY NOT NULL AUTO_INCREMENT,"	\
		 "timestamp timestamp NOT NULL DEFAULT CURRENT_TIMESTAMP," \
		 "if_in varchar(10) DEFAULT NULL,"			\
		 "if_out varchar(10) DEFAULT NULL,"			\
		 "src_ip int(10) unsigned DEFAULT NULL,"			\
		 "src_prt int(10) unsigned DEFAULT NULL,"		\
		 "dst_ip int(10) unsigned DEFAULT NULL,"			\
		 "dst_prt int(10) unsigned DEFAULT NULL,"		\
		 "proto varchar(10) DEFAULT NULL,"			\
		 "action varchar(10) DEFAULT NULL,"			\
		 "mac varchar(41) DEFAULT NULL);",
		 db->table);
	
	if(mysql_query(con, query)) {
		fprintf(stderr, "! Query not accepted from database.\n");
		fprintf(stderr, "! %s\n", mysql_error(con));
		
		// Set error condition and then clean_exit
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	fprintf(stderr, "* Table '%s' created in database '%s' which you may now use.\n", 
		db->table, db->name);
	

	// Clear things up and exit with return value previously set
clean_exit:
	if(con)
		mysql_close(con);
	free(query);
	
	return retval;
}



/**********************************************************************
 * delete_table
 *
 * This function will perform a drop table on the selected table. This
 * is different from the clear_table function in that the table do not
 * remain after running this. When this is done you may need to create
 * a new table in order to use ipta again.
 *********************************************************************/
int delete_table(struct ipta_db_info *db)
{
	MYSQL *con = NULL;
	char *query = NULL;
	int retval = RETVAL_OK;

	if(!is_valid_sql_identifier(db->table)) {
		fprintf(stderr, "! Invalid table name '%s'.\n", db->table);
		return RETVAL_ERROR;
	}
	
	// Connect to mysql database
	con = open_db(db);
	if(con == NULL) {
		fprintf(stderr, "! ERROR: Unable to initialize MySQL connection.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	query = calloc(QUERY_STRING_SIZE, 1);
	if(!query) {
		fprintf(stderr, "! Error: Failed allocation, exit now.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	snprintf(query, QUERY_STRING_SIZE, "DROP TABLE `%s`;", db->table);
	if(mysql_query(con, query)) {
		fprintf(stderr, "%s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	fprintf(stderr,"* Table %s deleted from database %s.\n",
		db->table, db->name);
	
clean_exit:
	free(query);
	if(con)
		mysql_close(con);
	return retval;
}



/**********************************************************************
 * list_tables
 *
 * This function will just list the current tables in the database for
 * the user so he can check what tables he has been using. It will
 * also show the number of records in each database so it is possible
 * to detect any databases that are currently not in use.
 *********************************************************************/
int list_tables(struct ipta_db_info *db_info)
{
	MYSQL *con = NULL;
	char *query = NULL;
	int retval = RETVAL_OK;
	MYSQL_ROW row;
	MYSQL_RES *result = NULL;
	int i = 0;
	int num_fields = 0;
	int row_counter = 0;

	// Connect to mysql database
	con = open_db(db_info);
	if(con == NULL) {
		fprintf(stderr, "ERROR: Unable to initialize MySQL connection.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
  
	query = calloc(QUERY_STRING_SIZE, 1);
	if(!query) {
		fprintf(stderr, "! Error, allocation failed, exiting.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	snprintf(query, QUERY_STRING_SIZE, "SHOW TABLES;");
	if(mysql_query(con, query)) {
		fprintf(stderr, "%s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
  
	result = mysql_store_result(con);
	if(!result) {
		fprintf(stderr, "! Failed to store result: %s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	num_fields = (int)mysql_num_fields(result);

	while ((row = mysql_fetch_row(result))) { 
		row_counter++;
		for(i = 0; i < num_fields; i++) { 
			printf("  %3d: %s ", row_counter, row[i] ? row[i] : "NULL"); 
		} 
		printf("\n"); 
	}

clean_exit:
	if(result)
		mysql_free_result(result);
	free(query);
	if(con)
		mysql_close(con);
	
	return retval;
}



/**********************************************************************
 * clear_database
 *
 * This function clears the database from all data, it does not drop
 * the database, just delete the already populated data in it in order
 * to make it ready to receive new data.
 *********************************************************************/
int clear_database(struct ipta_db_info *db_info)
{
	MYSQL *con = NULL;
	char *query = NULL;
	int retval = RETVAL_OK;

	if(!is_valid_sql_identifier(db_info->table)) {
		fprintf(stderr, "! Invalid table name '%s'.\n", db_info->table);
		return RETVAL_ERROR;
	}

	query = calloc(QUERY_STRING_SIZE, 1);
	if(!query) {
		fprintf(stderr, "! Error, failed allocation of memory.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	// Connect to mysql database
	con = open_db(db_info);
	if(con == NULL) {
		fprintf(stderr, "ERROR: Unable to initialize MySQL connection.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
  
	// Empty the table before populating it with new data if flag set
	snprintf(query, QUERY_STRING_SIZE, "DELETE FROM `%s`;", db_info->table);
	if(mysql_query(con, query)) {
		fprintf(stderr, "%s\n", mysql_error(con));
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

clean_exit:
	free(query);
	if(NULL != con)
		mysql_close(con);

	return retval;
}
