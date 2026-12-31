# First A8000 test on NetBSD 11.1 amd64

Use a local console. Save your work first. An experimental kernel can hang or panic. Keep the bootable stock kernel, boot menu, modules and recovery media available. **Never replace /netbsd.** The steps below assume the usual x86 boot loader with the kernel on the root filesystem. If you use a different boot layout, use your existing method for selecting a separate test kernel.

The station kernel uses a **US-only test profile**. Use a 2.4 GHz test AP set to 20 MHz on channel 1, 6 or 11 with legacy 802.11b/g rates enabled, including 1 Mb/s. Choose WPA2-Personal with AES/CCMP. Avoid WPA3-only, mandatory protected management frames and band steering for this test. Do not change your main network's security settings.

## Reading scan diagnostics

With debug enabled, `dmesg | grep rxdiag | tail -4` summarizes receive records about every three seconds on any scan channel. Counts are cumulative. No SSIDs, addresses or frame contents are logged in these counters.

- `usb` counts invalid transfer lengths. `other` counts non-frame records outside the firmware event path.
- `done` counts matching firmware scan completions and `timeout` counts requests that exceeded one second. `fwbeacon` sums the beacon counts from matching firmware events. `action` counts frames with an action header.
- `crc`, `security`, `translated`, `format` and `layout` split descriptor failures by checksum, security flags, hardware translation, length/aggregation errors and short or inconsistent layouts. `large` counts frames beyond the receive buffer limit.
- `input` counts frames handed to net80211. `beacon` and `probe` identify beacon and probe response headers at that point. A frame can still be rejected by net80211.
- The older `rx` count is taken before buffer allocation. `tx` reports successful USB submissions to the adapter and cannot confirm over-the-air delivery.

## 1. Prepare the offline kit

