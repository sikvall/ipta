/**********************************************************************
 * Author: Anders "Ichimusai" Sikvall
 * anders@sikvall.se
 *
 * This header file is part of the ipta package and is maintained by the
 * package owner, see http://ichimusai.org/ipta/ for more info about this.
 * Any changes, patches, diffs etc that you would like to offer should be
 * sent by email to ichi@ichimusai.org for review before they will be applied
 * to the main code base.
 *
 * As usual this software is offered "as is" and placed in the public domain.
 * You are free to copy, modify, spread and make use of this software. For
 * the terms and conditions for this software you should refer to the
 * "LICENCE" file in the source directory or run a compiled binary with the
 * "--licence" option which will display the licence.
 *
 * Any modifications to this source MUST retain this header. You are however
 * allowed to add below your own changes and redistribute, as long as you do
 * not violate any terms and condition in the LICENCE.
 **********************************************************************/

#include <stdlib.h>
#include <stdio.h>

void print_license(void) 
{
	printf("LICENCE OF THE SOFTWARE\n\n"				\
	       "Copyright (c) 2014-2019, Anders 'Ichimusai' Sikvall\n"	\
	       "Additional corrections from Anders Olme included\n"     \
	       "Latest revision 2019-09-10\n\n"				\
	       "Permission is hereby granted, free of charge, to any person obtaining\n" \
	       "a copy of this software and associated documentation files (the\n" \
	       "'Software'), to deal in the Software without restriction, including\n" \
	       "without limitation the rights to use, copy, modify, merge, publish,\n" \
	       "distribute, sublicense, and/or sell copies of the Software, and to\n" \
	       "permit persons to whom the Software is furnished to do so, subject to\n" \
	       "the following conditions:\n\n"				\
	       "1. The above copyright notice and this permission notice shall be\n" \
	       "   included in all copies or substantial portions of the Software. It\n" \
	       "   is not allowed to modify this licence in any way. \n\n" \
	       "2a The original header must accompany all software files and are not\n" \
	       "   removed in redistribution. It is allowed to add to the headers to\n" \
	       "   describe modifications of the software and who has made these\n" \
	       "   modifications. I claim no right to your modifications, they stand\n" \
	       "   on their own merits.\n\n"
	       "2b The license shown when the software is invoked with the '--licence'\n" \
	       "   option is not removed or modified but must remain the same. You may\n" \
	       "   add your name to the bottom of the credit part if you have\n" \
	       "   contributed or modified the software.\n\n"		\
	       "3. You are allowed to add to the header files and the licence\n" \
	       "   information described in (2b) with changes and your own name, but\n" \
	       "   only as an addition at the bottom of the file.\n\n"	\
	       "4. Distributing the software must be done in a way so that the\n" \
	       "   software archive is intact and no necessary files (except external\n" \
	       "   libraries such as MySQL) is always included. The software should be\n" \
	       "   compilable after a reasonable set-up of the tool chain and\n" \
	       "   compiler.\n\n"					\
	       "5. If you are making modifications to this software i humbly suggest\n" \
	       "   you send a copy of your modifications to me on ichi@ichimusai.org\n" \
	       "   and I may include your modifications (if you allow it) as well as\n" \
	       "   give credit to you (if you want) in the next release of the\n" \
	       "   software. This is only a suggestion to keep the code base in a\n" \
	       "   single location but it is in no way a restriction to your right to\n" \
	       "   modify and redistribute this software.\n\n"		\
	       "THE SOFTWARE IS PROVIDED 'AS IS', WITHOUT WARRANTY OF ANY KIND,\n" \
	       "EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF\n" \
	       "MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.\n" \
	       "IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY\n" \
	       "CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,\n" \
	       "TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE\n" \
	       "SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.\n\n" \
	       "Credits for this software\n\n"				\
	       " All coding, documentation, testing of the original package and\n" \
	       " inventing the software in the first place: Anders 'Ichimusai' Sikvall\n" \
	       " <ichi@ichimusai.org> http://ichimusai.org/\n");
}

void print_usage(void) {
	printf("ipta - iptables traffic analyzer\n\n"		\
	       "USAGE ipta [OPTIONS] [ACTIONS ([ARGS])] ...\n\n"	\
	       "OPTIONS\n"					\
	       "--version, -v\n"					\
	       "\t Show version information and build info.\n\n"	\
	       "--rdns, -r\n"						\
	       "\t Reverse DNS lookup. Tries to find the name behind every IP number\n"
	       "\t that you encounter.\n\n"\
	       "--lines, --limit, -l\n"\
	       "\t Maximum number of lines for each analysis segment. By default only\n"\
	       "\t 10 lines are being shown, with this option other numbers are ok\n"\
	       "\t --lines 20 allows 20 lines to be shown for each type of analysis.\n");
}

void print_help(void) {
	printf("ipta - iptables traffic analyzer\n\n"
	       "USAGE: ipta [OPTIONS] [ACTIONS ...]\n\n"
	       "ACTIONS:\n"
	       "  -i, --import <file>            Import iptables syslog entries from <file>\n"
	       "  -a, --analyze                  Run traffic analysis reports on the database\n"
	       "  -f, --follow <file>            Follow <file> in real time and print packets\n"
	       "  -I, --interactive <file>       Open live ncursesw dashboard on <file>\n"
	       "  -s, --scan <file>              Scan <file> from start and print packets\n"
	       "  -c, --clear                    Clear all entries from the log table\n\n"
	       "DATABASE OPTIONS:\n"
	       "  -h, --db-host <host>           MySQL server host (default: localhost)\n"
	       "  -u, --db-user <user>           MySQL username (default: ipta)\n"
	       "  -p, --db-pass <pass>           MySQL password on CLI (discouraged; use -pi)\n"
	       "  -pi, --db-pass-i               Prompt interactively for MySQL password\n"
	       "  -d, --db-name <name>           MySQL database name (default: ipta)\n"
	       "  -t, --db-table <table>         MySQL log table name (default: logs)\n"
	       "  -cd, --create-db               Create database and grant user privileges\n"
	       "  -ct, --create-table            Create the log table in the database\n"
	       "  -dt, --delete-table            Drop the log table from the database\n"
	       "  -lt, --list-tables             List tables in the selected database\n\n"
	       "DNS CACHE OPTIONS:\n"
	       "  --dns-table <table>            MySQL table for DNS cache (default: dns)\n"
	       "  --dns-create-table             Create the DNS cache table in the database\n"
	       "  --dns-dump                     Dump cached reverse DNS entries\n"
	       "  -dp, --dns-prune               Remove expired entries from the DNS cache\n"
	       "  --ttl, --dns-ttl <hours>       DNS cache TTL in hours (default: 336)\n\n"
	       "OUTPUT & FILTERING OPTIONS:\n"
	       "  -r, --rdns                     Resolve IP addresses via reverse DNS\n"
	       "  -l, --limit, --lines <num>     Max rows per analysis report (1-1000, default: 10)\n"
	       "  --no-lo, --no-local            Exclude loopback (lo) interface traffic\n"
	       "  --no-accept                    Exclude ACCEPT packets from output\n"
	       "  -C, --no-count, --no-counter   Omit packet counter in follow/scan mode\n"
	       "  --no-header                    Omit table headers in follow/scan mode\n\n"
	       "MISCELLANEOUS:\n"
	       "  --help                         Display this help message and exit\n"
	       "  --usage                        Display brief usage information\n"
	       "  -v, --version                  Display version information and exit\n"
	       "  --license, --licence           Display software license and exit\n\n"
	       "Default settings can also be stored in ~/.ipta (key = value format).\n");
}
