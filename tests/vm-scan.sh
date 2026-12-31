#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Run on a disposable cross.sh workspace, after copying production kernels.
set -eu
root=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
work=$(CDPATH= cd "${1:?cross build directory}" && pwd)
cd "$work"
mkdir vm
cd vm
sets=https://cdn.netbsd.org/pub/NetBSD/NetBSD-11.1/amd64/binary/sets
curl -fsSL --retry 3 "$sets/SHA512" -o SHA512
base=$(awk '$2 ~ /^\(base\.(tar\.xz|tgz|tar\.zst)\)$/ {print substr($2,2,length($2)-2); exit}' SHA512)
test -n "$base"
curl -fsSL --retry 3 "$sets/$base" -o "$base"
awk -v f="($base)" '$2==f {print $4 "  " substr(f,2,length(f)-2)}' SHA512 | sha512sum -c -
mkdir cd
tar -xf "$base" --strip-components=3 -C cd ./usr/mdec/boot ./usr/mdec/bootxx_cd9660
test -s cd/boot && test -s cd/bootxx_cd9660
printf 'consdev=com0,115200\ntimeout=1\nmenu=VM:boot netbsd\n' >cd/boot.cfg

# The injected test never ships in the artifact. Stop before root discovery.
src=$work/usr/src/sys
cat "$root/tests/vm_scan.c" >> "$src/dev/usb/if_mt7921u.c"
sed -i '/^[[:space:]]*config_finalize();/a\	{ extern void mt_vm_test(void); mt_vm_test(); }' "$src/kern/init_main.c"
grep 'mt_vm_test' "$src/kern/init_main.c"
export KERNOBJDIR="$work/kernels"
"$work/tools/bin/nbmake-amd64" -j4 -C "$KERNOBJDIR/MT7921U" netbsd
cp "$KERNOBJDIR/MT7921U/netbsd" cd/netbsd
strings cd/netbsd | grep 'MTVM PASS'
if strings "$work/out/netbsd.mt7921u" | grep -q 'MTVM PASS'; then exit 1; fi
"$work/tools/bin/nbmakefs" -t cd9660 -o 'bootimage=i386;cd/bootxx_cd9660,no-emul-boot,allow-multidot' boot.iso cd
for cpus in 1 2 4; do
echo "NetBSD VM: $cpus vCPU(s)"
: > console.log
qemu-system-x86_64 -accel tcg -m 768 -smp "$cpus" -nic none -display none -monitor none \
    -serial file:console.log -no-reboot -boot d -cdrom boot.iso &
pid=$!
trap 'kill "$pid" 2>/dev/null || true; tail -80 console.log' EXIT
for n in $(seq 1 150); do
    sleep 1
    if grep -q 'MTVM PASS: beacon, queued EAPOL and split TX header' console.log; then break; fi
    if grep -q 'panic:' console.log || ! kill -0 "$pid"; then exit 1; fi
done
grep -q 'MTVM 256 beacon/probe recoveries passed' console.log
grep -q 'MTVM link recovery passed' console.log
grep -q 'MTVM PASS: beacon, queued EAPOL and split TX header' console.log
if grep -q 'panic:' console.log; then exit 1; fi
kill "$pid" 2>/dev/null || true
wait "$pid" || true
trap - EXIT
grep MTVM console.log
mv console.log "console-$cpus.log"
done
