# mt7921u(4)

Experimental native NetBSD USB Wi-Fi driver for the **NETGEAR Nighthawk A8000** (MediaTek MT7921AU, USB ID `0846:9060`). The target is NetBSD 11.1 on amd64. [Build 7](https://github.com/freecomputation/mt7921u/tree/baseline/build-7) is the working hardware baseline. A physical A8000 completed WPA2-Personal negotiation with CCMP on 2.4 GHz, obtained IPv4 connectivity and resolved a hostname. Both four-packet Internet ping tests succeeded and the route used mt7921u0. **The link repeatedly disconnected and reconnected.** These short tests establish basic connectivity only.

The [original build](https://github.com/freecomputation/mt7921u/actions/runs/52951542260) used commit `d814ae4fcb1677fec524ababfb684baa0d08ca27`. Its station kernel SHA-256 is `32db8c6ab914724b563e0b9ce843d94c1e6997a7c5ac32d1eebaa1d81ae8d534`. [Download the original build 7 station kernel (.xz)](https://github.com/freecomputation/mt7921u/raw/81ceb802a0a2f4fda6809d0cf586234431a1103e/archive/netbsd.mt7921u7.xz) · [Rollback instructions](https://github.com/freecomputation/mt7921u/blob/81ceb802a0a2f4fda6809d0cf586234431a1103e/archive/README.md). The archive and source branches remain available after Actions artifacts expire. Rebuilds may differ because of kernel build metadata.

**[Start with the two-stage test guide](TESTING.md)** · [Kernel builds](https://github.com/freecomputation/mt7921u/actions/workflows/kernel.yml) · [Source notes](SOURCES.md) · [Original plan](PLAN.md)

**Do not use station builds 1–5.** Builds 1–2 lack the full Ethernet interface state. Build 3 corrected that overlap, and build 5 discovered networks and associated with an access point on an A8000. A kernel panic followed during receive delivery. The driver now allocates the per-CPU input queue before registering the interface.

Use the **mt7921u-11.1-amd64-test-kit** artifact only from a successful build that passes the QEMU queued EAPOL delivery test. GitHub requires sign-in and retains artifacts for seven days. Both kernels are experimental. Keep the stock kernel and boot menu intact.

| Kernel | Expected behavior |
|---|---|
| netbsd.mt7921u-probe | Match only the expected vendor interface, enumerate endpoints and read chip ID and revision twice. No device writes or network interface. |
| netbsd.mt7921u | Load firmware, read factory capabilities and attach mt7921u0. Test US 2.4 GHz channels 1–11 with 20 MHz bandwidth, legacy b/g and WPA2-Personal using net80211 software CCMP. |

TX uses a fixed 1 Mb/s CCK rate. Use a test AP that permits that rate. The station profile is for US testing only. No 5 or 6 GHz, 802.11n/ac/ax, WPA3, AP mode, rate adaptation, confirmed radio acknowledgements or reliable suspend/resume yet. A fatal transport error requires reconnecting the adapter.

## Connection stability

**[Build 9](https://github.com/freecomputation/mt7921u/actions/runs/52960764480) passed the NetBSD VM tests and two physical A8000 connectivity tests.** WPA2-CCMP negotiation completed. No reconnect appeared in the visible supplicant log. Long-term stability remains unverified.

| Internet ping test | Replies | Packet loss | Average round trip |
|---|---:|---:|---:|
| One minute | 60/60 | 0% | 11.19 ms |
| Five minutes | 300/300 | 0% | 11.03 ms |

 Build 8 failed because the simulated station used a different node from the scan cache. Build 9 corrected the test to join the scanned node. The driver is identical in those two builds. The instrumented kernel passed on 1, 2 and 4 virtual CPUs with 768 simulated recoveries in total, plus silent-AP rescans on each boot. These tests cannot verify radio stability.

Station kernel SHA-256 for [the tested revision](https://github.com/freecomputation/mt7921u/commit/f8164d02615b75963954ecafb1429e8aa0d46dba) is `84cc3ae29cdc362bb06f273215f98cd12bfed96394b1d7905e7f1145949c2145`. Existing build 7 testers can keep the same firmware. Stage the new station kernel separately as `/netbsd.mt7921u9` and use `boot netbsd.mt7921u9` at the boot prompt. Keep both the stock kernel and build 7.

Build 7 immediately starts a new scan on a firmware beacon-loss event while connected. The new driver asks NetBSD to send a directed probe first. A valid beacon, probe response or accepted data from the associated AP cancels recovery. Two seconds of silence cause a rescan with the default NetBSD miss threshold. Repeated reports during the check do not restart the timer. Other causes of disconnection, including AP deauthentication, still follow normal net80211 handling.

The original disconnects were observed in wpa_supplicant without matching kernel event logs. The trigger remains unconfirmed. See the [stability check](TESTING.md#check-link-stability) to distinguish a beacon warning from a state change or interface reset.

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

The tests do not execute device firmware or prove RF behavior, WPA authentication, DHCP, throughput or real hot-unplug safety. Those checks require the physical adapter. Please include the first failing stage and scrubbed output from `sh tools/diagnose.sh` when reporting results.

## Files and licensing

* [Kernel front end](src/sys/dev/usb/if_mt7921u.c), [USB and firmware formats](src/sys/dev/usb/mt7921u_wire.h), [controller startup](src/sys/dev/usb/mt7921u_hw.h), [station setup](src/sys/dev/usb/mt7921u_sta.h)
* [Manual page](share/man/man4/mt7921u.4) and [NetBSD overlay](tools/overlay.sh)
* [BSD-2-Clause](LICENSE) for original code, [upstream notices](SOURCES.md), [separate MediaTek firmware terms](firmware/LICENCE.mediatek)
