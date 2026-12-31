#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# No wireless credentials, SSIDs, IP addresses or full device inventory.
set -eu
uname -srm
sysctl -n kern.version | sed -n '1p'
usbdevs -dv | grep -Ei '0x0846|0x9060|A8000|mt7921u' || :
dmesg | grep -Ei 'mt7921u[0-9]|Nighthawk A8000' | tail -80 || :
if ifconfig mt7921u0 >/dev/null 2>&1; then
    ifconfig mt7921u0 | grep -E '^mt7921u0:|^[[:space:]]+(media|status):' || :
fi
