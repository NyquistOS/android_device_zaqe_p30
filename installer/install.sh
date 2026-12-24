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

[ "$(uname -s)-$(uname -m)" = Linux-x86_64 ] ||
	die "this needs Linux on a 64-bit PC; a live system on a USB stick will do"
[ "$(id -u)" != 0 ] ||
	die "run this as your normal user; it asks for sudo when it needs it"
command -v python3 >/dev/null || die "install python3 first"
python3 -c 'import sys; sys.exit(sys.version_info < (3, 10))' ||
	die "this needs Python 3.10 or newer"

for arg; do
	case $arg in -h|--help) exec python3 -I lib/install.py "$@" ;; esac
done

# Access to the unit's USB modes, and no ModemManager probing it meanwhile
rule=/etc/udev/rules.d/51-nyquistos-p30.rules
if ! cmp -s tools/51-nyquistos-p30.rules "$rule"; then
	echo "Installing the USB access rule $rule (sudo asks for your password)."
	sudo install -m 644 tools/51-nyquistos-p30.rules "$rule"
	sudo udevadm control --reload
	sudo udevadm trigger --subsystem-match=usb
fi

modules='import usb.core, usb.backend.libusb1 as b, serial, colorama, Cryptodome.Cipher.AES'
python=python3
if ! python3 -c "$modules" 2>/dev/null; then
	python=.venv/bin/python
	if ! "$python" -c "$modules" 2>/dev/null; then
		echo "Installing the Python modules of the flashing tool into .venv."
		python3 -m venv --clear .venv ||
			die "python3 cannot make a virtual environment; on Debian and Ubuntu, install python3-venv"
		"$python" -m pip install --quiet --disable-pip-version-check \
			-r lib/requirements.txt || die "pip failed; is there a network?"
	fi
fi
"$python" -c 'import sys, usb.backend.libusb1 as b; sys.exit(b.get_backend() is None)' ||
	die "install libusb 1.0 (libusb-1.0-0 on Debian and Ubuntu, libusb1 on Fedora)"

exec "$python" lib/install.py "$@"
