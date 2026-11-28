# ipta — Project State & Handoff Notes

**Last updated:** 2026-11-29  
**Repository:** `/home/anders/dev/ipta`  
**Branch:** `dev` (HEAD at `f21d500`)

## Overview

`ipta` is a C + MySQL analyzer and real-time follower for Linux `iptables` syslog output (`IPT: ` marker).

## Completed Work (Bug Hunt & Fixes)

All 29 bugs identified across `src/` have been fixed:

- **Headers & String Utilities (`src/ipta.h`, `src/libfuncs.h`, `src/libfuncs.c`)**
  - Added header include guards; removed stray semicolon in `ACTION_IMPORT`.
  - Updated `HOSTNAME_MAX_LEN` to `NI_MAXHOST`, added `ttl` to `struct ipta_db_info`, added `is_valid_sql_identifier()`, and updated `dns_cache_get()` to take explicit buffer size and `int ttl`.
  - Fixed 1-byte buffer overflow in `trimwhitespace()` on all-whitespace strings, added `NULL` guards to `strupr()`/`strlwr()`, and cast `char` to `(unsigned char)` for `<ctype.h>` calls.
- **INI Config Parser (`src/cfg2.h`, `src/cfg2.c`, `src/cfg2-test.c`)**
  - Fixed `cfg_free()` zeroing `sizeof(pointer)` instead of `sizeof(*st)` and leaking cache/entry buffers on 0-key configs.
  - Fixed `cfg_hash_get()` to use FNV-1a prime `0x01000193u` and added `strcmp()` verification to prevent hash-collision mismatches.
  - Fixed heap out-of-bounds read in `cfg_value_escape()` for trailing `\\\n`.
  - Fixed `cfg_parse_buffer()` to handle leading blank lines, CRLF, and final lines without trailing `\n` using `memchr` (no buffer mutation).
  - Fixed `cfg_value_set()` `NULL` check and in-place mutation of string literals; fixed leaks on `realloc`/`fread` failure.
- **Database Maintenance (`src/db_maintenance.c`)**
  - Added `is_valid_sql_identifier()`, backtick-quoted SQL identifiers, and `mysql_real_escape_string()` escaping.
  - Fixed `open_db()` leaking the MySQL connection when `USE` fails.
  - Fixed `create_db()` calling `open_db()` before database creation and unquoted password in `GRANT` (now connects without `USE`, then runs `CREATE DATABASE`, `CREATE USER IF NOT EXISTS`, `GRANT`, `FLUSH PRIVILEGES`).
  - Fixed `clear_database()` leaking `query`; added `NULL` checks on `mysql_store_result()`.
- **DNS Cache (`src/dns_cache.c`, `src/dns_cache-test.c`)**
  - Removed all `mysql_error(NULL)` crashes on connection failure.
  - Fixed `dns_cache_get()` buffer overflow (`VARCHAR(256)` into 256-byte buffer) and `NULL` row dereference.
  - Fixed `dns_cache_delete_table()` SQL (`DELETE * FROM` -> `DROP TABLE`) and implemented `dns_cache_clear_table()` (`DELETE FROM`).
  - Fixed `dns_dump_cache()` returning `RETVAL_OK` on query failure and crashing on `NULL` columns.
  - Escaped query strings and changed `INTERVAL '%d' HOUR` to `INTERVAL %d HOUR`.
- **Reverse DNS, Follow, Importer & Analyzer (`src/gethostbyaddr.c`, `src/follow.c`, `src/import-syslog.c`, `src/analyze.c`)**
  - `gethostbyaddr.c`: Fixed `dns_host_trim()` missing NUL-termination; added `NI_NAMEREQD` to `getnameinfo()`; checked `inet_pton()`; used `db->ttl` instead of hardcoded `"300"`; replaced unsafe `strncpy`/`sprintf` with `snprintf`.
  - `follow.c`: Fixed `DST=` rDNS fallback overwriting `src_hostname`; guarded `fclose(logfile)` against `NULL`; replaced crash-prone `strtok` loop with safe `strstr` + `\r\n` stripping; stopped clobbering `retval` on rDNS misses.
  - `import-syslog.c`: Eliminated overlapping `sprintf(query_string, "%s...", query_string, ...)` UB and `QUERY_STRING_SIZE` buffer overflow with tracked offset + early batch flushing; escaped all string fields; emitted `NULL` for empty/invalid ports (MySQL strict mode); reused `open_db()` and `getline()` buffer; fixed inserted record counter.
  - `analyze.c`: Fixed 5 early returns leaking `query` and `con`; guarded `row[i]` and `mysql_store_result()` against `NULL`; updated `GROUP BY` queries for `ONLY_FULL_GROUP_BY` compliance; wired `flags->no_lo` and `flags->no_accept`.
