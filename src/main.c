/**********************************************************************
 * main.c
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

#include <unistd.h>
#include <sys/types.h>
#include <pwd.h>
#include <termios.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <mysql.h>
#include <linux/limits.h>
#include "ipta.h"
#include "cfg2.h"
#include "libfuncs.h"

#define DEBUG 1L

static void copy_str_safe(char *dst, const char *src, size_t dst_size)
{
	if(!dst || dst_size == 0)
		return;
	if(!src) {
		dst[0] = '\0';
		return;
	}
	snprintf(dst, dst_size, "%s", src);
}

static int read_password_interactive(char *buf, size_t buf_size)
{
	struct termios oldt, newt;
	int tty = isatty(STDIN_FILENO);
	int echo_disabled = 0;

	if(tty && tcgetattr(STDIN_FILENO, &oldt) == 0) {
		newt = oldt;
		newt.c_lflag &= (tcflag_t)~ECHO;
		if(tcsetattr(STDIN_FILENO, TCSANOW, &newt) == 0)
			echo_disabled = 1;
	}

	printf("? Enter your password: ");
	fflush(stdout);

	if(!fgets(buf, (int)buf_size, stdin)) {
		if(echo_disabled) {
			tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
			printf("\n");
		}
		return -1;
	}

	if(echo_disabled) {
		tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
		printf("\n");
	}

	buf[strcspn(buf, "\r\n")] = '\0';
	return (buf[0] != '\0') ? 0 : -1;
}


int main(int argc, char *argv[]) 
{
	struct ipta_flags *flags = NULL;
	struct ipta_db_info *db_info = NULL;
	struct ipta_db_info *dns_info = NULL;
	int i = 0;
	int retval = RETVAL_OK;
	char *import_fname = NULL;
	int clear_db = 0;
	int analyze_limit = 10;
	int known_flag, action_flag = 0;
	char password_input[IPTA_DB_INFO_STRLEN];
	int print_usage_flag = 0;
	int create_table_flag = 0;
	char *follow_file = NULL;
	int follow_flag = 0;
	char *interactive_file = NULL;
	int interactive_flag = 0;
	int create_db_flag = 0;
	int delete_table_flag = 0;
	int import_flag = 0;
	int analyze_flag = 0;
	int prune_dns_flag = 0;
	int dns_dump_flag = 0;
	int list_tables_flg = 0;
	int dns_create_table_flag = 0;
	int dns_ttl = DEFAULT_DNS_TTL;
	cfg_t *st = NULL;                 // Configuration store
	struct passwd *pw = NULL;
	const char *home_dir = NULL;
	char home[PATH_MAX];
	char *key = NULL;
	char *value = NULL;
	
	flags = calloc(1, sizeof(struct ipta_flags));
	if(NULL == flags) {
		fprintf(stderr, "! Error, memory allocation failed.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	db_info = calloc(1, sizeof(struct ipta_db_info));
	if(NULL == db_info) {
		fprintf(stderr, "! Error, memory allocation failed.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	// Load default parameters
	copy_str_safe(db_info->host, DEFAULT_DB_HOSTNAME, sizeof(db_info->host));
	copy_str_safe(db_info->user, DEFAULT_DB_USERNAME, sizeof(db_info->user));
	copy_str_safe(db_info->pass, DEFAULT_DB_PASSWORD, sizeof(db_info->pass));
	copy_str_safe(db_info->name, DEFAULT_DB_NAME, sizeof(db_info->name));
	copy_str_safe(db_info->table, DEFAULT_DB_TABLENAME, sizeof(db_info->table));
	db_info->ttl = DEFAULT_DNS_TTL;
	
	dns_info = calloc(1, sizeof(struct ipta_db_info));
	if(NULL == dns_info) {
		fprintf(stderr, "! Error, memory allocation failed.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}

	memcpy(dns_info, db_info, sizeof(struct ipta_db_info));
	copy_str_safe(dns_info->table, "dns", sizeof(dns_info->table));

	// Initialize config structure with no cache, we do not need it here
	// because there are not a lot of keywords to look at
	st = calloc(1, sizeof(cfg_t));
	if(NULL == st) {
		fprintf(stderr, "! Error, memory allocation failed.\n");
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	retval = cfg_init(st, 0);
	if(retval) {
		fprintf(stderr,
			"! Error, unable to initialize configuration file struct.\n"
			"  This is an internal error and should be reported as a bug.\n"
			"  Information: cfg_init() returned %d.\n", retval);
		retval = RETVAL_ERROR;
		goto clean_exit;
	}
	
	// Get user home dir and construct home path string
	pw = getpwuid(getuid());
	home_dir = (pw && pw->pw_dir) ? pw->pw_dir : getenv("HOME");
	if(home_dir) {
		int path_len = snprintf(home, sizeof(home), "%s/.ipta", home_dir);
		if(path_len > 0 && (size_t)path_len < sizeof(home) &&
		   cfg_parse_file(st, home) == CFG_ERROR_OK) {
			// Look for the standard parameter names and move the value
			// to the internal hold as needed
			for(i = 0; i < st->nkeys; i++) {
				if(!st->entry[i].key || !st->entry[i].value)
					continue;

				key = trimwhitespace(st->entry[i].key);
				value = trimwhitespace(st->entry[i].value);

				if(strlen(value) >= IPTA_DB_INFO_STRLEN) {
					fprintf(stderr, "! Error in configuration file, key value too long.\n");
					fprintf(stderr, "  Key: %s\n", key);
					retval = RETVAL_ERROR;
					goto clean_exit;
				}

				// Check against the known keys, if match, copy value to hold
				if(!strcmp("db_host", key)) {
					copy_str_safe(db_info->host, value, sizeof(db_info->host));
					continue;
				}
				if(!strcmp("db_user", key)) {
					copy_str_safe(db_info->user, value, sizeof(db_info->user));
					continue;
				}
				if(!strcmp("db_pass", key)) {
					copy_str_safe(db_info->pass, value, sizeof(db_info->pass));
					continue;
				}
				if(!strcmp("db_name", key)) {
					copy_str_safe(db_info->name, value, sizeof(db_info->name));
					continue;
				}
				if(!strcmp("db_table", key)) {
					copy_str_safe(db_info->table, value, sizeof(db_info->table));
					continue;
				}
				if(!strcmp("dns_table", key)) {
					copy_str_safe(dns_info->table, value, sizeof(dns_info->table));
					continue;
				}

				// Below this point key and value are lowercase
				key = strlwr(key);
				value = strlwr(value);

				// Check for rdns setting yes/no
				if(!strcmp("rdns", key)) {
					if(!strcmp("yes", value)) {
						flags->rdns = FLAG_SET;
					} else {
						flags->rdns = FLAG_CLEAR;
					}
					continue;
				}
				
				// Setting the no local interface flag from config file
				if(!strcmp("show-lo", key)) { 
					if(!strcmp("no", value)) {
						flags->no_lo = FLAG_SET;
					} else {
						flags->no_lo = FLAG_CLEAR;
					}
					continue;
				}

				// No counter
				if(!strcmp("counter", key)) {
					if(!strcmp("no", value)) {
						flags->no_counter = FLAG_SET;
					} else {
						flags->no_counter = FLAG_CLEAR;
					}
					continue;
				}

				// No follow header
				if(!strcmp("header", key)) {
					if(!strcmp("no", value)) {
						flags->no_follow_header = FLAG_SET;
					} else {
						flags->no_follow_header = FLAG_CLEAR;
					}
					continue;
				}

				// Analyzer limit is a little special and requires a range check
				if(!strcmp("analyzer limit", key)) {
					char *endptr = NULL;
					long parsed;
					errno = 0;
					parsed = strtol(value, &endptr, 10);
					if(errno != 0 || endptr == value || *endptr != '\0') {
						fprintf(stderr, "! Error, invalid analyze limit '%s'.\n", value);
						retval = RETVAL_ERROR;
						goto clean_exit;
					}
					if(parsed < 1) {
						fprintf(stderr, "! Error, analyze limit must be > 0.\n");
						retval = RETVAL_ERROR;
						goto clean_exit;
					}
					if(parsed > ANALYZE_LIMIT_MAX) {
						fprintf(stderr, "! Error, analyze limit must be <= %d.\n", ANALYZE_LIMIT_MAX);
						retval = RETVAL_ERROR;
						goto clean_exit;
					}
					analyze_limit = (int)parsed;
					continue;
				}
			}
		}
	}

	retval = RETVAL_OK;
	action_flag = FLAG_CLEAR;
	for(i = 1; i < argc; i++) {
		known_flag = FLAG_CLEAR;
		
		if(!strcmp(argv[i], "--version") || 
		   !strcmp(argv[i], "-v")) {
			printf(IPTA_VERSION);
			retval = RETVAL_OK;
			goto clean_exit;
		}
		
		if(!strcmp(argv[i], "--no-lo") ||
		   !strcmp(argv[i], "--no-local")) {
			flags->no_lo = FLAG_SET;
			known_flag = FLAG_SET;
		}

		if(!strcmp(argv[i], "--no-count") ||
		   !strcmp(argv[i], "--no-counter") ||
		   !strcmp(argv[i], "-C")) {
			flags->no_counter = FLAG_SET;
			known_flag = FLAG_SET;
		}
		
		if(!strcmp(argv[i], "--no-accept")) {
			flags->no_accept = FLAG_SET;
			known_flag = FLAG_SET;
		}
		
		if(!strcmp(argv[i], "--rdns") || 
		   !strcmp(argv[i], "-r")) {
			flags->rdns = FLAG_SET;
			known_flag = FLAG_SET;
		}
		
		if(!strcmp(argv[i], "--license") ||
		   !strcmp(argv[i], "--licence")) {
			print_license();
			retval = RETVAL_OK;
			goto clean_exit;
		}

		if(!strcmp(argv[i], "--no-header")) {
			flags->no_follow_header = FLAG_SET;
			known_flag = FLAG_SET;
		}			
		
		if(!strcmp(argv[i], "--help")) {
			print_help();
			retval = RETVAL_OK;
			goto clean_exit;
		}

		if(!strcmp(argv[i], "--usage")) {
			known_flag = FLAG_SET;
			print_usage_flag = FLAG_SET;
			action_flag = FLAG_SET;
		}
		
		if(!strcmp(argv[i], "--create-db") || 
		   !strcmp(argv[i], "-cd")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			create_db_flag = FLAG_SET;
		}

		if(!strcmp(argv[i], "--scan") || 
		   !strcmp(argv[i], "-s")) {
			flags->scan = 1;
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			follow_flag = FLAG_SET;
			
			if ( argc < (i+2) ) {
				fprintf(stderr, "! Error: Scan mode needs a file name!\n");
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			
			follow_file = argv[i+1];
			i++;
			continue;
		}

		if(!strcmp(argv[i], "--follow") || 
		   !strcmp(argv[i], "-f")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			follow_flag = FLAG_SET;
			
			if ( argc < (i+2) ) {
				fprintf(stderr, "! Error: Follow mode needs a file name!\n");
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			
			follow_file = argv[i+1];
			i++;
			continue;
		}

		if(!strcmp(argv[i], "--interactive") ||
		   !strcmp(argv[i], "-I")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			interactive_flag = FLAG_SET;

			if (argc < (i + 2)) {
				fprintf(stderr, "! Error: Interactive mode needs a file name!\n");
				retval = RETVAL_ERROR;
				goto clean_exit;
			}

			interactive_file = argv[i + 1];
			i++;
			continue;
		}
		
		if(!strcmp(argv[i], "-l") || 
		   !strcmp(argv[i], "--limit") ||
		   !strcmp(argv[i], "--lines")) {
			char *endptr = NULL;
			long parsed;
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, "? You need to supply an argument for the limit.\n");
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			errno = 0;
			parsed = strtol(argv[i+1], &endptr, 10);
			i++;
			if(errno != 0 || endptr == argv[i] || *endptr != '\0' || parsed < 1) {
				fprintf(stderr, "! Invalid analyze limit '%s', must be at least 1.\n", argv[i]);
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			if(parsed > ANALYZE_LIMIT_MAX) {
				fprintf(stderr, "! Too high limit %ld, should be <= %d.\n", parsed, ANALYZE_LIMIT_MAX);
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			analyze_limit = (int)parsed;
			continue;
		}
		
		if(!strcmp(argv[i], "--db-name") || 
		   !strcmp(argv[i], "-d")) {
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, "! You must supply a name with argument %s\n", argv[i]);
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			i++;
			copy_str_safe(db_info->name, argv[i], sizeof(db_info->name));
			continue;
		}
		
		if(!strcmp(argv[i], "--db-user") || !strcmp(argv[i], "-u")) {
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, "! You must supply a name with argument %s\n", argv[i]);
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			i++;
			copy_str_safe(db_info->user, argv[i], sizeof(db_info->user));
			continue;
		}
		
		if(!strcmp(argv[i], "--db-table") || 
		   !strcmp(argv[i], "-t")) {
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, "! You must supply a name with argument %s\n", argv[i]);
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			i++;
			copy_str_safe(db_info->table, argv[i], sizeof(db_info->table));
			continue;
		}
		
		if(!strcmp(argv[i], "--db-pass-i") || 
		   !strcmp(argv[i], "-pi")) {
			known_flag = FLAG_SET;
			if(read_password_interactive(password_input, sizeof(password_input)) != 0) {
				fprintf(stderr, "! Error, password not properly given.\n");
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			copy_str_safe(db_info->pass, password_input, sizeof(db_info->pass));
			continue;
		}
		
		if(!strcmp(argv[i], "--db-host") || 
		   !strcmp(argv[i], "-h")) {
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, "? If you want to use %s to select database host, I need a name.\n", argv[i]);
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			copy_str_safe(db_info->host, argv[i+1], sizeof(db_info->host));
			i++;
			continue;
		}
		
		if(!strcmp(argv[i], "--db-pass") || 
		   !strcmp(argv[i], "-p")) {
			fprintf(stderr, 
				"! Warning; for security reasons option is discouraged and instead\n" \
				"  --db-pass-i or -pi is recommended.\n");
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, 
					"? If you want to use %s to set password, I need a password.\n", argv[i]);
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			copy_str_safe(db_info->pass, argv[i+1], sizeof(db_info->pass));
			i++;
			continue;
		}
		
		if(!strcmp(argv[i], "--ttl") ||
		   !strcmp(argv[i], "--dns-ttl")) {
			char *endptr = NULL;
			long parsed;
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, "? Missing argument for %s\n", argv[i]);
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			errno = 0;
			parsed = strtol(argv[i+1], &endptr, 10);
			if(errno != 0 || endptr == argv[i+1] || *endptr != '\0' || parsed <= 0 || parsed > 1000000L) {
				fprintf(stderr, "! Error, dns_ttl must be a positive integer.\n");
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			dns_ttl = (int)parsed;
			i++; // Increase to swallow argument
			continue;
		}

		if(!strcmp(argv[i], "--dns-create-table")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			dns_create_table_flag = FLAG_SET;
		}

		if(!strcmp(argv[i], "--dns-table")) {
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, "! Error, must have table name following --dns-table switch.\n");
				retval = RETVAL_ERROR;
				goto clean_exit;
			}
			copy_str_safe(dns_info->table, argv[i+1], sizeof(dns_info->table));
			i++;
			continue;
		}
		
		// Table operations defined here as flags are processed
		if(!strcmp(argv[i], "-lt") || 
		   !strcmp(argv[i], "--list-tables")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			list_tables_flg = FLAG_SET;
			continue;
		}
		
		if(!strcmp(argv[i], "-dt") || 
		   !strcmp(argv[i], "--delete-table")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			delete_table_flag = FLAG_SET;
			continue;
		}
		
		if(!strcmp(argv[i], "--dns-prune") ||
		   !strcmp(argv[i], "-dp")) {
			known_flag = FLAG_SET;
			prune_dns_flag = FLAG_SET;
			action_flag = FLAG_SET;
		}

		if(!strcmp(argv[i], "--create-table") || 
		   !strcmp(argv[i], "-ct")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			create_table_flag = FLAG_SET;
			continue;
		}

		if(!strcmp(argv[i], "--dns-dump")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			dns_dump_flag = FLAG_SET;
		}
		
		if(!strcmp(argv[i], "-c") || 
		   !strcmp(argv[i], "--clear")) {
			known_flag = FLAG_SET;
			action_flag = FLAG_SET;
			clear_db = FLAG_SET;
			continue;
		}
		
		if(!strcmp(argv[i], "-i") || 
		   !strcmp(argv[i], "--import")) {
			action_flag = FLAG_SET;
			known_flag = FLAG_SET;
			if(argc < (i+2)) {
				fprintf(stderr, 
					"? To import syslog you need to specify a filename after '%s'.\n", argv[i]);
				retval = RETVAL_WARN;
				goto clean_exit;
			}
			import_fname = argv[i+1]; i++;
			import_flag = FLAG_SET;
			continue;
		}
		
		if(!strcmp(argv[i], "--analyze") || 
		   !strcmp(argv[i], "-a")) {
			analyze_flag = FLAG_SET;
			action_flag = FLAG_SET;
			known_flag = FLAG_SET;
		}
		
		// Sanity check for arguments we don't handle
		if(!known_flag) {
			fprintf(stderr, "Unknown option or argument %s found.\n", argv[i]);
			retval = RETVAL_WARN; 
			goto clean_exit;
		}
	}

	// Propagate final database connection info (from config file / CLI) to dns_info
	copy_str_safe(dns_info->host, db_info->host, sizeof(dns_info->host));
	copy_str_safe(dns_info->user, db_info->user, sizeof(dns_info->user));
	copy_str_safe(dns_info->pass, db_info->pass, sizeof(dns_info->pass));
	copy_str_safe(dns_info->name, db_info->name, sizeof(dns_info->name));
	dns_info->ttl = dns_ttl;


	/***********************************************************************
	 * Process the various flags in the correct order no matter
	 * how they were inserted on the command line.
	 ***********************************************************************/
	
	// Process the actual modes to do something here
	if(!action_flag) {
		fprintf(stderr, "- No action, exiting.\n");
		retval = RETVAL_WARN;
		goto clean_exit;
	}
	
	if(prune_dns_flag) {
		retval = dns_cache_prune(dns_info, dns_ttl);
		if(retval != RETVAL_OK) {
			fprintf(stderr, "! Error pruning DNS cache.\n");
			goto clean_exit;
		}
	}

	if(dns_create_table_flag) {
		retval = dns_cache_create_table(dns_info);
		if(retval) {
			fprintf(stderr, "! Error in creating DNS table.\n");
			goto clean_exit;
		}
	}

	if(interactive_flag) {
		retval = tui_run(interactive_file, flags, dns_info);
		goto clean_exit;
	}

	if(follow_flag) {
		retval = follow(follow_file, flags, dns_info);
		goto clean_exit;
	}
	
	// Print the usage of ipta
	if(print_usage_flag) {
		print_usage();
	}
	
	// Setup the default db setting
	if(create_db_flag) {
		retval = create_db(db_info);
		if(retval != RETVAL_OK) {
			fprintf(stderr, 
				"! Error, create db failed, exiting. You need to give MySQL root privileges\n"
				"  for this to work as the database must be created and a grant given to ipta.\n");
			goto clean_exit;
		}
	}

	// Dump the DNS cache in human readable format
	if(dns_dump_flag) {
		retval = dns_dump_cache(dns_info);
		if(retval != RETVAL_OK) {
			fprintf(stderr, "! Error dumping DNS cache.\n");
			goto clean_exit;
		}
	}
	
	// Show the different tables used in the database
	if(list_tables_flg) {
		retval = list_tables(db_info);
		if(retval)
			goto clean_exit;
	}
	
	if(delete_table_flag) {
		retval = delete_table(db_info);
		if(retval)
			goto clean_exit;
	}
	
	// Create the prime table needed to import the syslog entries
	if(create_table_flag) {
		retval = create_table(db_info);
		if(retval)
			goto clean_exit;
	}

	// Clear all database entries
	if(clear_db) {
		retval = clear_database(db_info);
		if(retval != 0) {
			fprintf(stderr, "! Error, clearing database, exiting.\n");
			goto clean_exit;
		} 
	}
	
	// import from syslog
	if(import_flag) {
		retval = import_syslog(db_info, import_fname);
		if(retval != 0) {
			fprintf(stderr, "! Error importing. Sorry.\n");
			goto clean_exit;
		} 
	}
	
	// Run the automatic analyzer module
	if(analyze_flag) {
		retval = analyze(db_info, flags, analyze_limit, dns_info);
		if(retval) {
			fprintf(stderr, "! Error in analyzer. Sorry.\n");
			retval = RETVAL_ERROR;
			goto clean_exit;
		}
	}
	
clean_exit:
	
	free(flags);
	free(db_info);
	free(dns_info);
	if(st) {
		cfg_free(st);
		free(st);
	}
	
	return retval;
}
