# mt7921u(4) for NetBSD

`mt7921u` is an experimental native USB Wi-Fi driver for the **NETGEAR Nighthawk A8000** (MediaTek MT7921AU, USB ID `0846:9060`). It runs as part of a custom NetBSD 11.1 amd64 kernel.

**Build 9 connected automatically after a reboot on the test machine.** With the adapter plugged in, the machine booted the custom kernel, rejoined the WPA2 network and reached the Internet without manual Wi-Fi commands.

**Current limits** · US 2.4 GHz channels 1–11, 20 MHz, legacy 802.11b/g station mode and a fixed **1 Mb/s transmit rate**. The access point must allow that rate. The driver does not yet support 5 GHz, 6 GHz, 802.11n/ac/ax, WPA3, AP mode or automatic rate selection.

[Hardware test guide](TESTING.md) · [Build 9 source](https://github.com/freecomputation/mt7921u/tree/f8164d02615b75963954ecafb1429e8aa0d46dba) · [Build from source](#build-from-source) · [Source notes](SOURCES.md) · [Development plan](PLAN.md)

## Physical test results

On one A8000, the driver loaded the MediaTek firmware, discovered nearby networks and associated on channel 6. NetBSD's net80211 stack handled CCMP in software. The two Internet ping runs below took place before the separate reboot check.

| Internet ping test | Replies | Packet loss | Average round trip |
|---|---:|---:|---:|
| One minute | 60/60 | 0% | 11.19 ms |
| Five minutes | 300/300 | 0% | 11.03 ms |

All 360 packets received replies. No reconnect appeared in the visible supplicant output. These short tests measure reachability and latency. Sustained throughput, long-term stability, suspend/resume and repeated hot-unplug cycles remain unverified. A fatal USB transport error may require reconnecting the adapter.

## Try build 9

**Keep the stock `/netbsd` and a working recovery option.** Experimental kernels can hang or panic. First-time testers should follow the [two-stage guide](TESTING.md) from a local console before changing any boot defaults.

Get the `mt7921u-11.1-amd64-test-kit` artifact from [GitHub Actions run 9](https://github.com/freecomputation/mt7921u/actions/runs/52960764480). GitHub requires sign-in and retains it for seven days. After expiry, [build from source](#build-from-source) using the linked build 9 revision. The kit includes two alternate kernels and the [required firmware](firmware/README.md).

| Kernel in the kit | Purpose |
|---|---|
| `netbsd.mt7921u-probe` | Read-only hardware check. Verifies the USB interface, endpoints, chip ID and revision. |
| `netbsd.mt7921u` | Station kernel. Loads firmware and creates the Wi-Fi interface, typically `mt7921u0`. |

The original build 9 station kernel has SHA-256 `84cc3ae29cdc362bb06f273215f98cd12bfed96394b1d7905e7f1145949c2145`. Rebuilds can differ because kernel metadata includes the build time. Build 7 and build 9 use the same firmware.

### Automatic startup on the test machine

The tester installed the station kernel as `/netbsd.mt7921u9`. The following menu entry in `/boot.cfg` selected it while retaining the original kernel as a separate choice.

```text
menu=Boot NetBSD WiFi:rndseed /var/db/entropy-file;boot netbsd.mt7921u9
```

After a successful one-time boot, the tester set `default=4` because this was the fourth menu entry. Use the actual position on your machine. The [test guide](TESTING.md) uses the unnumbered filename from the kit. Match the boot entry to the filename you installed.

This example follows the test setup in `/etc/rc.conf` with a root-only WPA configuration at `/root/wifi.conf` (mode 600). Here `wm0` is the wired adapter and `mt7921u0` is the A8000. Adapt both names and the configuration path to your system. Edit existing settings to avoid duplicate entries.

```sh
dhcpcd=YES
dhcpcd_flags="-qMb -z wm0,mt7921u0"
wpa_supplicant=YES
wpa_supplicant_flags="-M -Dbsd -i mt7921u0 -c /root/wifi.conf"
```

After reboot, check `uname -v`, `wpa_cli -i mt7921u0 status` and `route -n get 1.1.1.1`. Look for the MT7921U kernel, a completed WPA connection and a route through the wireless interface. An Ethernet connection can also answer Internet pings.

## What changed since build 7

Build 7 established Internet connectivity but repeatedly disconnected. It started a new scan immediately after a firmware beacon-loss report. Build 9 first sends a directed probe. A valid beacon, probe response or accepted data from the associated access point cancels recovery. With the default NetBSD threshold, two seconds of silence trigger a rescan. The original disconnects lacked matching kernel logs, so their cause remains unconfirmed.

Build 8 failed a VM assertion because the simulated station used a different network record from the scan cache. Build 9 corrected the test to join the scanned node. The driver code was identical in those two builds. The corrected test passed on 1, 2 and 4 virtual CPUs, including 768 simulated recoveries in total and a silent-access-point rescan on each boot.

<details>
<summary>Build 7 rollback archive and earlier kernel warnings</summary>

**Avoid station builds 1–5.** Early builds had incomplete Ethernet interface state. Build 5 panicked during receive delivery after association. The driver now allocates the per-CPU input queue before registering the interface.

[Build 7 source](https://github.com/freecomputation/mt7921u/tree/baseline/build-7) is preserved for comparison and rollback.

The [build 7 run](https://github.com/freecomputation/mt7921u/actions/runs/52951542260) used commit `d814ae4fcb1677fec524ababfb684baa0d08ca27`. Its station kernel SHA-256 is `32db8c6ab914724b563e0b9ce843d94c1e6997a7c5ac32d1eebaa1d81ae8d534`. [Download the build 7 run 7 station kernel (.xz)](https://github.com/freecomputation/mt7921u/raw/81ceb802a0a2f4fda6809d0cf586234431a1103e/archive/netbsd.mt7921u7.xz) · [Rollback instructions](https://github.com/freecomputation/mt7921u/blob/81ceb802a0a2f4fda6809d0cf586234431a1103e/archive/README.md). The archive and source branches remain available after Actions artifacts expire. Rebuilds may differ because of kernel build metadata.

</details>

## Feedback

Reports from other A8000 owners are welcome in [GitHub Issues](https://github.com/freecomputation/mt7921u/issues). Include the NetBSD version, architecture, build number, USB ID, access point channel and the first step that failed. For disconnects, follow the [stability check](TESTING.md#check-link-stability). Redact SSIDs, addresses and serial numbers. Keep credentials, supplicant configuration files and crash dumps private.

## Build from source

For a native build, copy this repo and the official [11.1 syssrc.tgz](https://cdn.netbsd.org/pub/NetBSD/NetBSD-11.1/source/sets/syssrc.tgz) to a NetBSD 11.1 amd64 machine with the compiler set installed. Use a new work directory on a filesystem with room for two kernel builds. Run as a regular user.

```sh
sh tools/native.sh /path/to/syssrc.tgz "$HOME/mt7921u-build"
```

The script checks the archive and firmware, runs host tests, extracts a disposable source tree, regenerates USB IDs and builds both kernels. Use the resulting `out` directory with [TESTING.md](TESTING.md). The native script is provided for a local rebuild and has not been exercised on a physical NetBSD host here.

For a Linux cross-build, run `sh tools/cross.sh /path/to/new-work-directory` on a connected host with GCC, curl, GNU make, binutils and the usual NetBSD build prerequisites. This fetches the four 11.1 source sets, verifies pinned SHA-512 hashes and runs NetBSD build.sh. The workflow uses Ubuntu 24.04. The first build includes a complete cross toolchain and can take a long time.

## Tests and limitations

* `sh tools/install-firmware.sh --check` verifies the uncompressed firmware pair without installing it.
* `sh tests/run.sh` exercises the shared wire formats, real firmware metadata, modeled startup, radio configuration, scan, peer setup, TX/RX framing and error propagation. It injects an error at each of 471 simulated operations and exercises 50,000 randomized receive layouts.
* `sh tests/kernel-usb.sh /path/to/netbsd-src` on x86-64 Linux uses GCC and the NetBSD headers. It links the driver translation unit to a scripted USB controller, simulates both IN pipes, and checks short reads, timeout, unplug and 316 injected failures through the firmware path.
* After cross-building, `sh tests/vm-scan.sh /path/to/cross-workspace` modifies the disposable build tree and boots a separate test kernel in QEMU. Run it once per fresh workspace. It uses a synthetic interface, scripted command completions and a constructed RX descriptor. It checks interface activation, same-channel tuning, simulated firmware scan events and cancellation, rejection of a corrupt beacon, discovery of the expected SSID and channel in the NetBSD scan cache, and delivery of a synthetic EAPOL frame through the per-CPU network queue. It also checks transmit encapsulation with a split Ethernet header. On 1, 2 and 4 virtual CPUs it tests directed probe creation, 256 beacon/probe recoveries per boot, accepted data, foreign traffic, duplicate events, tick wrap and a silent AP rescan. The test joins the actual scan-cache node and models successful authentication and association before entering RUN. It does not perform a WPA handshake. No guest network access or physical USB device is used. The kernel in `out/` is copied before test injection.

These automated tests do not execute device firmware or prove RF behavior, WPA authentication, DHCP, throughput or real hot-unplug safety. Those checks require the physical adapter. Please include the first failing stage and scrubbed output from `sh tools/diagnose.sh` when reporting results.

## Files and licensing

* [Kernel front end](src/sys/dev/usb/if_mt7921u.c), [USB and firmware formats](src/sys/dev/usb/mt7921u_wire.h), [controller startup](src/sys/dev/usb/mt7921u_hw.h), [station setup](src/sys/dev/usb/mt7921u_sta.h)
* [Manual page](share/man/man4/mt7921u.4) and [NetBSD overlay](tools/overlay.sh)
* [BSD-2-Clause](LICENSE) for original code, [upstream notices](SOURCES.md), [separate MediaTek firmware terms](firmware/LICENCE.mediatek)