- **CLI, Usage & Build (`src/main.c`, `src/print_licence.c`, `src/Makefile`)**
  - `main.c`: Fixed config loop `break` -> `continue`; fixed `analyzer limit` matching trimmed key; guarded `NULL` config values; fixed `dns_info` allocation check and propagated final DB settings + `dns_ttl` to `dns_info`; fixed `--dns-table` out-of-bounds `argv[i+2]` and missing `known_flag`/`i++`; fixed inverted `create_db()` error check; wired `--delete-table` to `delete_table()`; replaced unbounded `scanf` in `--db-pass-i` with echo-disabled `fgets()`; fixed `--version` exit; accepted both `--license` and `--licence`; removed duplicate `--db-name` block; freed `st`.
  - `print_licence.c`: Fixed missing `\n\n` in `print_usage()` (`print_license()` left untouched per license terms).
  - `Makefile`: Moved `-L ${libs}` to link lines, fixed `dns_cache-test` prerequisites, updated `headers`, and switched `clean` to `rm -f`.

- **Help, Build System & Prerequisites (commits `290e630`, `a618e69`, `f21d500`)**
  - Added `print_help()` and `--help` CLI option listing all supported actions, options, aliases, and defaults.
  - Moved `src/Makefile` to project root `Makefile` with `build/` object/auto-dependency directory (`-MMD -MP`) and modern GNU targets (`all`, `debug`, `tests`, `check`, `manual`/`docs`, `strip`, `install`/`install-strip` with `DESTDIR`/`PREFIX`, `uninstall`, `clean`, `distclean`, `dist`, `help`).
  - Added GNU-style `./configure` script probing compiler, tools, and MySQL/MariaDB client flags into `config.mk`.
  - Added `install_prerequisites.sh` supporting `apt-get`, `dnf`/`yum`, `pacman`, and `zypper` with `--mysql`, `--mariadb`, `--with-server`, `--with-docs`, and `-y`/`--yes`.

## Verification Status

- **Done (Mock MySQL + Sanitizers):** Compiled all C sources with `-Wall -Wextra -Werror -fsanitize=address,undefined` against a mock `mysql.h` and ran unit/CLI tests with zero ASan/UBSan/leak findings.
- **Done (Real `libmysqlclient` Build & Smoke Checks):** Built `ipta`, `build/dns_cache-test`, and `build/cfg2-test` cleanly with `./configure && make -j4 all tests check` (including debug+sanitizer build and staged `make install`/`uninstall`).
- **Not Yet Done (Live MySQL Server):** Live-database integration tests (`--create-db`, `--create-table`, `--import`, `--analyze`, `--dns-*`, `build/dns_cache-test`) still need to be run against a running MySQL/MariaDB server.

## Planned Improvements — New & Enhanced Analyses

### 1. Immediate New Analyses (No Schema Changes Needed)

