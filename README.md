# mt7921u(4)

Experimental native NetBSD USB Wi-Fi driver for the **NETGEAR Nighthawk A8000** (MediaTek MT7921AU, USB ID `0846:9060`). The target is NetBSD 11.1 on amd64. Hardware testing has reached channel scanning. Association and data transfer remain unverified.

**[Start with the two-stage test guide](TESTING.md)** · [Kernel builds](https://github.com/freecomputation/mt7921u/actions/workflows/kernel.yml) · [Source notes](SOURCES.md) · [Original plan](PLAN.md)

**Do not run the station kernels from builds 1 or 2.** Interface activation froze a test machine. Build 3 corrected an overlap between Ethernet multicast state and the wireless interface pointer. On the physical A8000, the probe identified chip 0x7961 and the station kernel loaded firmware and scanned channels without reproducing that freeze. The scan list stayed empty. No Wi-Fi connection has been demonstrated.

Use the **mt7921u-11.1-amd64-test-kit** artifact only from a successful build with the QEMU scan check. GitHub requires sign-in and retains artifacts for seven days. Both kernels are experimental. Keep the stock kernel and boot menu intact.

| Kernel | Expected behavior |
|---|---|
| netbsd.mt7921u-probe | Match only the expected vendor interface, enumerate endpoints and read chip ID and revision twice. No device writes or network interface. |
| netbsd.mt7921u | Load firmware, read factory capabilities and attach mt7921u0. Test US 2.4 GHz channels 1–11 with 20 MHz bandwidth, legacy b/g and WPA2-Personal using net80211 software CCMP. |

TX uses a fixed 1 Mb/s CCK rate. Use a test AP that permits that rate. The station profile is for US testing only. No 5 or 6 GHz, 802.11n/ac/ax, WPA3, AP mode, rate adaptation, confirmed radio acknowledgements or reliable suspend/resume yet. A fatal transport error requires reconnecting the adapter.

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
* After cross-building, `sh tests/vm-scan.sh /path/to/cross-workspace` modifies the disposable build tree and boots a separate test kernel in QEMU. Run it once per fresh workspace. It uses a synthetic interface, scripted command completions and a constructed RX descriptor. It checks interface activation, same-channel tuning, simulated firmware scan events and cancellation, rejection of a corrupt beacon and discovery of the expected SSID and channel in the NetBSD scan cache. No guest network access or physical USB device is used. The kernel in `out/` is copied before test injection.

The tests do not execute device firmware or prove RF behavior, WPA authentication, DHCP, throughput or real hot-unplug safety. Those checks require the physical adapter. Please include the first failing stage and scrubbed output from `sh tools/diagnose.sh` when reporting results.

## Files and licensing

* [Kernel front end](src/sys/dev/usb/if_mt7921u.c), [USB and firmware formats](src/sys/dev/usb/mt7921u_wire.h), [controller startup](src/sys/dev/usb/mt7921u_hw.h), [station setup](src/sys/dev/usb/mt7921u_sta.h)
* [Manual page](share/man/man4/mt7921u.4) and [NetBSD overlay](tools/overlay.sh)
* [BSD-2-Clause](LICENSE) for original code, [upstream notices](SOURCES.md), [separate MediaTek firmware terms](firmware/LICENCE.mediatek)
