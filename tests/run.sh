#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${CC:-cc} -std=c11 -O1 -Wall -Wextra -Werror ${CFLAGS:-} -Isrc/sys/dev/usb tests/test.c -o "$tmp/check"
"$tmp/check"
