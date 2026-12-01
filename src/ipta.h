/**********************************************************************
 * ipta.h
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
 * software. For the terms and conditions for this software you
 * should refer to the "LICENCE" file in the source directory or run
 * a compiled binary with the "--licence" option which will display
 * the licence.
 *
 * Any modifications to this source MUST retain this header. You are
 * however allowed to add below your own changes and redistribute, as
 * long as you do not violate any terms and condition in the LICENCE.
 **********************************************************************/

#ifndef IPTA_H
#define IPTA_H

#include <stddef.h>
#include <netdb.h>
#include <mysql.h>

/* Overall generic defines */
#define IPTA_VERSION "ipta version Release-V0.3.4\n"

/* Specific error defines */
#define ERROR_FILE_OPEN -1

/* Ipta defines */
#define ACTION_IMPORT 1
#define IPTA_LINE_PREFIX "IPT: "
#define QUERY_STRING_SIZE 32768
#define QUERY_ROW_COUNT 100

/* Database defaults */
#define DEFAULT_DB_HOSTNAME "localhost"
#define DEFAULT_DB_USERNAME "ipta"
#define DEFAULT_DB_PASSWORD "ipta"
#define DEFAULT_DB_NAME "ipta"
#define DEFAULT_DB_TABLENAME "logs"
#define DEFAULT_DNS_TTL (24 * 14)

/* Flags */
#define FLAG_SET 1
#define FLAG_CLEAR 0

/* Defined return values from functions and from the application
   itself */
#define RETVAL_OK 0
#define RETVAL_WARN 10
#define RETVAL_ERROR 20
#define RETVAL_NONAME 1

/* Specific defines */
#ifdef NI_MAXHOST
#define HOSTNAME_MAX_LEN NI_MAXHOST
#else
#define HOSTNAME_MAX_LEN 1025
#endif
#define ANALYZE_LIMIT_MAX 1000
#define CONFIG_FILE_PATH "~/.ipta"

struct ipta_flags {
	int no_lo;
	int no_follow_header;
	int no_counter;
	int rdns;
	int no_accept;
	int scan;
};

#define IPTA_DB_INFO_STRLEN 256
struct ipta_db_info {
	char host[IPTA_DB_INFO_STRLEN];
	char user[IPTA_DB_INFO_STRLEN];
	char pass[IPTA_DB_INFO_STRLEN];
	char name[IPTA_DB_INFO_STRLEN];
	char table[IPTA_DB_INFO_STRLEN];
	int ttl;
};

struct ipta_config {
	char db_host[IPTA_DB_INFO_STRLEN];
	char db_user[IPTA_DB_INFO_STRLEN];
	char db_pass[IPTA_DB_INFO_STRLEN];
	char db_name[IPTA_DB_INFO_STRLEN];
	char db_table[IPTA_DB_INFO_STRLEN];
	struct ipta_flags *flags;
};

/* Function declarations */
int is_valid_sql_identifier(const char *name);
int analyze(struct ipta_db_info *db, struct ipta_flags *flags, int analyze_limit, 
	    struct ipta_db_info *dns);
MYSQL *open_db(struct ipta_db_info *db);
int create_db(struct ipta_db_info *db);
int create_table(struct ipta_db_info *db);
int delete_table(struct ipta_db_info *db);
int list_tables(struct ipta_db_info *db);
int clear_database(struct ipta_db_info *db);
int follow(char *filename, struct ipta_flags *flags, struct ipta_db_info *dns);
int tui_run(const char *filename, struct ipta_flags *flags, struct ipta_db_info *dns);
char *dns_host_trim(char *s, int maxlen);
int get_host_by_addr(const char *ip_address, char *hostname, int maxlen, struct ipta_db_info *db);
int import_syslog(struct ipta_db_info *db, char *filename);
void print_license(void);
void print_usage(void);
void print_help(void);

/* dns cache prototypes */
int dns_dump_cache(struct ipta_db_info *db);
int dns_cache_create_table(struct ipta_db_info *db);
int dns_cache_add(struct ipta_db_info *db, const char *ip_address, const char *hostname);
int dns_cache_get(struct ipta_db_info *db, const char *ip_address, char *hostname, size_t hostname_size, int ttl);
int dns_cache_delete_table(struct ipta_db_info *db);
int dns_cache_clear_table(struct ipta_db_info *db);
int dns_cache_prune(struct ipta_db_info *db, int ttl);

#endif /* IPTA_H */
