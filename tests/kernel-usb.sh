#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Linux x86-64 with gcc, GNU ld and a NetBSD 11 source tree.
set -eu
cd "$(dirname "$0")/.."
tree=$(CDPATH= cd "${1:?NetBSD source root containing sys/ and common/}" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
ln -s "$tree/sys/arch/amd64/include" "$tmp/machine"
ln -s "$tree/sys/arch/amd64/include" "$tmp/amd64"
ln -s "$tree/sys/arch/x86/include" "$tmp/x86"
ld -r -b binary firmware/WIFI*.bin -o "$tmp/fw.o"
gcc -D_KERNEL -D__NetBSD__ -U__linux__ -U__linux -Ulinux -ffreestanding \
    -nostdinc -isystem "$tmp" -isystem "$tree/sys" -isystem "$tree/common/include" \
    -mno-red-zone -fno-pie -std=gnu11 -mgeneral-regs-only -O2 \
    -Wall -Wextra -Werror -Wno-unused-parameter -ffunction-sections \
    -fdata-sections -c tests/kernel_usb.c -o "$tmp/usb.o"
gcc -no-pie -Wl,--gc-sections,-z,noexecstack "$tmp/usb.o" "$tmp/fw.o" -o "$tmp/usb"
stdbuf -o0 "$tmp/usb"
