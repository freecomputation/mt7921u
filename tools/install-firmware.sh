#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Only writes the two firmware files and their notice.
set -eu
cd "$(dirname "$0")/../firmware"
digest_file() {
    if command -v cksum >/dev/null && [ "$(uname -s)" = NetBSD ]; then
        cksum -a SHA256 -q "$1"
    else
        sha256sum "$1" | awk '{print $1}'
    fi
}
count=0
while read -r hash file; do
    case "$file" in
        WIFI_MT7961_patch_mcu_1_2_hdr.bin|WIFI_RAM_CODE_MT7961_1.bin) ;;
        *) exit 1 ;;
    esac
    if [ "$(digest_file "$file")" != "$hash" ]; then
        echo "Checksum failed for $file" >&2
        exit 1
    fi
    count=$((count+1))
done <SHA256
test "$count" -eq 2
echo "Firmware checksums passed"
if [ "${1:-}" = --check ]; then exit 0; fi
test "$#" -eq 0
dst=${DESTDIR:-}/libdata/firmware/mt7921u
if [ -z "${DESTDIR:-}" ] && [ "$(uname -s)" != NetBSD ]; then
    echo "Use --check or set DESTDIR on a staging host" >&2
    exit 1
fi
install -d -m 755 "$dst"
for f in WIFI_MT7961_patch_mcu_1_2_hdr.bin WIFI_RAM_CODE_MT7961_1.bin LICENCE.mediatek; do
    if [ -e "$dst/$f" ] && ! cmp -s "$f" "$dst/$f"; then
        echo "Refusing to replace different file $dst/$f" >&2
        exit 1
    fi
done
for f in WIFI_MT7961_patch_mcu_1_2_hdr.bin WIFI_RAM_CODE_MT7961_1.bin LICENCE.mediatek; do
    test -f "$dst/$f" || install -m 644 "$f" "$dst/$f"
done
echo "Firmware installed under $dst"
