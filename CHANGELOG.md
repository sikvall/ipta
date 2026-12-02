# Changelog

All notable changes to `ipta` are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added
- **Full syslog timestamp parsing (`src/logparse.h`, `src/logparse.c`):**
  - Added `time_t timestamp` to `struct ipt_packet` and `parse_ipt_line_at(line, pkt, ref_time)`.
  - Parses timestamps from ISO-8601 / RFC 3339 / RFC 5424 (including `<PRI>1`, fractional seconds, `Z`, and `+/-HH[:MM]` offsets), traditional RFC 3164 BSD syslog (with New Year rollover handling), `dmesg -T` (`[Wed Dec  2 23:01:59 2026]`), and bare `HH:MM:SS` prefixes; leaves `timestamp = 0` when no wall-clock timestamp is present.
- **`logparse` unit tests (`src/logparse-test.c`):** Added unit test binary covering ISO-8601/RFC 5424, RFC 3164, New Year rollover, `dmesg -T`, un-timestamped monotonic lines, and non-IPT lines, wired into `make tests` and `make check`.

### Changed
- **Interactive mode 1-, 5-, and 15-minute packet-rate counters (`src/tui.c`):**
  - Replaced the 5-second recent rate with `top(1)`-style 1-, 5-, and 15-minute `pkt/s avg` counters backed by a 900-second sliding ring buffer.
  - Startup and `a`/`l` filter reloads now replay the full log file using each packet's parsed syslog timestamp to immediately prime the 1-, 5-, and 15-minute `pkt/s avg` counters, the packet-rate sparkline, and IP `last_seen` recency (`SORT_RECENT`), preventing out-of-order entries from clobbering newer slots.
  - Updated header and footer bars to high-contrast bright white on deep navy blue (`COLOR_PAIR(CP_HEADER) | A_BOLD`).
- **Documentation (`man/ipta.1`, `manual/ipta.tex`, `manual/ipta.pdf`, `README`, `PROJECT.md`):**
  - Expanded and updated the LaTeX manual and rebuilt `manual/ipta.pdf`.
  - Documented the 1/5/15-minute `pkt/s avg` counters and timestamp-based startup priming in `man/ipta.1` and `manual/ipta.tex`.
  - Updated `README` to reflect the top-level `./configure` + `make` build, `ncursesw` interactive mode, and current directory layout.

## [v0.3.4] - 2026-12-02

### Added
- **Interactive `ncursesw` live dashboard (`-I`, `--interactive <file>`):**
  - New `src/tui.c` module implementing a full-screen `htop`/`iftop`-style live dashboard with 4 switchable views (`1` Overview, `2` Port Scanners & `/24` Subnets, `3` Actions/Protocols/Interfaces Breakdown, `4` Full-Screen scrollable Live Stream).
  - Non-blocking `poll()` + Linux `inotify` event loop (~250 ms refresh) with automatic `logrotate` detection (inode change or file truncation).
  - Bounded in-memory open-addressed hash tables, 512-packet ring buffer, 60-second packet-rate sparkline (`▁▂▃▄▅▆▇█`), UTF-8 eighth-block bar graphs (`█▉▊▋▌▍▎▏`) with ASCII `#` fallback, semantic colors (`NO_COLOR`-aware), and narrow-terminal responsive layout.
  - Background `pthread` asynchronous reverse DNS worker (`r`) so lookups never stall the UI.
  - Interactive keybindings: `q`/`Ctrl-C` quit, `p`/`Space` pause, `1`–`4`/`Tab` views, `s` sort cycle, `r` rDNS toggle, `a` accept filter toggle, `l` loopback filter toggle, `c` clear counters, `?` help overlay.
