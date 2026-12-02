# ipta — Project State, Roadmap & Proposals

**Last updated:** 2026-12-02  
**Repository:** `/home/anders/dev/ipta`  
**Branch:** `master` (version `Release-V0.3.4`, post-`v0.3.4` updates on `master`)

## Overview

`ipta` is a C + MySQL/MariaDB analyzer, real-time log follower, and interactive `ncursesw` dashboard for Linux `iptables` syslog output (`IPT: ` marker).

---

## Completed Work

### 1. Bug Hunt & Security/Stability Fixes (`v1.0.0` / `Release-V0.3.4`)
All 29 bugs identified across `src/` were resolved:
- **Headers & String Utilities (`src/ipta.h`, `src/libfuncs.h`, `src/libfuncs.c`):** Added include guards; fixed `ACTION_IMPORT` macro; switched `HOSTNAME_MAX_LEN` to `NI_MAXHOST`; added `ttl` to `struct ipta_db_info`; added `is_valid_sql_identifier()`; updated `dns_cache_get()` to take explicit buffer size and `int ttl`; fixed 1-byte buffer overflow in `trimwhitespace()` on all-whitespace strings; added `NULL` guards and `(unsigned char)` casts for `<ctype.h>` calls.
- **INI Config Parser (`src/cfg2.h`, `src/cfg2.c`, `src/cfg2-test.c`):** Fixed `cfg_free()` zeroing `sizeof(pointer)` instead of `sizeof(*st)` and leaking 0-key allocations; replaced broken hash (`hash *= hash`) with FNV-1a prime `0x01000193u` + `strcmp()` verification; fixed heap OOB read in `cfg_value_escape()` on trailing `\\\n`; handled leading blank lines, CRLF, and final lines without `\n` via `memchr`; fixed `cfg_value_set()` `NULL` check and string-literal mutation; fixed `realloc`/`fread` leaks.
- **Database Maintenance (`src/db_maintenance.c`):** Added SQL identifier validation, backtick quoting, and `mysql_real_escape_string()`; fixed `open_db()` connection leak on failed `USE`; fixed `create_db()` connecting without `USE` and using `CREATE USER IF NOT EXISTS` + `GRANT` + `FLUSH PRIVILEGES`; fixed `clear_database()` query leak; guarded `mysql_store_result()`.
- **DNS Cache & Reverse DNS (`src/dns_cache.c`, `src/dns_cache-test.c`, `src/gethostbyaddr.c`):** Removed all `mysql_error(NULL)` crashes; fixed `dns_cache_get()` buffer overflow and `NULL` row crash; fixed `dns_cache_delete_table()` (`DROP TABLE`) and implemented `dns_cache_clear_table()` (`DELETE FROM`); fixed `dns_dump_cache()` error retval and `NULL` column crashes; fixed `dns_host_trim()` missing NUL-termination; added `NI_NAMEREQD`, `inet_pton()` check, and `db->ttl` usage.
- **Follow, Importer & Analyzer (`src/follow.c`, `src/import-syslog.c`, `src/analyze.c`):** Fixed `DST=` rDNS fallback clobbering `src_hostname`, `fclose(NULL)`, and crash-prone `strtok` loops; eliminated overlapping `sprintf()` UB and buffer overflow in `import_syslog()`, escaped log fields, emitted `NULL` for empty/invalid ports, reused `open_db()`/`getline()` buffer, and reported accurate inserted record counts; fixed 5 leaks in `analyze()`, guarded `NULL` columns, made queries `ONLY_FULL_GROUP_BY`-compliant, and wired `--no-lo`/`--no-accept`.
- **CLI & Usage (`src/main.c`, `src/print_licence.c`):** Fixed config loop `break` → `continue`, `analyzer limit` trimmed key check, `NULL` config value handling, `dns_info` calloc check and propagation of final DB settings + TTL, `--dns-table` out-of-bounds `argv[i+2]`, inverted `create_db()` check, wired `--delete-table`, echo-disabled `fgets()` for `--db-pass-i`, `--version` exit, `--licence` alias, duplicate `--db-name` removal, `free(st)`, `print_usage()` newline, and added `print_help()` (`--help`).

