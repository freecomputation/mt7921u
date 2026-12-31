# mt7921u(4) for NetBSD — engineering plan

**Original engineering plan · 31 December 2026.** See [README.md](README.md) for implementation status and [TESTING.md](TESTING.md) for the current procedure. The first useful release must carry traffic through a NETGEAR Nighthawk A8000 on NetBSD/amd64 using the base system's wireless tools. A successful probe, scan or association alone is insufficient.

## Identity and scope

Use **mt7921u** as the kernel base name, **mt7921u0** as unit zero and **if_mt7921u.c** as the front end. NetBSD [getdevbase](https://github.com/NetBSD/src/blob/76e719e3c6d2633dd7599ee8ffcbe1e5197bc759/usr.bin/config/sem.c#L605-L628) rejects a trailing digit. The Linux module name is mt7921u, the retail part is described as MT7921AU, and the firmware family says MT7961. These identifiers describe different layers of the same target.

| Check | Expected evidence | If different |
|---|---|---|
| Physical product | NETGEAR A8000, AXE3000 | Identify the actual product separately |
| USB | 0846:9060 and interface ff/ff/ff, as in the [retail report and upstream patch](https://lists.infradead.org/pipermail/linux-mediatek/2023-April/060255.html) | Decline other IDs, even 0846:9065, until separately qualified |
| Silicon | Low 16 bits of MT_HW_CHIPID expected to be 0x7961, record revision | Report raw results and stop before writes |
| OS | NetBSD 11.1 amd64 is the working target | Check uname and kernel configuration against the source used to build |

The USB ID is a reference expectation. There is no confirmed capture of this particular unit here. A Realtek 0bda:b812 device is unrelated and must never match. Do not guess from a ugen unit number. No storage-mode switching without evidence.

First support infrastructure station mode on 2.4 GHz, 20 MHz, legacy b/g rates, WPA2-Personal with CCMP, IPv4 DHCP and ordinary unicast and multicast. Use a test AP that permits legacy rates. Next qualify 5 GHz non-DFS channels where permitted. Keep 6 GHz, HT/VHT/HE, WPA3, DFS, power saving, AP mode, monitor mode, aggregation offloads and additional IDs out of the first capability bitmap. Revisit each against the actual stack and firmware. The AXE3000 label is not a throughput target.

## Source map

The [NetBSD research snapshot](https://github.com/NetBSD/src/tree/76e719e3c6d2633dd7599ee8ffcbe1e5197bc759) is from netbsd-11. Its sys/sys/param.h reports 11.1_STABLE. Treat the installed release and a moving branch as separate builds. The reviewed USB configuration has no matching native A8000 entry. Recheck at implementation time.

| Question | Primary code to inspect |
|---|---|
| Which NetBSD object owns the interface? | [usb_subr.c](https://github.com/NetBSD/src/blob/76e719e3c6d2633dd7599ee8ffcbe1e5197bc759/sys/dev/usb/usb_subr.c#L1201-L1250), usbdi.h, if_cdce.c for interface matching, files.usb for attachment declarations |
| How does a NetBSD USB WLAN driver bind the stack? | [if_run.c](https://github.com/NetBSD/src/blob/76e719e3c6d2633dd7599ee8ffcbe1e5197bc759/sys/dev/usb/if_run.c#L678-L766), if_urtwn.c, sys/net80211/ieee80211_{var.h,proto.c,crypto.c,ioctl.c}. Reuse lifecycle patterns only. The radio protocols differ. |
| What crosses the USB bus? | [Linux v6.12 mt76](https://github.com/torvalds/linux/tree/adc218676eef25575469234709c2d87185ca223a/drivers/net/wireless/mediatek/mt76/), especially [mt7921/usb.c](https://github.com/torvalds/linux/blob/adc218676eef25575469234709c2d87185ca223a/drivers/net/wireless/mediatek/mt76/mt7921/usb.c#L15-L79), mt792x_usb.c, usb.c, mt76.h, mt792x_regs.h. Compare later upstream corrections before freezing constants. |
| How does firmware start? | mt792x_core.c mt792x_load_firmware, mt76_connac_mcu.c mt76_connac2_load_patch and mt76_connac2_load_ram, mt7921/mcu.c and init.c |
| How do we build frames and manage peers? | mt7921/mac.c mt7921_mac_fill_rx and mt7921_usb_sdio_tx_prepare_skb, mt7921/main.c and mcu.c. Cross-check [OpenBSD mwx](https://github.com/openbsd/src/blob/c6238d555598004b4dd9a7b5bae513f71b0019ae/sys/dev/pci/if_mwx.c) for MCU commands, scan completion and station records. Its PCI rings, interrupts and DMA ownership do not apply to USB. |

Write original NetBSD C under the repository's BSD-2-Clause license. Track provenance per file and preserve applicable notices for any adapted material. The v6.12 mt76 files reviewed carry ISC headers. Check the exact revision of every source used. Keep device firmware separate from driver licensing.

## Execution order for the next session

On **Begin**, read this plan and current repository state, record source commits, then implement the following in order. Maintain a table of implemented, compiled, simulated and hardware-confirmed results per stage. Continue independent implementation and testing while physical evidence is pending. Distribute one staged test kit so the tester can stop at the first failure. Never advance a live device past a failed prerequisite.

### 1. Build and probe without writes

* Maintain a NetBSD source overlay under sys/dev/usb, small patches for existing files, a dedicated sys/arch/amd64/conf/MT7921U including GENERIC, portable tests under tests and build/packaging helpers under tools. Start with a separate kernel so no loadable module ABI or live kernel replacement is required.
* Add NETGEAR A8000 to usbdevs and regenerate headers with the tree's Makefile.usbdevs and matching NetBSD tools. Check generated string limits. Register device mt7921u with ether, ifnet, arp, wlan and firmload dependencies in files.usb. Attach at **usbifif** with struct usbif_attach_arg. Add `mt7921u* at uhub? port ? configuration ? interface ?` in the test config only. Keep generic ugen fallback for other devices. Do not reset a configuration already chosen by the USB core.
* Inspect the active alternate setting before claiming. Validate VID, PID, interface triple, endpoint directions, types, distinct addresses and packet sizes. Expect two bulk IN roles (data, command response) and six bulk OUT roles (in-band command, BE, BK, VI, VO, HCCA) in descriptor order per mt76. Record actual addresses and speed. Reject ambiguous layouts. Never infer roles by sorting endpoint numbers.
* Under a serialized, bounded control path issue vendor/device IN request 0x63. Put the upper address half in wValue and lower half in wIndex. Require exactly four bytes, little-endian. Read 0x70010200 and 0x70010204 for chip and revision. Repeat for stability. Reject short, all-ones and implausible identity replies. Log USB status separately from returned values. Probe mode ends here without firmware, radio traffic or a network interface.
* Pass when unrelated fixtures decline, the target prints one consistent identity and unplug during any partial attach leaves no callback behind.

### 2. Transport and lifetime

Split register/descriptor definitions into if_mt7921ureg.h, ownership into if_mt7921uvar.h, command and firmware handling into mt7921u_mcu.c, and frame handling into mt7921u_txrx.c as the code grows. Keep device state per instance. Use bounded preallocated transfers and queue depths. Start with one in-flight MCU request. Use a sleepable worker for synchronous USB operations, firmware I/O and state changes. Completion callbacks enqueue bounded work or signal waiters without sleeping. A worker waiting for a reply must never be the only consumer able to deliver it.

After identity verification, use extended write request 0x66 for documented registers only. Serialize read-modify-write. Distinguish cold power-on from firmware already running. Follow mt7921u_probe and mt792xu_wfsys_reset for warm reset, MCU power, queue allocation, receive submission and USB DMA configuration. No persistent EEPROM writes. Bring up response reception before the first command requiring an acknowledgement.

Use the Connac2 command format with the correct legacy or unified header per opcode. Send normal commands on in-band OUT and firmware scatter on **BE OUT**. Add the USB header and zero padding to a four-byte boundary plus four more bytes. Keep wire length distinct from logical payload length. Match replies by current generation, sequence and expected event/status format. Split unsolicited events from replies. On timeout retire the request and resynchronize before sequence reuse. Bound each poll and reset attempt.

On stop or detach mark dying, block submissions, invalidate the generation, wake waiters, halt callouts, abort pipes, drain callbacks and workers, unregister initialized network/PM state and free transfers and pipes in reverse ownership order. Never hold a lock needed by a callback while draining. Test unplug during each wait and recovery after stalls, suspend and warm reboot.

### 3. Firmware and calibrated radio

Use [firmload(9)](https://man.netbsd.org/firmload.9) from sleepable context after the root filesystem is available. Support late insertion and retry after missing files. Use firmware_open with driver directory mt7921u and these uncompressed basenames under /libdata/firmware/mt7921u/ by default.

1. `WIFI_MT7961_patch_mcu_1_2_hdr.bin` — ROM patch
2. `WIFI_RAM_CODE_MT7961_1.bin` — main firmware

The [MediaTek submission](https://lists.infradead.org/pipermail/linux-mediatek/2024-August/082741.html) identifies both files. Before packaging, select a matched pair from one pinned [linux-firmware](https://gitlab.com/kernel-firmware/linux-firmware) revision. Record SHA-256, size, source, WHENCE entry and LICENCE.mediatek terms. Include notices with any permitted redistribution. Otherwise provide a staging tool for locally supplied files. Do not require connectivity on the test machine.

Validate both images before upload. Check patch section counts, big-endian fields, RAM trailer and little-endian region records, alignment, offsets, permitted destinations and cumulative sizes with checked arithmetic. Reject unsupported formats and truncated regions. Preserve download mode and encryption flags expected by the device. Enable download mode, obtain patch semaphore, handle already-installed status, initialize and stream bounded regions, finish patch and release acquired semaphore on every path. Transfer RAM regions, honor start override flags and poll N9 ready with a deadline. Clear download mode on exit or reset on failure. Require a valid NIC capability response as proof of execution.

Read the factory address, chain configuration and calibration through supported MCU/efuse paths. Configure EEPROM source, MAC tables, station slots, receive filters and channel/power limits. Linux v6.12 skips its CLC loader for USB in mt7921_load_clc. Verify current USB-specific behavior separately from PCI. Keep transmission disabled unless the channel, regulatory domain, calibration and power constraints are established. Fail closed on invalid factory data.

### 4. Receive, scan and transmit

* Register ifnet and ieee80211com after obtaining a valid address. Follow if_run for if_initialize, ieee80211_ifattach, media callbacks, saved ic_newstate and if_register. Keep the driver state distinct from the stack's INIT, SCAN, AUTH, ASSOC and RUN. Cancel stale transitions on down, detach or a new scan.
* Decode USB receive boundaries, packet type, descriptor groups, padding and optional metadata with per-record bounds. Route MCU events, TX status and ordinary RX separately. Prefer raw 802.11 frames with hardware header translation disabled. Validate FCS handling and signal units, pass accepted frames with balanced node references to ieee80211_input. Prove passive reception of a known beacon before enabling probes.
* Start with one legal fixed channel. Test whether host-directed tuning yields beacons and a working dwell timer with ieee80211_next_scan. If firmware requires scan offload, translate the net80211 channel list into MCU scan requests and feed received management frames to the stack. Complete once on the matching scan event or report timeout. Never run two scan schedulers.
* Prioritize management and EAPOL traffic. Use ieee80211_encap for outbound Ethernet data, build the correct TX descriptor, station index, queue and USB framing. Track transfer completion separately from radio acknowledgement and firmware TX status. Bound outstanding identifiers and restart a backpressured queue. Test association and bidirectional ARP on an isolated test AP.
* Synchronize device, BSS and peer records at authentication, association and disconnect. Verify WCID allocation, broadcast handling, rates and link loss. Avoid carrying peer state across resets.

### 5. Protected connection and recovery

Use NetBSD wpa_supplicant with its BSD backend. Prefer net80211 software CCMP if raw protected frames and unchanged IV/MIC fields survive both directions. Verify this on the wire before claiming support. Otherwise implement MCU pairwise and group key installation/deletion, completion ordering and replay handling using the stack hooks. Never encrypt twice. Block ordinary data until authorized. Test wrong credentials, successful reauthentication, multicast after group rekey, AP restart and clean key removal on down. Keep passwords, keys and frame payloads out of logs.

After association require a DHCP lease on mt7921u0, correct route, gateway reachability, DNS and a verified bidirectional LAN file transfer. Exclude other network routes when evaluating success. Then test idle, load, reconnect, suspend and detach. If resume cannot restore state, force a clean reinitialization and report link loss.

## Verification and delivery

| Environment | Required evidence |
|---|---|
| Host tests | Portable C tests of actual shared encoders/parsers with warnings as errors and sanitizers. Valid and truncated images, offset overflow, malformed endpoint sets, RX groups, padding, stale replies, sequence wrap, lost events, allocation failures and cancellation. Compare expected bytes with independent reference vectors. |
| NetBSD build | Record source revision, config diff, host tool versions and logs. From a clean patched source root run `./build.sh -U -m amd64 -j4 tools` then `./build.sh -U -m amd64 -j4 kernel=MT7921U`. Build a diagnostic variant and an ordinary one. Confirm unrelated GENERIC still builds. |
| VM | Boot the alternate kernel without the USB device, exercise negative matches where possible and verify rollback. Emulated USB alone cannot establish radio support. |
| Physical A8000 | Cold plug, boot attached, warm replug, direct port and hub, USB 2 and 3 where available. Target 20 plug cycles, 10 up/down cycles, 5 AP restarts and 60 minutes under mixed traffic. Require no panic, hang, stuck queue, unexplained resource growth or manual reboot to reconnect. Record packet loss and throughput separately. |

If full source or cross-tools are unavailable in the development workspace, supply a reproducible build recipe and mark the kernel unbuilt until a real build succeeds. Never present host tests as a kernel build. Keep raw test logs private unless scrubbed.

### Offline handoff for the tester

Deliver the exact source patch, build manifest, checksums, firmware staging instructions, diagnostic collector, mt7921u(4) manual and separate probe and full test kernels when built. Include the matching kernel symbols for diagnosis. Preserve the working /netbsd, its modules and boot defaults. Use separate filenames such as /netbsd.mt7921u-probe and /netbsd.mt7921u on the boot filesystem. Verify recovery access before booting either once from the boot prompt. Return to the original kernel by rebooting with the unchanged default.

1. With the stock kernel record `uname -a`, `sysctl kern.version` and `usbdevs -dv` before and after inserting only the A8000. Save the new dmesg lines.
2. Boot the probe kernel. Compare VID/PID, interface, endpoint roles and silicon revision. A probe-only boot should not expose a usable network interface. Stop on a mismatch.
3. Stage verified firmware and boot the full kernel. Check dmesg for patch, RAM, readiness and capability results. Run `ifconfig mt7921u0 up`, inspect `ifconfig mt7921u0` and use [wlanctl](https://man.netbsd.org/wlanctl.8) to view discovered nodes.
4. Use a private local supplicant configuration and test DHCP only after association. Record the first failed stage, build ID, USB speed, firmware hashes, counters and redacted logs. Omit SSIDs, MACs and credentials from shared reports.

### Fault isolation

| Last success | First checks |
|---|---|
| USB enumeration only | Config inclusion, interface match, alternate setting, competing attachment |
| Chip ID only | Power/reset ordering, response pipe and DMA enablement |
| Patch semaphore only | Scatter endpoint, chunk sizing, padding and acknowledgement policy |
| N9 ready only | MCU command version, event demultiplexing and capability parser |
| Interface up, no beacons | Channel grant, filters, RX layout and scan ownership |
| Beacons, no association | Management TX status, station/BSS updates and rates |
| Association, no lease | EAPOL completion, key ownership, multicast, ARP and DHCP separately |
| Works until replug | Generation invalidation, outstanding transfers, firmware warm state and cleanup |

The first release is experimental until the physical checks pass. Afterward prepare separate upstreamable changes for IDs, driver, documentation and kernel configuration, with a hardware report and explicit limitations.