- **Shared syslog line parser (`src/logparse.h`, `src/logparse.c`):** Non-destructive `parse_ipt_line()` extracting syslog timestamp (`HH:MM:SS`), action, interfaces, MAC, IPv4 addresses, protocol, and ports.
- **Unix man page (`man/ipta.1`):** Full section-1 manual page covering all actions, options, interactive keybindings, `~/.ipta` configuration file, log format, exit codes, and examples.
- **Binary deployment tarball target (`make dist-bin` / `make bindist`):** Packages stripped `bin/ipta`, `share/man/man1/ipta.1`, `share/doc/ipta/ipta.pdf`, `LICENSE`, `README`, and a standalone POSIX `install.sh` (supporting `--prefix`, `DESTDIR`, and `--uninstall`) into `ipta-<version>-<os>-<arch>.tar.gz` without source files or examples.
- **Optional `ncursesw` detection in `./configure`:** Added `--enable-tui`, `--disable-tui`, and `--mandir=DIR`, plus `ncurses` dev package support in `install_prerequisites.sh`.
- **`PROJECT.md` and `CHANGELOG.md`:** Consolidated project handoff notes, roadmap/proposals, and release history.

### Changed
- Updated `make install` / `make install-strip` / `make uninstall` in top-level `Makefile` to install and remove the `ipta` binary, `man/ipta.1` man page, and `manual/ipta.pdf` manual.
- Updated `./configure` and `Makefile` version to `0.3.4`.
- Updated `--help` (`print_help()`) to document `-I, --interactive <file>`.

## [v1.0.0] (Release-V0.3.4) - 2026-11-28

### Added
- **`--help` CLI option (`print_help()`):** Lists all supported actions, database options, DNS cache options, output/filtering options, aliases, and defaults.
- **GNU-style `./configure` and top-level `Makefile`:** Moved `src/Makefile` to project root, added `build/` object and `-MMD -MP` auto-dependency directory, auto-detection of `mysql_config`/`mariadb_config`/`pkg-config`, and standard GNU targets (`all`, `debug`, `tests`, `check`, `manual`/`docs`, `strip`, `install`, `install-strip`, `uninstall`, `clean`, `distclean`, `dist`, `help`) with `DESTDIR` and `PREFIX` support.
- **`install_prerequisites.sh`:** Cross-distro prerequisite installer supporting `apt-get`, `dnf`, `yum`, `pacman`, and `zypper` (`--mysql`, `--mariadb`, `--with-server`, `--with-docs`, `-y`/`--yes`).
- Updated `manual/ipta.pdf` and bumped version string to `Release-V0.3.4`.

### Fixed
- **Memory safety & crashes:**
  - Fixed 1-byte heap buffer overflow in `trimwhitespace()` on all-whitespace strings (`src/libfuncs.c`), added `NULL` guards to `strupr()`/`strlwr()`, and cast characters to `(unsigned char)` for `<ctype.h>` calls.
  - Fixed heap out-of-bounds read in `cfg_value_escape()` on trailing `\\\n`, fixed `cfg_free()` zeroing `sizeof(pointer)` instead of `sizeof(*st)`, fixed `cfg_value_set()` `NULL` check and string-literal mutation, and fixed `realloc`/`fread`/0-key leaks (`src/cfg2.c`).
  - Eliminated overlapping `sprintf(query_string, "%s...", query_string, ...)` undefined behavior and `QUERY_STRING_SIZE` buffer overflow in `import_syslog()` with tracked offset and automatic batch flushing (`src/import-syslog.c`).
  - Removed 5 `mysql_error(NULL)` segfaults across `src/dns_cache.c` and `src/import-syslog.c`.
  - Fixed `fclose(NULL)` crash in `follow()` when opening the log file fails (`src/follow.c`).
  - Fixed `strtok()` / `strcmp(NULL, "IPT:")` crashes on edge-case or truncated log lines in `follow.c` and `import-syslog.c`.
  - Fixed out-of-bounds `argv[i+2]` read and missing flag/index handling for `--dns-table` (`src/main.c`).
  - Replaced unbounded `scanf("%s")` in `--db-pass-i` with echo-disabled `fgets()` (`src/main.c`).
  - Fixed `dns_cache_get()` buffer overflow (`VARCHAR(256)` into 256-byte buffer) by passing explicit buffer size and `int ttl` (`src/dns_cache.c`, `src/ipta.h`).
  - Fixed missing NUL-termination in `dns_host_trim()` and ensured bounded `snprintf` copies throughout (`src/gethostbyaddr.c`, `src/main.c`).
  - Guarded `mysql_store_result()` and `NULL` database row columns across `analyze.c`, `dns_cache.c`, and `db_maintenance.c`.
