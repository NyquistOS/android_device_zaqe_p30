#!/bin/bash
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#
# Prepares this computer, then runs lib/install.py. See INSTALL.md.
#
#   ./install.sh                      back up a stock P30 and install NyquistOS
#   ./install.sh backup               only back it up
#   ./install.sh restore <backup>     put a backup back
#   ./install.sh --help               all options
set -euo pipefail

cd "$(dirname "$(readlink -f "$0")")"

die() { echo "install.sh: $*" >&2; exit 1; }

case $(uname -s)-$(uname -m) in
	Linux-x86_64|Darwin-*) ;;
	*) die "this needs a 64-bit PC with Linux or Windows, or a Mac" ;;
esac
[ "$(id -u)" != 0 ] ||
	die "run this as your normal user; it asks for sudo when it needs it"
python=python3
if [ "$(uname -s)" = Darwin ]; then
	# The one from python.org; Apple's is too old
	python=/Library/Frameworks/Python.framework/Versions/Current/bin/python3
	[ -x "$python" ] || python=python3
fi
"$python" -c 'import sys; sys.exit(sys.version_info < (3, 10))' ||
	die "this needs Python 3.10 or newer; get it from https://www.python.org/downloads/"

for arg; do
	case $arg in -h|--help) exec "$python" -I lib/install.py "$@" ;; esac
done

# Access to the unit's USB modes, and no ModemManager probing it meanwhile
rule=/etc/udev/rules.d/51-nyquistos-p30.rules
if [ "$(uname -s)" = Linux ] && ! cmp -s tools/51-nyquistos-p30.rules "$rule"; then
	echo "Installing the USB access rule $rule (sudo asks for your password)."
	sudo install -m 644 tools/51-nyquistos-p30.rules "$rule"
	sudo udevadm control --reload
	sudo udevadm trigger --subsystem-match=usb
fi

modules='import usb.core, usb.backend.libusb1 as b, serial, colorama, Cryptodome.Cipher.AES'
[ "$(uname -s)" = Linux ] || modules="$modules; import libusb_package"
if ! "$python" -c "$modules" 2>/dev/null; then
	system=$python
	python=.venv/bin/python
	if ! "$python" -c "$modules" 2>/dev/null; then
		echo "Installing the Python modules of the flashing tool into .venv."
		"$system" -m venv --clear .venv ||
			die "python3 cannot make a virtual environment; on Debian and Ubuntu, install python3-venv"
		"$python" -m pip install --quiet --disable-pip-version-check \
			-r lib/requirements.txt || die "pip failed; is there a network?"
	fi
fi
if [ "$(uname -s)" = Darwin ]; then
	# Only root may take the unit from the system's own serial driver
	echo "The installer needs your Mac password to use the USB port. Nothing"
	echo "shows while you type it."
	result=0
	sudo caffeinate -i "$python" lib/install.py ${1+"$@"} || result=$?
	# What it wrote belongs to the user
	for f in backups .state install.log; do
		[ ! -e "$f" ] || sudo chown -R "$(id -u):$(id -g)" "$f"
	done
	exit $result
fi

"$python" -c 'import sys, usb.backend.libusb1 as b; sys.exit(b.get_backend() is None)' ||
	die "install libusb 1.0 (libusb-1.0-0 on Debian and Ubuntu, libusb1 on Fedora)"

exec "$python" lib/install.py "$@"