- **Executive Summary Banner (Top of Report):** Show total rows analyzed, unique source IPs, unique targeted ports, and action breakdown (`ACCEPT`, `DROP`, `INVALID`, `CBLK`, etc.) with counts and percentages before the detail tables.
- **Vertical Port-Scan Detector (Single IP → Many Ports):** Group denied traffic by `src_ip` ranked by `COUNT(DISTINCT dst_prt)` (e.g. `HAVING COUNT(DISTINCT dst_prt) >= 3`), showing total packets, unique destination ports, and port range (`MIN`/`MAX`) so broad probes aren't hidden below `--limit`.
- **Top Offending Source IPs (Aggregated Across All Ports):** Group strictly by `src_ip` with total denied packets, `COUNT(DISTINCT dst_prt)`, and `GROUP_CONCAT(DISTINCT action)` to surface the noisiest attackers overall.
- **`/24` Subnet / CIDR Aggregation:** Group by `INET_NTOA(src_ip & 0xFFFFFF00)` with `COUNT(DISTINCT src_ip)` and total hits to detect distributed botnets/scanners and help generate `CBLK` CIDR block rules.
- **Targeted Port Diversity (Upgrade Query 3, Retire Redundant Query 6):** Add `COUNT(DISTINCT src_ip)` to "Most denied ports" to distinguish single-host spam from broad multi-source campaigns, and replace redundant Query 6.
- **Outbound / Egress Traffic Report (`if_out <> ''`):** Add a dedicated outbound summary (especially denied outbound packets and top external `dst_ip:dst_prt` targets) to catch misconfigured services, blocked egress, or C2 beaconing.
- **MAC-Level / LAN Anomaly Report:** Group by source MAC substring with `COUNT(DISTINCT src_ip)` on LAN interfaces to spot IP spoofing vs. gateway traffic.

### 2. High-Value Analyses (Importer + Schema Upgrades)

- **Real Syslog Timestamp Parsing → Time-Series & Burst Detection:**
  - Parse the syslog timestamp in `src/import-syslog.c` instead of using import-time `CURRENT_TIMESTAMP`.
  - Add an hourly/daily ASCII traffic histogram to visualize attack windows.
  - Add burst/flood detection (top packets-per-minute windows per `src_ip`) to separate brute-force floods from slow scans.
  - Add time-range filters (`--since`, `--until`, `--last 24h`).
- **TCP Flags (`tcp_flags` column):** Parse `SYN`, `ACK`, `FIN`, `RST`, `PSH`, `URG`, `ECE`, `CWR` to detect stealth scans (FIN-only, XMAS, NULL, `SYN+FIN`) and distinguish SYN floods from unsolicited ACK/RST backscatter.
- **ICMP Type & Code (`TYPE=`, `CODE=`):** Distinguish ping sweeps (`TYPE=8`) from destination-unreachable floods (`TYPE=3`) or redirects (`TYPE=5`).
- **Packet Length (`LEN=`):** Track `SUM(pkt_len)` and `AVG(pkt_len)` alongside packet counts to identify volumetric and UDP amplification attacks.

### 3. Performance, Reporting & UX Improvements

- **Database Indexes (`src/db_maintenance.c`):** Add secondary indexes on `(action, dst_prt)`, `(src_ip)`, `(proto)`, and `(timestamp)` in `create_table()` for faster analysis on large log tables.
- **Port/Service Name Resolution:** Add optional `--services` flag using `getservbyport()` to display service names (e.g. `22/ssh`, `445/microsoft-ds`).
- **Selectable Reports & Export Formats:**
  - Add `--report <summary|scans|subnets|ports|icmp|invalid|outbound|all>` to run specific analyzer modules.
  - Add `--format text|csv|json|html` and `--blocklist` output for direct use with `iptables`/`ipset`.

## Next Steps to Resume

1. **Smoke-test against a live MySQL/MariaDB server:**
   - Test `--create-db`, `--create-table`, `--dns-create-table`, `--list-tables`.
   - Import `example/iptables-syslog-example.log` (`./ipta -c -i example/iptables-syslog-example.log`) and run `./ipta -a`, `./ipta -a -r`, and `./ipta --dns-dump`.
   - Test `~/.ipta` multi-key config parsing (including `analyzer limit`, `db_*`, `dns_table`, `rdns`, `show-lo`).
   - Run `./build/dns_cache-test`.
2. **Start implementing Planned Improvements (Phase 1):**
   - Add the zero-schema-change analyses to `src/analyze.c` and secondary indexes to `src/db_maintenance.c`.
3. **Housekeeping:**
   - Update `src/TODO` (`NI_MAXHOST` item is complete) and `manual/ipta.tex` (reflect root `./configure` + `Makefile` and new CLI options).
   - Expose CLI flags for `dns_cache_clear_table()` / `dns_cache_delete_table()` if desired.
