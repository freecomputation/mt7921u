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

/* Observe actual softint delivery after decapsulation. This hook is
 * installed on the synthetic interface only. No real EAPOL credentials. */
static volatile unsigned vm_delivered;
static void
vm_input(struct ifnet *ifp, struct mbuf *m)
{
	uint8_t frame[18];

	if (m->m_pkthdr.len != sizeof(frame))
		panic("MTVM decapsulated length");
	m_copydata(m, 0, sizeof(frame), frame);
	if (memcmp(frame, ((struct mt_softc *)ifp->if_softc)->bus.mac, 6) ||
	    memcmp(frame+12, "\x88\x8e\x02\x01\x00\x00", 6))
		panic("MTVM decapsulated EAPOL");
	m_freem(m);
	vm_delivered++;
}

static void
vm_tx(struct mt_softc *sc)
{
	struct mbuf *m, *tail;
	struct ieee80211_node *ni;
	uint8_t data[18] = {0};
	uint8_t out[36];
	int s;

	memcpy(data, sc->ic.ic_bss->ni_bssid, 6);
	memcpy(data+6, sc->bus.mac, 6);
	memcpy(data+12, "\x88\x8e\x02\x01\x00\x00", 6);
	MGETHDR(m, M_DONTWAIT, MT_DATA);
	MGET(tail, M_DONTWAIT, MT_DATA);
	if (!m || !tail)
		panic("MTVM tx mbufs");
	m->m_next = tail;
	m->m_pkthdr.len = sizeof(data);
	m->m_len = 5;
	tail->m_len = sizeof(data)-5;
	memcpy(mtod(m, void *), data, 5);
	memcpy(mtod(tail, void *), data+5, sizeof(data)-5);
	s = splnet();
	m = mt_encap(sc, m, &ni);
	if (!m || !ni || m->m_pkthdr.len != sizeof(out))
		panic("MTVM split header");
	m_copydata(m, 0, sizeof(out), out);
	if (out[0] != 8 || out[1] != IEEE80211_FC1_DIR_TODS ||
	    memcmp(out+4, data, 6) || memcmp(out+10, data+6, 6) ||
	    memcmp(out+30, data+12, 6))
		panic("MTVM tx EAPOL frame");
	ieee80211_free_node(ni);
	m_freem(m);
	splx(s);
}

/* Consume the real management queue without a USB radio. */
static void
vm_probe(struct mt_softc *sc)
{
	struct ieee80211com *ic = &sc->ic;
	struct ieee80211_node *ni;
	struct mbuf *m;
	uint8_t h[30];
	int s = splnet();

	IF_DEQUEUE(&ic->ic_mgtq, m);
	if (!m || m->m_pkthdr.len < (int)sizeof(h) || !IF_IS_EMPTY(&ic->ic_mgtq))
		panic("MTVM probe queue");
	ni = M_GETCTX(m, struct ieee80211_node *);
	M_CLEARCTX(m);
	m_copydata(m, 0, sizeof(h), h);
	if (ni != ic->ic_bss || h[0] != IEEE80211_FC0_SUBTYPE_PROBE_REQ ||
	    memcmp(h+4, ni->ni_bssid, 6) || memcmp(h+10, sc->bus.mac, 6) ||
	    memcmp(h+16, ni->ni_bssid, 6) || h[24] || h[25] != 4 ||
	    memcmp(h+26, "mtvm", 4))
		panic("MTVM directed probe");
	m_freem(m);
	ieee80211_free_node(ni);
	splx(s);
}

static void
vm_loss(struct mt_softc *sc, unsigned now, int unified)
{
	uint8_t e[40] = {0};
	put32(e, (7U << 27) | sizeof(e));
	e[28] = unified ? 0x0c : 0x13;
	e[30] = unified ? 4 : 0;
	mt_receive(sc, e, sizeof(e));
	mt_check_link(sc, now);
}