First check `uname -srm`. The expected output is `NetBSD 11.1 amd64`. On a connected machine download the test artifact from the [kernel builds](https://github.com/freecomputation/mt7921u/actions/workflows/kernel.yml). Use the **mt7921u-11.1-amd64-test-kit** artifact from a successful run that passed the QEMU queued EAPOL delivery check. Avoid builds 1–5. GitHub may require sign-in. Extract it before transferring it by USB if your NetBSD computer has no unzip tool. Bring a copy of this guide with you.

If the artifact has expired, use the [native build instructions](README.md#build-from-source). Both methods produce a directory with two kernels, SHA256, firmware/ and tools/.

From that directory, check both kernel files before copying them. Use a root shell for the installation and network commands.

```sh
(
    set -eu
    for k in netbsd.mt7921u-probe netbsd.mt7921u; do
        expected=$(awk -v k="$k" '$2 == k { print $1 }' SHA256)
        test -n "$expected"
        test "$(cksum -q -a SHA256 "$k")" = "$expected"
        test ! -e "/$k"
    done
    sh tools/install-firmware.sh --check
    install -m 555 netbsd.mt7921u-probe /netbsd.mt7921u-probe
    install -m 555 netbsd.mt7921u /netbsd.mt7921u
    echo "Both alternate kernels staged"
)
```

Stop if the final message is missing. Existing test files are deliberately left alone. Check the adapter on the stock kernel by comparing `usbdevs -dv` before and after insertion. The intended USB ID is **0846:9060**. An entry for 0bda:b812 belongs to a different device. Unplug the adapter.

## 2. Probe first

Reboot and select the boot prompt. Enter this once at the boot loader.

```text
boot netbsd.mt7921u-probe
```

After login, insert only the A8000 directly into a USB port. Run the following commands.

```sh
usbdevs -dv
dmesg | grep mt7921u
```

Look for a list of eight bulk endpoints, a chip ID ending in 7961, a revision, and **read-only probe passed**. There should be no network interface yet. Unplug and reconnect once. Stop here if the ID differs, the system hangs, or the probe never passes. Save the first error.

## 3. Start the station kernel

Unplug the A8000. Return to the extracted kit directory and run `sh tools/install-firmware.sh` as root. This installs the two checked binary files and their notice. Reboot to the loader and enter the following command once.

```text
boot netbsd.mt7921u
```

After login, insert the adapter. Allow the firmware several seconds to load. Check for **firmware ready** before bringing up the interface.

```sh
dmesg | grep mt7921u
ifconfig mt7921u0
ifconfig mt7921u0 debug up
sleep 8
wlanctl mt7921u0
dmesg | grep mt7921u | tail -30
```

Use the actual unit number if it differs. If the test AP never appears, capture those diagnostics before trying credentials. A scan result proves reception only.

## 4. Associate and check traffic

Use one supplicant per interface. If one already manages this device, inspect its status instead of starting another. Otherwise, create a new root-only file with a local editor, for example `/root/mt7921u-test.conf`, with mode 600. Replace the two example values locally. Do not paste credentials into a terminal command, log or issue.

```ini
ctrl_interface=/var/run/wpa_supplicant
network={
    ssid="YOUR_TEST_SSID"
    key_mgmt=WPA-PSK
    proto=RSN
    pairwise=CCMP
    group=CCMP
    psk="YOUR_TEST_PASSPHRASE"
}
```

Run in the foreground so you can see authentication progress and stop with Ctrl-C.

```sh
wpa_supplicant -Dbsd -i mt7921u0 -c /root/mt7921u-test.conf
```

After the connected event, use another console. If dhcpcd already manages this interface, skip starting it again.

```sh
wpa_cli -i mt7921u0 status
dhcpcd -4 mt7921u0
ifconfig mt7921u0
route -n get default
netstat -in
```

Require COMPLETED, an IPv4 lease and a route through mt7921u0. Ping the router's actual LAN address. Test a DNS lookup, then copy a file to and from a LAN host and compare SHA-256 digests. Verify another interface is not carrying the test traffic. Do not evaluate speed against the AXE3000 label. The initial TX rate is deliberately fixed at 1 Mb/s.

### Check link stability

Keep the supplicant running and enable debug when bringing the interface up. On a second console, after verifying the route uses mt7921u0, check the local gateway over five minutes. Replace GATEWAY with the address on the gateway line.

```sh
route -n get 1.1.1.1
ping -q -c 300 GATEWAY
route -n get 1.1.1.1
dmesg | grep 'mt7921u0: linkdiag' | tail -30
```

If the gateway does not answer ICMP, use a reachable test host. Record loss and each supplicant disconnect even if connectivity returns. Repeat after five minutes of idle time. A short run cannot establish long-term stability.

- `firmware beacon miss, probing AP` starts a check. `AP responded` means net80211 saw evidence of the link during the check.
- `AP silent after probe` means the check timed out. At the default threshold, look for a transition to scan (state 1).
- `RUN ->` records a state request with cumulative received deauthentication and disassociation counts. A request alone does not identify the cause. `ioctl ... reset` indicates that a configuration request triggered reinitialization.
- If the connection drops, save the nearby diagnostic lines and the supplicant reason code with identifying information removed. Do not share your Wi-Fi configuration or a raw core dump.

## 5. Stop and recover

Stop the test supplicant with Ctrl-C, run `ifconfig mt7921u0 -debug down` and unplug the device. Reboot normally to use your unchanged original kernel. If a test kernel hangs, restart without the adapter and select the stock kernel. A failure that says to reconnect requires unplugging the adapter. Avoid suspend during the first test.

When sharing results, include the revision from REVISION if present, USB speed, first failing step and relevant driver messages. From a source checkout, `sh tools/diagnose.sh` collects a small report. Review it before sharing. Remove serial numbers, MACs, SSIDs and any personal information. Never include the supplicant file.

| Last result | What to capture |
|---|---|
| No match | New USB device and driver lines, tested port |
| Probe only | Endpoint list, chip, revision, first USB error |
| Firmware failed | Stage, command, sequence number, event and stall counts |
| No scan results | Two pairs of rxdiag lines, AP channel and legacy-rate setting |
| Authentication stalls | State sequence, TX/RX counts, redacted supplicant event and AP security mode |
| DHCP fails | Whether WPA completed, interface counters and routing interface |

Only after basic traffic passes, repeat down/up, unplug/replug, warm boot and AP restart tests. The acceptance targets are in [PLAN.md](PLAN.md).
