#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Build in a fresh directory without touching /usr/src or /netbsd.
set -eu
umask 022
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C TZ=UTC
root=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
if [ "$(uname -srm)" != 'NetBSD 11.1 amd64' ] || [ "$(id -u)" = 0 ]; then
    echo 'Use an ordinary account on NetBSD 11.1 amd64.' >&2
    exit 1
fi
setfile=${1:?path to NetBSD 11.1 syssrc.tgz}
work=${2:?supply a new directory for extraction and building}
[ "$#" = 2 ] || exit 2
jobs=${JOBS:-2}
case "$jobs" in 0*|*[!0-9]*) echo 'JOBS must be a positive integer.' >&2; exit 2;; esac
expected=$(awk '$2=="syssrc.tgz" {print $1}' "$root/tools/netbsd-11.1.SHA512")
test -n "$expected"
if [ "$(cksum -q -a SHA512 "$setfile")" != "$expected" ]; then
    echo 'Expected the pinned 11.1 syssrc.tgz.' >&2
    exit 1
fi
sh "$root/tests/run.sh"
sh "$root/tools/install-firmware.sh" --check
mkdir -m 700 "$work"
work=$(CDPATH= cd "$work" && pwd -P)
case "$work" in *[!A-Za-z0-9_./+-]*) echo 'Use a simple build path without whitespace.' >&2; exit 2;; esac
tar -xzf "$setfile" -C "$work"
sh "$root/tools/overlay.sh" "$work/usr/src"
sys=$work/usr/src/sys
mkdir "$work/out"
cd "$sys/arch/amd64/conf"
# Native bsd.sys.mk needs the real, disposable source and object paths for
# __FILE__ and debug remapping. Avoid inheriting the host's /etc/mk.conf.
export SOURCE_DATE_EPOCH=1796083200
for conf in MT7921U MT7921UPROBE; do
    obj=$work/$conf
    config -s "$sys" -b "$obj" "$conf"
    (
        cd "$obj"
        set -- -j "$jobs" MAKECONF=/dev/null MKREPRO=yes MKREPRO_TIMESTAMP="$SOURCE_DATE_EPOCH" \
            BUILDSEED=netbsd-cs-11.1 NETBSDSRCDIR="$work/usr/src" NETBSDOBJDIR="$obj"
        make "$@" depend
        make "$@"
    )
    case "$conf" in MT7921U) name=netbsd.mt7921u;; MT7921UPROBE) name=netbsd.mt7921u-probe;; esac
    # The separate debug file is local. Omit its path-sensitive CRC from the kit.
    objcopy -R .gnu_debuglink "$obj/netbsd" "$work/out/$name"
    strings "$work/out/$name" > "$obj/strings.txt"
    if grep -Fq "$work/" "$obj/strings.txt"; then
        echo 'Kernel contains a private staging path.' >&2
        exit 1
    fi
done
cd "$work/out"
cp -R "$root/firmware" .
mkdir tools
cp "$root/tools/install-firmware.sh" tools/
cp "$root/LICENSE" .
for k in netbsd.mt7921u-probe netbsd.mt7921u; do
    printf '%s  %s\n' "$(cksum -q -a SHA256 "$k")" "$k"
done >SHA256
echo "Test kit in $work/out. The boot configuration has not changed."
