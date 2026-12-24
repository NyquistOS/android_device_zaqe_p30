#!/bin/bash
# SPDX-FileCopyrightText: The NyquistOS Project
# SPDX-License-Identifier: Apache-2.0
#
# Makes the P30 installer package from a signed release.
#
#   mkpackage.sh <release directory> <mtkclient clone> [<output directory>]
#
# The release directory is one of nyquist-sign.sh: signed-target_files.zip,
# whose images go in, and verify.txt, which must say that all checks passed.
# The host tools come from out/host of this tree. The output is
# nyquistos-<version>-p30-installer.zip and its .sha256.
set -euo pipefail

# The mtkclient the installer is written for and tested with
MTKCLIENT_URL=https://github.com/bkerler/mtkclient
MTKCLIENT_COMMIT=fa97df7df41140e60f215f24eea82cb46faf9ff0

here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../../../.." && pwd)
host=$top/out/host/linux-x86/bin
[ $# -ge 2 ] || { sed -n '5,14s/^# \{0,1\}//p' "$0"; exit 2; }
release=$(cd "$1" && pwd)
mtkclient=$2
out=$(mkdir -p "${3:-$release}" && cd "${3:-$release}" && pwd)
tf=$release/signed-target_files.zip

die() { echo "mkpackage.sh: $*" >&2; exit 1; }
grep -qx "All checks passed." "$release/verify.txt" ||
	die "$release/verify.txt does not say that the release verified"

work=$(mktemp -d "$out/.installer.XXXXXX")
trap 'rm -rf "${work:?}"' EXIT

prop() { unzip -p "$tf" SYSTEM/build.prop | sed -n "s/^$1=//p" | head -1; }
version=$(prop ro.lineage.version)
[ -n "$version" ] || version=$(unzip -p "$tf" PRODUCT/etc/build.prop |
	sed -n 's/^ro.lineage.version=//p' | head -1)
[ -n "$version" ] || die "no ro.lineage.version in $tf"
name=nyquistos-$version-installer
pkg=$work/$name
mkdir -p "$pkg"/{images,lib,tools}

echo "== Images of $version"
for p in boot init_boot vendor_boot dtbo vbmeta vbmeta_system vbmeta_vendor; do
	unzip -p "$tf" "IMAGES/$p.img" > "$pkg/images/$p.img"
done
for p in lk tee sspm gz spmfw preloader; do
	unzip -p "$tf" "RADIO/$p.img" > "$pkg/images/$p.img"
done
PATH=$host:$PATH TMPDIR=$work "$host/build_super_image" "$tf" "$pkg/images/super.img"
[ "$(od -An -tx4 -N4 "$pkg/images/super.img" | tr -d ' ')" = ed26ff3a ] ||
	die "super.img is not a sparse image"

echo "== Installer"
cp "$here/install.sh" "$here/INSTALL.md" "$pkg/"
# Windows wants its own line ends in these
for f in install restore; do
	sed 's/$/\r/' "$here/$f.bat" > "$pkg/$f.bat"
done
cp "$here/install.py" "$here/unit.py" "$here/requirements.txt" "$pkg/lib/"
cp "$here/../partitions/mkgpt.py" "$pkg/lib/"
cp "$here/../partitions/layout.txt" "$pkg/"
cp "$here/51-nyquistos-p30.rules" "$pkg/tools/"
cp "$host/fastboot" "$pkg/tools/"
cp "$top/system/core/fastboot/LICENSE" "$pkg/tools/fastboot.LICENSE"

# The parts of mtkclient that the installer uses, unmodified
git -C "$mtkclient" archive --prefix=mtkclient/ "$MTKCLIENT_COMMIT" \
	LICENSE README.md mtkclient/__init__.py mtkclient/Library \
	mtkclient/config mtkclient/payloads mtkclient/Loader/MTK_DA_V5.bin \
	mtkclient/Windows/libusb-1.0.dll |
	tar x -C "$pkg"
cat > "$pkg/mtkclient/ORIGIN" <<EOF
From $MTKCLIENT_URL, commit
$MTKCLIENT_COMMIT, unmodified, without the parts the installer
does not use. mtkclient is under the GNU GPL version 3 (LICENSE).
EOF
echo "$version" > "$pkg/VERSION"

echo "== Package"
(cd "$pkg" && find . -type f ! -name SHA256SUMS -printf '%P\n' | LC_ALL=C sort |
	xargs -d '\n' sha256sum > SHA256SUMS)
rm -f "$out/$name.zip"
(cd "$work" && zip -q -r -1 "$out/$name.zip" "$name")
(cd "$out" && sha256sum "$name.zip" > "$name.zip.sha256")
ls -l "$out/$name.zip"
