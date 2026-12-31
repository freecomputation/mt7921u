/* SPDX-License-Identifier: BSD-2-Clause */
/* Appended to a disposable test kernel only. No USB device or radio. */
static unsigned vm_tunes, vm_requests, vm_cancels;

static int
vm_ctrl(void *arg, uint8_t type, uint8_t req, uint16_t hi, uint16_t lo,
    void *data, int len)
{
	if (len != 4)
		return EINVAL;
	if (type & 0x80)
		memset(data, 0, len);
	return 0;
}

static int
vm_cmd(void *arg, unsigned cmd, const void *data, size_t len, int wait)
{
	if (cmd == MT_EXT(8))
		vm_tunes++;
	if (cmd == (MT_CE | 3))
		vm_requests++;
	if (cmd == (MT_CE | 0x1b))
		vm_cancels++;
	return 0;
}

void mt_vm_test(void);
void
mt_vm_test(void)
{
	static struct mt_softc test;
	struct ifnet *ifp = &test.ec.ec_if;
	struct ieee80211com *ic = &test.ic;
	struct ieee80211_node *ni;
	struct ifreq req;
	/* RXD + group 3 + beacon with SSID, basic rates and DS channel. */
	uint8_t record[32+36+6+6+3] = {0};
	uint8_t event[48] = {0};
	uint8_t *f = record+32;
	unsigned ch;
	int s;

	printf("MTVM start\n");
	test.bus.ctrl = vm_ctrl;
	test.bus.msg = vm_cmd;
	test.bus.streams = 2;
	test.bus.mac[0] = 2;
	test.bus.mac[5] = 1;
	mt_register(&test, "mt7921u0");
	memset(&req, 0, sizeof(req));
	req.ifr_flags = ifp->if_flags | IFF_UP;
	IFNET_LOCK(ifp);
	if (mt_ioctl(ifp, SIOCSIFFLAGS, &req))
		panic("MTVM up");
	IFNET_UNLOCK(ifp);
	if (!test.pending || mt_radio(&test.bus, 1))
		panic("MTVM radio");
	test.running = 1;
	if (mt_transition(&test) || !test.pending || mt_transition(&test) ||
	    !test.scanning || ic->ic_ifp != ifp)
		panic("MTVM scan");
	ch = ieee80211_chan2ieee(ic, ic->ic_curchan);
	printf("MTVM scanning channel %u\n", ch);
	if (vm_tunes != 1 || vm_requests != 1 || !test.scan_wait)
		panic("MTVM missing firmware request");
	put32(event, (7U << 27) | sizeof(event));
	event[28] = 0x0d;
	event[36] = test.scan_wait + 1;
	put32(event+44, 2);
	mt_receive(&test, event, sizeof(event));
	if (!test.scan_wait || test.scan_done)
		panic("MTVM stale completion");
	event[36] = test.scan_wait;
	mt_receive(&test, event, sizeof(event));
	mt_receive(&test, event, sizeof(event));
	if (test.scan_wait || test.scan_done != 1 || test.fw_beacons != 2)
		panic("MTVM duplicate completion");
	mt_state(ic, IEEE80211_S_SCAN, -1);
	if (mt_transition(&test) || vm_tunes != 1 || vm_requests != 2 ||
	    vm_cancels || test.scan_wait != 2)
		panic("MTVM same-channel retune");
	if (mt_scan_cancel(&test) || test.scan_wait || vm_cancels != 1)
		panic("MTVM scan cancel");
	put32(record, (2U << 27) | sizeof(record));
	put32(record+4, 0x2000);
	record[28] = 120;
	f[0] = 0x80;
	memset(f+4, 0xff, 6);
	f[10] = f[16] = 2;
	f[15] = f[21] = 3;
	f[22] = 16;
	f[32] = 100;
	f[34] = 1;
	f[37] = 4;
	memcpy(f+38, "mtvm", 4);
	f[42] = 1;
	f[43] = 4;
	f[44] = 0x82;
	f[45] = 0x84;
	f[46] = 0x8b;
	f[47] = 0x96;
	f[48] = 3;
	f[49] = 1;
	f[50] = ch;
	record[7] = 8; /* FCS error must not reach net80211. */
	mt_receive(&test, record, sizeof(record));
	if (test.queued || test.rx_desc_bad != 1 || test.rx_crc != 1)
		panic("MTVM accepted corrupt beacon");
	record[7] = 0;
	mt_receive(&test, record, sizeof(record));
	if (!mt_input(&test, 0) || test.rx_beacons != 1)
		panic("MTVM input");
	s = splnet();
	ni = ieee80211_find_node(&ic->ic_scan, f+10);
	if (!ni || ni->ni_esslen != 4 || memcmp(ni->ni_essid, "mtvm", 4) ||
	    ni->ni_chan != ic->ic_curchan)
		panic("MTVM scan cache");
	ieee80211_free_node(ni);
	splx(s);
	printf("MTVM PASS: synthetic beacon in NetBSD scan cache\n");
}
