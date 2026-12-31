#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Linux host. First argument is a new work directory on a large volume.
set -eu
root=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
mkdir "${1:?new build directory required}"
cd "$1"
work=$PWD
for f in gnusrc.tgz sharesrc.tgz src.tgz syssrc.tgz; do
    curl -fLSs --retry 3 "https://cdn.netbsd.org/pub/NetBSD/NetBSD-11.1/source/sets/$f" -o "$f"
done
sha512sum -c "$root/tools/netbsd-11.1.SHA512"
for f in *.tgz; do tar xzf "$f"; done
"$root/tools/overlay.sh" "$work/usr/src"
cd usr/src
export KERNOBJDIR="$work/kernels"
mkdir "$KERNOBJDIR" "$work/out"
sh build.sh -U -O "$work/obj" -T "$work/tools" -m amd64 -j "${JOBS:-4}" tools kernel=MT7921UPROBE kernel=MT7921U
cp "$KERNOBJDIR/MT7921UPROBE/netbsd" "$work/out/netbsd.mt7921u-probe"
cp "$KERNOBJDIR/MT7921U/netbsd" "$work/out/netbsd.mt7921u"
cd "$work/out"
cp -R "$root/firmware" .
mkdir tools
cp "$root/tools/install-firmware.sh" tools/
printf "%s\n" "${GITHUB_SHA:-local}" >REVISION
for k in netbsd.mt7921u netbsd.mt7921u-probe; do
    file "$k" | grep -E "ELF 64-bit.*x86-64"
    strings "$k" | grep -q "read-only probe passed"
done
sha256sum netbsd.* >SHA256
