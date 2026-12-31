#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Apply to a disposable NetBSD 11 source tree. No edits to a running system.
set -eu
root=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
tree=$(CDPATH= cd "${1:?supply a disposable NetBSD source directory}" && pwd)
d=$tree/sys/dev/usb
conf=$tree/sys/arch/amd64/conf
test -f "$conf/GENERIC" && test -f "$d/files.usb" && test -f "$d/../devlist2h.awk" || exit 1
if ! grep -Eq '^#define[[:space:]]+__NetBSD_Version__[[:space:]]+11' "$tree/sys/sys/param.h"; then
    echo "Expected NetBSD 11 sources" >&2
    exit 1
fi
if grep -q mt7921u "$d/files.usb" || grep -Eq '^product[[:space:]]+NETGEAR[[:space:]]+(A8000|[^[:space:]]+[[:space:]]+0x9060)' "$d/usbdevs"; then
    echo "Driver or ID already present. Use a clean tree." >&2
    exit 1
fi
for f in "$root"/src/sys/dev/usb/*; do test ! -e "$d/${f##*/}"; done
for f in MT7921U MT7921UPROBE; do test ! -e "$conf/$f"; done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
awk '/^product NETGEAR WNA1000M[[:space:]]/ { print; print "product NETGEAR A8000\t\t0x9060\tNighthawk A8000"; added++; next } { print } END { if (added != 1) exit 1 }' "$d/usbdevs" > "$tmp/usbdevs"
(cd "$tmp" && LC_ALL=C awk -f "$d/../devlist2h.awk" usbdevs)
grep -q USB_PRODUCT_NETGEAR_A8000 "$tmp/usbdevs.h"
cp "$tmp"/usbdevs* "$d/"
cp "$root"/src/sys/dev/usb/* "$d/"
cp "$root"/src/sys/arch/amd64/conf/MT7921U* "$conf/"
cat >> "$d/files.usb" <<'END'

# NETGEAR A8000 (MediaTek MT7921AU)
device mt7921u: ether, ifnet, arp, wlan, firmload
attach mt7921u at usbifif
file dev/usb/if_mt7921u.c mt7921u
END