static void
vm_recover(struct mt_softc *sc, uint8_t *record, size_t len)
{
	struct ieee80211com *ic = &sc->ic;
	uint8_t *f = record+32;
	unsigned i, now = 10;
	uint8_t event[40] = {0};

	put32(event, (7U << 27) | sizeof(event));
	event[28] = 0x13;
	mt_receive(sc, event, 36);
	event[36] = 1;
	mt_receive(sc, event, sizeof(event));
	if (sc->beacon_loss)
		panic("MTVM short or foreign loss event");
	for (i = 0; i < 256; i++, now += 3*hz) {
		vm_loss(sc, now, i & 1);
		vm_loss(sc, now+1, 0);
		vm_probe(sc);
		if (!sc->checking || sc->pending || ic->ic_bmiss_count != 1)
			panic("MTVM premature rescan");
		f[0] = (i & 1) ? 0x50 : 0x80;
		put16(f+22, (i+3)<<4);
		if (i & 1)
			memcpy(f+4, sc->bus.mac, 6);
		else
			memset(f+4, 0xff, 6);
		mt_receive(sc, record, len);
		if (!mt_input(sc, 0))
			panic("MTVM missing response");
		mt_check_link(sc, now+2*hz);
		if (sc->checking || sc->pending || ic->ic_bmiss_count)
			panic("MTVM dropped responsive AP round %u", i);
	}
	printf("MTVM 256 beacon/probe recoveries passed\n");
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
	unsigned ch, i;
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
	/* RX lookup uses the scan table even in station mode. Join
	 * the exact held node, just as net80211 does on hardware.
	 * sta_join consumes our reference and queues authentication. */
	ic->ic_flags &= ~(IEEE80211_F_SCAN | IEEE80211_F_ASCAN);
	if (!ieee80211_sta_join(ic, ni) || ic->ic_bss != ni ||
	    !test.pending || test.target != IEEE80211_S_AUTH)
		panic("MTVM join");
	splx(s);
	printf("MTVM beacon in NetBSD scan cache\n");

	/* Model the post-association, pre-authorization receive path.
	 * A FromDS frame with LLC/SNAP and a synthetic EAPOL-Start must
	 * reach the Ethernet input callback via if_percpuq_softint. */
	if (!ifp->if_percpuq)
		panic("MTVM no data receive queue");
	ifp->_if_input = vm_input;
	/* No AP exists to answer auth/assoc. Model their successful
	 * completion on the selected node, then exercise RUN setup. */
	ic->ic_state = IEEE80211_S_ASSOC;
	ic->ic_bss->ni_associd = 0xc001;
	mt_state(ic, IEEE80211_S_RUN, IEEE80211_FC0_SUBTYPE_ASSOC_RESP);
	if (mt_transition(&test) || !test.linked || test.pending ||
	    ic->ic_state != IEEE80211_S_RUN)
		panic("MTVM association setup");
	vm_recover(&test, record, sizeof(record));
	vm_loss(&test, 10, 0);
	vm_probe(&test);
	memset(f, 0, 36);
	put32(record, (2U << 27) | (32+36));
	f[0] = 0x08;
	f[1] = IEEE80211_FC1_DIR_FROMDS;
	memcpy(f+4, test.bus.mac, 6);
	memcpy(f+10, ic->ic_bss->ni_bssid, 6);
	memcpy(f+16, f+10, 6);
	put16(f+22, 300 << 4);
	memcpy(f+24, "\xaa\xaa\x03\x00\x00\x00\x88\x8e\x02\x01\x00\x00", 12);
	mt_receive(&test, record, 32+36);
	if (!mt_input(&test, 0))
		panic("MTVM EAPOL input");
	for (i = 0; !vm_delivered && i < 100; i++)
		(void)tsleep(&test, PWAIT, "mtvmrx", MAX(1, hz/50));
	if (vm_delivered != 1)
		panic("MTVM EAPOL delivery");
	mt_check_link(&test, 10+2*hz);
	if (test.pending || test.checking || ic->ic_bmiss_count)
		panic("MTVM ignored accepted data");
	vm_tx(&test);
	/* Across tick wrap, unrelated traffic must not save a lost AP.
	 * A burst of duplicate events must not postpone the deadline. */
	vm_loss(&test, 0U-hz, 1);
	vm_probe(&test);
	f[15] ^= 1;
	mt_receive(&test, record, 32+36);
	if (!mt_input(&test, 0))
		panic("MTVM wrong AP input");
	for (i = 0; i < 1024; i++)
		vm_loss(&test, hz-1, i & 1);
	if (test.pending || !test.checking || !IF_IS_EMPTY(&ic->ic_mgtq))
		panic("MTVM duplicate burst");
	mt_check_link(&test, hz);
	if (!test.pending || test.target != IEEE80211_S_SCAN || test.checking)
		panic("MTVM silent AP recovery");
	vm_loss(&test, hz+1, 0);
	if (test.beacon_loss || test.checking || mt_transition(&test) ||
	    ic->ic_state != IEEE80211_S_SCAN)
		panic("MTVM rescan");
	printf("MTVM link recovery passed\n");
	printf("MTVM PASS: beacon, queued EAPOL and split TX header\n");
}