### 2. Build System, Prerequisites, Documentation & Packaging
- **GNU-Style `./configure` & Root `Makefile`:**
  - Moved `src/Makefile` to top-level `Makefile` with `build/` object/auto-dependency directory (`-MMD -MP`).
  - Added `./configure` probing compiler, tools, MySQL/MariaDB client flags, and optional `ncursesw` (`--prefix`, `--bindir`, `--mandir`, `--docdir`, `--enable-debug`, `--enable-sanitizers`, `--enable-tui`/`--disable-tui`, `--with-mysql-*`).
  - Added modern GNU targets: `all`, `debug`, `tests`, `check`, `manual`/`docs`, `strip`, `install`/`install-strip` (binary + man page + PDF manual with `DESTDIR`/`PREFIX`), `uninstall`, `clean`, `distclean`, `dist` (source tarball), `dist-bin`/`bindist` (deployable binary tarball with stripped binary, man page, PDF, `LICENSE`, `README`, and standalone `install.sh` — no source/examples), and `help`.
- **Prerequisites Installer (`install_prerequisites.sh`):** Supports `apt-get`, `dnf`/`yum`, `pacman`, and `zypper` for compiler toolchain, MySQL/MariaDB client dev libs, `ncursesw`, and optional `--with-server` / `--with-docs` / `-y`.
- **Unix Man Page (`man/ipta.1`):** Section-1 man page covering all options, interactive mode keybindings, `~/.ipta` config format, log format, exit codes, examples, and logging-loop notes.
- **Changelog (`CHANGELOG.md`):** Documented full release and development history.

### 3. Interactive `ncursesw` Live Dashboard (`-I` / `--interactive <file>`)
- **Shared Log Parser (`src/logparse.h`, `src/logparse.c`, `src/logparse-test.c`):**
  - Non-destructive `parse_ipt_line()` / `parse_ipt_line_at()` extracting `time_t timestamp`, `HH:MM:SS` display string, action, interfaces, MAC, IPv4 addresses, protocol, and ports.
  - Parses ISO-8601 / RFC 3339 / RFC 5424 (including `<PRI>1`, fractional seconds, `Z`, and `+/-HH[:MM]` offsets), RFC 3164 BSD syslog (with New Year rollover handling), `dmesg -T` (`[Wed Dec  2 23:01:59 2026]`), and bare `HH:MM:SS` prefixes.
  - Unit-tested via `build/logparse-test` in `make tests` / `make check`.
- **Interactive Dashboard (`src/tui.c`):**
  - Reads the full log file directly in memory on startup (does not require or query MySQL), replaying existing entries using each packet's parsed syslog timestamp to immediately prime aggregate tables, `SORT_RECENT` IP recency, `top(1)`-style 1-, 5-, and 15-minute `pkt/s avg` counters, and the packet-rate sparkline (and recomputing them accurately on `a`/`l` filter reloads).
  - Live-tails via `poll()` + Linux `inotify` (~250 ms refresh), seamlessly handling `logrotate` (inode change or file truncation).
  - Bounded open-addressed in-memory hash tables (IPs, targeted ports, `/24` subnets, actions, protocols, interfaces) + 512-packet ring buffer + 900-second per-second rate ring buffer powering 1m/5m/15m `pkt/s avg` and the sparkline (`▁▂▃▄▅▆▇█`).
  - 4 interactive views (`1`–`4` / `Tab`): Overview (Top IPs + Top Ports + Stream), Port Scanners & `/24` Subnets, Actions/Protocols/Interfaces Breakdown, and Full-Screen scrollable Stream (`Up`/`Down`/`j`/`k`/`PgUp`/`PgDn`/`g`/`G`).
  - UTF-8 eighth-block bars (`█▉▊▋▌▍▎▏`) with automatic ASCII `#` fallback, high-contrast bright-white-on-navy header/footer bars, semantic action colors (`NO_COLOR`-aware), narrow-terminal stacking (`< 96` cols), `KEY_RESIZE`, and signal-safe `endwin()`.
  - Non-blocking background `pthread` reverse DNS resolver (`r`), live filters (`a` accept, `l` loopback), sort cycling (`s`), pause (`p`/`Space`), reset (`c`), and help overlay (`?`).
  - Graceful fallback error message when compiled with `--disable-tui`.