- **SQL security & compatibility:**
  - Added `is_valid_sql_identifier()`, backtick-quoted SQL identifiers, and `mysql_real_escape_string()` escaping across database and DNS cache queries.
  - Made `analyze.c` `GROUP BY` queries compliant with MySQL `ONLY_FULL_GROUP_BY` mode and wired `--no-lo` and `--no-accept` filters.
  - Fixed `import_syslog()` emitting `NULL` instead of `''` for empty/invalid port numbers under MySQL strict mode.
  - Fixed `create_db()` calling `open_db()` (`USE`) before creating the database and unquoted password in `GRANT` (now uses `CREATE USER IF NOT EXISTS` + `GRANT` + `FLUSH PRIVILEGES`).
  - Fixed `dns_cache_delete_table()` invalid `DELETE * FROM` SQL to `DROP TABLE`, implemented `dns_cache_clear_table()`, and fixed `INTERVAL %d HOUR` syntax.
- **Logic, config & resource leak fixes:**
  - Fixed `~/.ipta` config parser loop exiting after the first recognized key (`break` → `continue`), fixed untrimmed `"analyzer limit"` comparison, handled `NULL` config values, and propagated final DB settings and `--ttl` to `dns_info` (`src/main.c`).
  - Fixed `cfg_hash_get()` broken hash (`hash *= hash` → FNV-1a prime `0x01000193u`) + `strcmp()` verification, and fixed `cfg_parse_buffer()` handling of leading blank lines, CRLF, and final lines without trailing `\n` (`src/cfg2.c`).
  - Fixed `follow.c` copy-paste bug overwriting `src_hostname` on `DST=` reverse DNS failure and clobbering `retval`.
  - Fixed `get_host_by_addr()` missing `NI_NAMEREQD`, unchecked `inet_pton()`, and hardcoded `"300"` TTL (`src/gethostbyaddr.c`).
  - Fixed inverted `create_db()` error check in `main.c`, wired `--delete-table` to `delete_table()`, fixed `--version` exit status, accepted both `--license` and `--licence`, removed duplicate `--db-name` block, and fixed `dns_info` `calloc` check and `free(st)`.
  - Fixed memory/connection leaks in `open_db()` (failed `USE`), `clear_database()` (`query`), and `analyze()` (5 early returns).
  - Fixed `dns_dump_cache()` returning `RETVAL_OK` on query failure and `import_syslog()` reporting total lines instead of inserted records.
  - Added header include guards (`ipta.h`, `cfg2.h`, `libfuncs.h`), removed stray semicolon in `ACTION_IMPORT`, switched `HOSTNAME_MAX_LEN` to `NI_MAXHOST`, and fixed missing newline in `print_usage()`.

## [0.1.3 - 0.3.3] - 2017-05 to 2020-05

### Added
- `-s`, `--scan <file>` mode for scanning complete log files to console (`src/follow.c`, `src/main.c`).
- `setup-ubuntu.sh` development setup script and `.gitignore`.
- Manual documentation for `--scan` and `--dns-create-table` initialization.

### Fixed
- Updated MySQL header includes for modern compilers (`src/db_maintenance.c`).
- Applied GCC compatibility patches and buffer size fixes across `src/` (contributions from Anders Olme).
- Fixed core dump in analyzer from reusing a freed pointer and replaced `fcloseall` with `fclose`.

## [Release-V0.2] - 2015-05-19

### Added
- Per-user `~/.ipta` INI configuration file support (`cfg2` parser) and manual documentation.
- Database maintenance helpers, reverse DNS cache subsystem (`dns_cache`), and real-time `--follow` mode.

## [Release-V0.1] - 2015-05-16

### Added
- Initial release of `ipta` syslog importer (`-i`), MySQL analyzer (`-a`), and LaTeX manual.
