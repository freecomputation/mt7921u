#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Build in a fresh directory without touching /usr/src or /netbsd.
set -eu
root=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
if [ "$(uname -srm)" != 'NetBSD 11.1 amd64' ]; then
    echo "This native build is for NetBSD 11.1 amd64 only." >&2
    exit 1
fi
setfile=${1:?path to NetBSD 11.1 syssrc.tgz}
work=${2:?supply a new directory for extraction and building}
expected=$(awk '$2=="syssrc.tgz" {print $1}' "$root/tools/netbsd-11.1.SHA512")
test -n "$expected"
if [ "$(cksum -q -a SHA512 "$setfile")" != "$expected" ]; then
    echo "Not the pinned 11.1 syssrc.tgz" >&2
    exit 1
fi
sh "$root/tests/run.sh"
sh "$root/tools/install-firmware.sh" --check
mkdir "$work"
work=$(CDPATH= cd "$work" && pwd)
tar -xzf "$setfile" -C "$work"
sh "$root/tools/overlay.sh" "$work/usr/src"
sys=$work/usr/src/sys
mkdir "$work/out"
cd "$sys/arch/amd64/conf"
for conf in MT7921UPROBE MT7921U; do
    config -s "$sys" -b "$work/$conf" "$conf"
    (cd "$work/$conf" && make depend && make -j "${JOBS:-2}")
done
cd "$work/out"
cp ../MT7921UPROBE/netbsd netbsd.mt7921u-probe
cp ../MT7921U/netbsd netbsd.mt7921u
cp -R "$root/firmware" .
mkdir tools
cp "$root/tools/install-firmware.sh" tools/
for k in netbsd.mt7921u-probe netbsd.mt7921u; do
    printf '%s  %s\n' "$(cksum -q -a SHA256 "$k")" "$k"
done >SHA256
echo "Test kit in $work/out. The boot configuration has not changed."
