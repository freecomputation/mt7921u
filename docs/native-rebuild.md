# Rebuilding the NetBSD 11.1 amd64 test kit

Use a regular account with the native compiler set. Save the authenticated `syssrc.tgz` and this checkout. Choose unused directories with simple names on a filesystem with several GiB available. The script checks the source hash, the firmware pair and the protocol tests before compiling.

```sh
JOBS=2 sh tools/native.sh /path/to/syssrc.tgz /path/to/build-a
JOBS=2 sh tools/native.sh /path/to/syssrc.tgz /path/to/build-b
cmp /path/to/build-a/out/netbsd.mt7921u /path/to/build-b/out/netbsd.mt7921u
cmp /path/to/build-a/out/netbsd.mt7921u-probe /path/to/build-b/out/netbsd.mt7921u-probe
```

The fixed UTC epoch, source mapping and build seed make the comparison independent of local paths and wall time. Keep debug files in each build directory for diagnosis. The kit carries separate MediaTek terms. Keep GENERIC as the default boot option. A successful build or a VM boot cannot confirm adapter operation, radio behavior or recovery on physical hardware.
