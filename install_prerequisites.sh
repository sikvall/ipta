#!/usr/bin/env bash
######################################################################
# install_prerequisites.sh
#
# Installs the compiler toolchain, build utilities, and MySQL/MariaDB
# client development libraries required to configure and compile ipta.
#
# Supports Debian/Ubuntu (apt-get), Fedora/RHEL/Rocky/Alma (dnf/yum),
# Arch Linux (pacman), and openSUSE (zypper).
######################################################################

set -euo pipefail

DB_BACKEND="auto"   # auto | mysql | mariadb
WITH_SERVER=0
WITH_DOCS=0
ASSUME_YES=0

print_help() {
	cat <<EOF
Usage: ./install_prerequisites.sh [OPTIONS]

Installs all build tools and MySQL/MariaDB client development libraries
required to compile ipta.

Options:
  --mysql         Prefer MySQL client development packages
  --mariadb       Prefer MariaDB client development packages
  --with-server   Also install a local MySQL/MariaDB database server
  --with-docs     Also install TeX Live packages needed for 'make manual'
  -y, --yes       Run non-interactively (auto-confirm package installation)
  -h, --help      Show this help message and exit

After running this script, build ipta with:
  ./configure
  make
  sudo make install
EOF
}

die() {
	echo "Error: $*" >&2
	exit 1
}

for arg in "$@"; do
	case "$arg" in
		--mysql)
			DB_BACKEND="mysql"
			;;
		--mariadb)
			DB_BACKEND="mariadb"
			;;
		--with-server)
			WITH_SERVER=1
			;;
		--with-docs)
			WITH_DOCS=1
			;;
		-y|--yes)
			ASSUME_YES=1
			;;
		-h|--help)
			print_help
			exit 0
			;;
		*)
			die "Unknown option '$arg' (try './install_prerequisites.sh --help')"
			;;
	esac
done

# Determine privilege escalation command
SUDO=""
if [ "${EUID:-$(id -u)}" -ne 0 ]; then
	if command -v sudo >/dev/null 2>&1; then
		SUDO="sudo"
	else
		die "This script must be run as root or with sudo installed."
	fi
fi

confirm_install() {
	local pm="$1"
	shift
	echo "Detected package manager: $pm"
	echo "Packages to install:"
	printf "  %s\n" "$@"
	if [ "$ASSUME_YES" -eq 0 ]; then
		printf "\nProceed with installation? [y/N] "
		read -r reply
		case "$reply" in
			[yY]|[yY][eE][sS]) ;;
			*)
				echo "Aborted."
				exit 0
				;;
		esac
	fi
}

install_apt() {
	local pkgs=(
		build-essential
		pkg-config
		git
		zlib1g-dev
		libssl-dev
		libncurses-dev
	)

	echo "Updating apt package index..."
	$SUDO apt-get update

	case "$DB_BACKEND" in
		mysql)
			pkgs+=(libmysqlclient-dev mysql-client)
			[ "$WITH_SERVER" -eq 1 ] && pkgs+=(mysql-server)
			;;
		mariadb)
			pkgs+=(libmariadb-dev libmariadb-dev-compat mariadb-client)
			[ "$WITH_SERVER" -eq 1 ] && pkgs+=(mariadb-server)
			;;
		auto)
			if apt-cache show libmysqlclient-dev >/dev/null 2>&1; then
				pkgs+=(libmysqlclient-dev)
				[ "$WITH_SERVER" -eq 1 ] && pkgs+=(mysql-server mysql-client)
			else
				pkgs+=(default-libmysqlclient-dev libmariadb-dev-compat)
				[ "$WITH_SERVER" -eq 1 ] && pkgs+=(mariadb-server mariadb-client)
			fi
			;;
	esac

	if [ "$WITH_DOCS" -eq 1 ]; then
		pkgs+=(texlive-latex-base texlive-latex-extra texlive-fonts-recommended)
	fi

	confirm_install "apt-get" "${pkgs[@]}"
	if [ "$ASSUME_YES" -eq 1 ]; then
		$SUDO apt-get install -y "${pkgs[@]}"
	else
		$SUDO apt-get install "${pkgs[@]}"
	fi
}

install_dnf_yum() {
	local pm="$1"
	local pkgs=(
		gcc
		make
		binutils
		pkgconf-pkg-config
		git
		zlib-devel
		openssl-devel
		ncurses-devel
	)

	case "$DB_BACKEND" in
		mysql)
			pkgs+=(mysql-devel mysql)
			[ "$WITH_SERVER" -eq 1 ] && pkgs+=(mysql-server)
			;;
		mariadb|auto)
			pkgs+=(mariadb-connector-c-devel mariadb)
			[ "$WITH_SERVER" -eq 1 ] && pkgs+=(mariadb-server)
			;;
	esac

	if [ "$WITH_DOCS" -eq 1 ]; then
		pkgs+=(texlive-latex texlive-collection-latexrecommended texlive-collection-latexextra)
	fi

	confirm_install "$pm" "${pkgs[@]}"
	if [ "$ASSUME_YES" -eq 1 ]; then
		$SUDO "$pm" install -y "${pkgs[@]}"
	else
		$SUDO "$pm" install "${pkgs[@]}"
	fi
}

install_pacman() {
	local pkgs=(
		base-devel
		pkgconf
		git
		zlib
		openssl
		mariadb-libs
		ncurses
	)

	if [ "$WITH_SERVER" -eq 1 ]; then
		pkgs+=(mariadb)
	fi

	if [ "$WITH_DOCS" -eq 1 ]; then
		pkgs+=(texlive-latex texlive-latexextra)
	fi

	confirm_install "pacman" "${pkgs[@]}"
	if [ "$ASSUME_YES" -eq 1 ]; then
		$SUDO pacman -Sy --needed --noconfirm "${pkgs[@]}"
	else
		$SUDO pacman -Sy --needed "${pkgs[@]}"
	fi
}

install_zypper() {
	local pkgs=(
		gcc
		make
		binutils
		pkg-config
		git
		zlib-devel
		libopenssl-devel
		libmariadb-devel
		ncurses-devel
	)

	if [ "$WITH_SERVER" -eq 1 ]; then
		pkgs+=(mariadb mariadb-client)
	fi

	if [ "$WITH_DOCS" -eq 1 ]; then
		pkgs+=(texlive-latex texlive-collection-latexrecommended)
	fi

	confirm_install "zypper" "${pkgs[@]}"
	if [ "$ASSUME_YES" -eq 1 ]; then
		$SUDO zypper --non-interactive install "${pkgs[@]}"
	else
		$SUDO zypper install "${pkgs[@]}"
	fi
}

if command -v apt-get >/dev/null 2>&1; then
	install_apt
elif command -v dnf >/dev/null 2>&1; then
	install_dnf_yum dnf
elif command -v yum >/dev/null 2>&1; then
	install_dnf_yum yum
elif command -v pacman >/dev/null 2>&1; then
	install_pacman
elif command -v zypper >/dev/null 2>&1; then
	install_zypper
else
	die "Unsupported distribution: could not find apt-get, dnf, yum, pacman, or zypper."
fi

echo ""
echo "Prerequisites installed. Verifying tools:"
printf "  gcc:          %s\n" "$(command -v gcc || echo 'missing')"
printf "  make:         %s\n" "$(command -v make || echo 'missing')"
printf "  mysql_config: %s\n" "$(command -v mysql_config || command -v mariadb_config || echo 'not found (will use pkg-config/headers)')"
echo ""
echo "You can now build ipta:"
echo "  ./configure"
echo "  make"
echo "  sudo make install"