## Verification Status

- **Done:**
  - Full ASan+UBSan unit/CLI suite against mock MySQL (0 warnings, 0 leaks).
  - Real `libmysqlclient` + `ncursesw` build under `-Wall -Wextra` (0 warnings), including `make check` (`build/logparse-test` + CLI smoke checks).
  - Real pseudo-TTY tests of `./ipta -I <file>` verifying timestamp-primed 1m/5m/15m `pkt/s avg` and totals on startup, live `inotify` append, simulated `logrotate` inode switch, all 4 views, scrolling, pause, help overlay, clear, and clean exit.
  - `groff -man -Tutf8 -ww -z man/ipta.1` and `man --warnings -l man/ipta.1`: 0 warnings; LaTeX manual (`manual/ipta.tex` → `manual/ipta.pdf`) updated and rebuilt.
  - Staged `DESTDIR` `make install`/`uninstall` (binary + man page + PDF) and `make dist-bin` tarball unpack + `./install.sh` deploy/uninstall verified end-to-end.
- **Not Yet Done:**
  - Live-database smoke tests (`--create-db`, `--create-table`, `--import`, `--analyze`, `--dns-*`, `build/dns_cache-test`) against a running MySQL/MariaDB server.

---

## Remaining Proposals & Planned Improvements

### A. New & Enhanced Database Analyses

#### A1. Immediate Analyses (No Schema Changes Needed)
- **Executive Summary Banner:** Top-of-report overview showing total rows analyzed, unique source IPs, unique targeted ports, and action breakdown (`ACCEPT`, `DROP`, `INVALID`, `CBLK`, etc.) with counts and percentages.
- **Vertical Port-Scan Detector (Single IP → Many Ports):** Group denied traffic by `src_ip` ranked by `COUNT(DISTINCT dst_prt)` (e.g., `HAVING COUNT(DISTINCT dst_prt) >= 3`), showing total hits, unique ports probed, and min–max port range.
- **Top Offending Source IPs (Aggregated Across All Ports):** Group strictly by `src_ip` with total denied packets, `COUNT(DISTINCT dst_prt)`, and `GROUP_CONCAT(DISTINCT action)`.
- **`/24` Subnet / CIDR Aggregation:** Group by `INET_NTOA(src_ip & 0xFFFFFF00)` with `COUNT(DISTINCT src_ip)` and total hits to detect coordinated scanners and assist `CBLK` rule generation.
- **Targeted Port Diversity (Upgrade Query 3, Retire Redundant Query 6):** Add `COUNT(DISTINCT src_ip)` to "Most denied ports" and remove redundant Query 6.
- **Outbound / Egress Traffic Report (`if_out <> ''`):** Dedicated outbound summary (especially denied outbound packets and top external `dst_ip:dst_prt` destinations).
- **MAC-Level / LAN Anomaly Report:** Group by source MAC substring with `COUNT(DISTINCT src_ip)` on LAN interfaces.

#### A2. Importer + Schema-Backed Analyses
- **Syslog Timestamp Parsing → Time-Series & Burst Detection:** Parse syslog timestamps (`Mon DD HH:MM:SS`) in `src/import-syslog.c` instead of storing import-time `CURRENT_TIMESTAMP`, enabling hourly/daily distributions, burst/flood detection, and `--since`/`--until`/`--last 24h` filters.
- **TCP Flags (`tcp_flags` column):** Parse `SYN`, `ACK`, `FIN`, `RST`, `PSH`, `URG`, `ECE`, `CWR` to detect stealth scans (FIN-only, XMAS, NULL, `SYN+FIN`) and separate SYN floods from backscatter.
- **ICMP Type & Code (`TYPE=`, `CODE=`):** Distinguish ping sweeps (`TYPE=8`) from destination-unreachable floods (`TYPE=3`) or redirects (`TYPE=5`).
- **Packet Length (`LEN=`):** Track `SUM(pkt_len)` and `AVG(pkt_len)` to spot volumetric/UDP amplification attacks.

#### A3. Performance, Reporting & Code Reuse
- **Database Indexes (`src/db_maintenance.c`):** Add secondary indexes on `(action, dst_prt)`, `(src_ip)`, `(proto)`, and `(timestamp)` in `create_table()`.
- **Port/Service Name Resolution (`--services`):** Annotate port numbers via `getservbyport()`.
- **Selectable Reports & Export Formats:** `--report <summary|scans|subnets|ports|icmp|invalid|outbound|all>`, `--format text|csv|json|html`, and `--blocklist` for `iptables`/`ipset`.
- **Reuse `src/logparse.c` in `follow.c` & `import-syslog.c`:** Consolidate remaining duplicate `IPT: ` token parsing onto `parse_ipt_line()`.

---

### B. Terminal-Mode Histograms (`-H` / `--histogram`)

- **CLI Switch:** Standalone action `-H`, `--histogram [metric]` honoring `--limit`, `--rdns`, `--no-lo`, `--no-accept`, and `--db-*`.
  - Default (no argument): multi-chart summary (Actions, Most Denied Ports, Top Source IPs).
  - Optional metric: `actions`, `ports`, `ips`, `subnets`, `proto`, `if`, and `hourly` (once syslog timestamps are imported, or via raw-file scan).
- **Zero-Dependency Rendering (`src/histogram.c`):** Auto terminal width via `TIOCGWINSZ` (80-col fallback when piped), UTF-8 eighth-block bars (`█▉▊▋▌▍▎▏`) with ASCII `#` fallback (`--ascii`), optional `--log-scale`, and optional ANSI color (`NO_COLOR`-aware).

---

### C. Historic Proposals from Docs, Branches & Source Comments

1. **Interactive Analysis Shell (`-ai`, `--analyze-interactive`):** (`manual/ipta.tex`) Interactive prompt for ad-hoc queries against the `ipta` database.
2. **HTML Analyzer Output (`html-output` branch):** (`BRANCHES`) Emit analyzer reports as standalone HTML tables/documents.
3. **Automatic DB Setup & Config Writer (`db-setup` branch, `--save-db` / `create_config()` / `save_db()` / `restore_db()`):** (`BRANCHES`, `manual/ipta.tex`) Write current CLI settings to `~/.ipta` and provide DB backup/restore helpers.
4. **Drop All Tables (`-da`, `--delete-all-tables`):** (`manual/ipta.tex`) Drop all tables in the configured `ipta` database.
5. **CLI Switches for DNS Cache Management & Infinite TTL:** (`manual/ipta.tex`, `src/dns_cache.c`) Expose `--dns-clear` (`dns_cache_clear_table()`) and `--dns-delete-table` (`dns_cache_delete_table()`), support `--ttl 0` ("never expire"), and report pruned row counts via `mysql_affected_rows()`.
6. **Independent DNS Cache Database Connection Settings:** Allow overriding host/user/pass/db separately for the DNS cache (`--dns-host`, `--dns-db`, etc.).
7. **Row Counts in `--list-tables`:** (`src/db_maintenance.c` comment) Display record counts next to each table name.
8. **Optional Positional Table Name for `-ct` / `-dt`:** (`manual/ipta.tex`) Allow `--create-table [name]` and `--delete-table <table>`.
9. **LaTeX Manual & TODO Cleanup:** Clear completed `NI_MAXHOST` entry from `src/TODO` and review any remaining placeholder sections in `manual/ipta.tex`.

---

## Suggested Next Steps

1. Commit remaining untracked/updated files (`src/logparse-test.c`, `manual/ipta.pdf`, `PROJECT.md`, `CHANGELOG.md`, `README`).
2. Run live MySQL/MariaDB smoke tests (`--create-db`, `--create-table`, `--dns-create-table`, `-c -i example/iptables-syslog-example.log`, `-a`, `-a -r`, `--dns-dump`, `./build/dns_cache-test`).
3. Implement next feature track: **Phase A1 analyses + DB indexes + `-H` / `--histogram`**, or **reuse `parse_ipt_line_at()` in `import-syslog.c` for real DB timestamps + historic CLI gaps**.
