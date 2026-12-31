/* SPDX-License-Identifier: BSD-2-Clause */
/* NETGEAR A8000, MediaTek MT7921AU USB WLAN. */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/device.h>
#include <sys/kernel.h>
#include <sys/socket.h>
#include <sys/mbuf.h>
#include <sys/callout.h>
#include <sys/kthread.h>
#include <sys/proc.h>
#include <sys/bus.h>
#include <net/if.h>
#include <net/if_ether.h>
#include <net/if_media.h>
#include <net80211/ieee80211_var.h>
#include <dev/firmload.h>
#include <dev/usb/usb.h>
#include <dev/usb/usbdi.h>
#include <dev/usb/usbdi_util.h>
#include <sys/sockio.h>
#include <sys/pmf.h>
#include <net/bpf.h>
#include <sys/kmem.h>
#include "mt7921u_sta.h"

#define MT_RXMAX 16384
#define MT_RXQ 32
#define MT_US 2

struct mt_softc {
	device_t dev;
	struct usbd_device *usb;
	struct usbd_interface *iface;
	struct mt_ep ep;
	struct mt_bus bus;
	struct usbd_pipe *pipe[4];
	struct usbd_xfer *xfer[4];
	lwp_t *thread;
	/* ether_ifattach and multicast ioctls require the full ethercom. */
	struct ethercom ec;
	struct ieee80211com ic;
	int (*newstate)(struct ieee80211com *, enum ieee80211_state, int);
	kmutex_t media_lock;
	struct mbuf *rxhead, *rxtail;
	unsigned queued, seq, waiting, generation;
	unsigned scan_start, scan_channel, last_diag;
	unsigned scan_seq, scan_wait, scan_done, scan_timeout, fw_beacons;
	unsigned rx_crc, rx_sec, rx_trans, rx_format, rx_short, rx_action;
	unsigned rx_usb_bad, rx_other, rx_desc_bad, rx_large, rx_input;
	unsigned rx_beacons, rx_probes;
	unsigned rx_events, rx_frames, tx_frames, rx_bad, stalls;
	int beacon_loss, checking, pmf;
	unsigned check_start, check_data;
	int response, dying, registered, running, fatal;
	int pending, arg, scanning, linked;
	enum ieee80211_state target;
	uint8_t peer[6];
};

CTASSERT(__builtin_offsetof(struct mt_softc, ic) >=
    __builtin_offsetof(struct mt_softc, ec.ec_if) + sizeof(struct ethercom));

static int mt_match(device_t, cfdata_t, void *);
static void mt_attach(device_t, device_t, void *);
static int mt_detach(device_t, int);
static int mt_activate(device_t, enum devact);
static void mt_worker(void *);
static void mt_mount(device_t);
static void mt_start(struct ifnet *);
static void mt_stop(struct ifnet *, int);
static int mt_msg(void *, unsigned, const void *, size_t, int);
static void mt_rxeof(struct usbd_xfer *, void *, usbd_status);

CFATTACH_DECL_NEW(mt7921u, sizeof(struct mt_softc), mt_match, mt_attach,
    mt_detach, mt_activate);

static int
mt_layout(struct usbd_interface *iface, struct mt_ep *ep)
{
	usb_interface_descriptor_t *id = usbd_get_interface_descriptor(iface);
	usb_endpoint_descriptor_t *ed;
	unsigned i;

	if (id == NULL)
		return ENXIO;
	for (i = 0; i < id->bNumEndpoints; i++) {
		ed = usbd_interface2endpoint_descriptor(iface, i);
		if (!ed)
			return EINVAL;
		if (UE_GET_XFERTYPE(ed->bmAttributes) != UE_BULK)
			continue;
		TRY(mt_ep_add(ep, ed->bEndpointAddress,
		    UE_GET_SIZE(UGETW(ed->wMaxPacketSize))));
	}
	return ep->nin == 2 && ep->nout == 6 ? 0 : ENXIO;
}

static int
mt_match(device_t parent, cfdata_t cf, void *aux)
{
	struct usbif_attach_arg *ua = aux;
	struct mt_ep ep = {0};

	if (!mt_match_id(ua->uiaa_vendor, ua->uiaa_product, ua->uiaa_class,
	    ua->uiaa_subclass, ua->uiaa_proto) ||
	    mt_layout(ua->uiaa_iface, &ep))
		return UMATCH_NONE;
	return UMATCH_VENDOR_PRODUCT_CONF_IFACE;
}

static int
mt_control(void *cookie, uint8_t type, uint8_t code, uint16_t value,
    uint16_t index, void *data, int len)
{
	struct mt_softc *sc = cookie;
	usb_device_request_t req;
	usbd_status status;
	int actual = 0;

	if (sc->dying)
		return ENXIO;
	req.bmRequestType = type;
	req.bRequest = code;
	USETW(req.wValue, value);
	USETW(req.wIndex, index);
	USETW(req.wLength, len);
	status = usbd_do_request_flags(sc->usb, &req, data, 0, &actual, 1000);
	if (status || actual != len) {
		aprint_error_dev(sc->dev, "request %02x at %04x%04x: %s, %d/%d\n",
		    code, value, index, usbd_errstr(status), actual, len);
		return EIO;
	}
	return 0;
}

static void
mt_delay(unsigned ms)
{
	(void)kpause("mtwait", false, MAX(1, mstohz(ms)), NULL);
}

static void
mt_attach(device_t parent, device_t self, void *aux)
{
	struct mt_softc *sc = device_private(self);
	struct usbif_attach_arg *ua = aux;
	unsigned i;
	uint32_t chip = 0, rev = 0;
	int error;

	sc->dev = self;
	sc->usb = ua->uiaa_device;
	sc->iface = ua->uiaa_iface;
	sc->bus.cookie = sc;
	sc->bus.ctrl = mt_control;
	sc->bus.msg = mt_msg;
	sc->bus.wait_ms = mt_delay;
	aprint_naive("\n");
	aprint_normal(": NETGEAR A8000 (0846:9060), interface %d\n",
	    ua->uiaa_ifaceno);
	if (mt_layout(sc->iface, &sc->ep))
		return;
	aprint_normal_dev(self, "bulk endpoints");
	for (i = 0; i < 8; i++)
		aprint_normal(" %02x", sc->ep.addr[i]);
	aprint_normal("\n");
	error = mt_identify(&sc->bus, &chip, &rev);
	aprint_normal_dev(self, "chip 0x%08x revision 0x%08x\n", chip, rev);
	if (error) {
		aprint_error_dev(self, "identity check failed (%d)\n", error);
		return;
	}
	sc->pmf = pmf_device_register(self, NULL, NULL);
	if (device_cfdata(self)->cf_flags != MT_US) {
		aprint_normal_dev(self, "read-only probe passed\n");
		return;
	}
	config_mountroot(self, mt_mount);
}

static void
mt_mount(device_t self)
{
	struct mt_softc *sc = device_private(self);
	if (!sc->dying && kthread_create(PRI_NONE, KTHREAD_MUSTJOIN | KTHREAD_TS,
	    NULL, mt_worker, sc, &sc->thread, "%s", device_xname(self)))
		aprint_error_dev(self, "worker creation failed\n");
}

static int
mt_load(const char *name, size_t len, uint8_t **data)
{
	firmware_handle_t fh;
	int err;
	TRY(firmware_open("mt7921u", name, &fh));
	if (firmware_get_size(fh) != (off_t)len)
		err = EINVAL;
	else if ((*data = firmware_malloc(len)) == NULL)
		err = ENOMEM;
	else
		err = firmware_read(fh, 0, *data, len);
	firmware_close(fh);
	return err;
}

static int
mt_submit(struct mt_softc *sc, struct usbd_xfer *x)
{
	usbd_status status;
	if (sc->dying || sc->fatal)
		return ENXIO;
	usbd_setup_xfer(x, sc, usbd_get_buffer(x), MT_RXMAX,
	    USBD_SHORT_XFER_OK, 0, mt_rxeof);
	status = usbd_transfer(x);
	return status == USBD_IN_PROGRESS || status == USBD_NORMAL_COMPLETION ?
	    0 : EIO;
}

static int
mt_open(struct mt_softc *sc)
{
	unsigned i;
	sc->bus.stage = "USB pipes";
	for (i = 0; i < 4; i++) {
		if (sc->dying || usbd_open_pipe(sc->iface, sc->ep.addr[i],
		    USBD_EXCLUSIVE_USE, &sc->pipe[i]))
			return EIO;
		TRY(usbd_create_xfer(sc->pipe[i], i < 2 ? MT_RXMAX : MT_BUF,
		    0, 0, &sc->xfer[i]));
	}
	TRY(mt_submit(sc, sc->xfer[0]));
	return mt_submit(sc, sc->xfer[1]);
}

static void
mt_close(struct mt_softc *sc)
{
	int i;
	for (i = 3; i >= 0; i--) {
		if (sc->pipe[i])
			usbd_abort_pipe(sc->pipe[i]);
		if (sc->xfer[i]) {
			usbd_destroy_xfer(sc->xfer[i]);
			sc->xfer[i] = NULL;
		}
		if (sc->pipe[i]) {
			usbd_close_pipe(sc->pipe[i]);
			sc->pipe[i] = NULL;
		}
	}
}

static int
mt_firmware(struct mt_softc *sc)
{
	struct mt_region r[5];
	uint8_t *patch = NULL, *ram = NULL;
	int err;
	sc->bus.stage = MT_PATCH;
	err = mt_load(MT_PATCH, MT_PATCH_LEN, &patch);
	if (!err) {
		sc->bus.stage = MT_RAM;
		err = mt_load(MT_RAM, MT_RAM_LEN, &ram);
	}
	if (!err) {
		sc->bus.stage = "firmware validation";
		err = mt_images(patch, MT_PATCH_LEN, ram, MT_RAM_LEN, r);
	}
	if (!err)
		err = mt_power(&sc->bus);
	if (!err)
		err = mt_open(sc);
	if (!err)
		err = mt_boot(&sc->bus, r);
	if (patch)
		firmware_free(patch, MT_PATCH_LEN);
	if (ram)
		firmware_free(ram, MT_RAM_LEN);
	return err;
}

/* The worker owns both OUT transfers. RX callbacks never wait on it. */
static int
mt_out(struct mt_softc *sc, struct usbd_xfer *x, size_t n)
{
	usbd_status status;
	uint32_t len;
	if (!n || sc->dying || sc->fatal)
		return EIO;
	usbd_setup_xfer(x, sc, usbd_get_buffer(x), n, 0, 1500, NULL);
	status = usbd_sync_transfer(x);
	usbd_get_xfer_status(x, NULL, NULL, &len, NULL);
	if (status || len != n) {
		aprint_error_dev(sc->dev, "bulk OUT %s (%u/%zu)\n",
		    usbd_errstr(status), len, n);
		return EIO;
	}
	return 0;
}

static int
mt_msg(void *cookie, unsigned cmd, const void *data, size_t len, int wait)
{
	struct mt_softc *sc = cookie;
	struct usbd_xfer *x = sc->xfer[cmd == MT_SCATTER ? 3 : 2];
	unsigned start;
	int err, s;
	size_t n;

	sc->seq = sc->seq % 15 + 1;
	n = mt_command(usbd_get_buffer(x), cmd, sc->seq, data, len);
	s = splusb();
	sc->response = EINPROGRESS;
	sc->waiting = wait ? cmd : 0;
	splx(s);
	err = mt_out(sc, x, n);
	start = getticks();
	s = splusb();
	while (!err && wait && sc->response == EINPROGRESS &&
	    !sc->dying && !sc->fatal) {
		if ((unsigned)getticks() - start >= (unsigned)hz*3) {
			err = ETIMEDOUT;
			break;
		}
		(void)tsleep(&sc->response, PWAIT, "mtmcu", MAX(1,hz/10));
	}
	if (!err && wait)
		err = sc->response == EINPROGRESS ? ENXIO : sc->response;
	sc->waiting = 0;
	splx(s);
	if (err && !sc->dying)
		aprint_error_dev(sc->dev, "MCU command %#x seq %u failed (%d)\n",
		    cmd, sc->seq, err);
	return err;
}

static void
mt_receive(struct mt_softc *sc, const uint8_t *p, size_t n)
{
	struct mbuf *m;
	size_t off;
	uint8_t rssi;
	int result;

	if (mt_type(p) == 7) {
		sc->rx_events++;
		/* SCAN_DONE uses a separate seven-bit sequence in the payload. */
		if (n >= 36 && p[28] == 0x0d) {
			if (n >= 48 && sc->scan_wait && p[36] == sc->scan_wait) {
				sc->fw_beacons += mt32(p+44);
				sc->scan_done++;
				sc->scan_wait = 0;
				wakeup(sc);
			}
			return;
		}
		if (n >= 36 && (p[28] == 0x13 ||
		    ((p[30] & 4) && p[28] == 0x0c))) {
			/* Only BSS 0 exists. Never carry a scan or join event
			 * into a later association. Both event headers start
			 * with a BSS index and have at least four bytes. */
			if (n >= 40 && p[36] == 0 && !sc->pending &&
			    sc->ic.ic_state == IEEE80211_S_RUN) {
				sc->beacon_loss = 1;
				wakeup(sc);
			}
			return;
		}
		if (n >= 36 && (p[28] == 0xf0 ||
		    ((p[30] & 4) && p[28] == 0x0a))) {
			sc->fatal = EIO;
			wakeup(sc);
			wakeup(&sc->response);
			return;
		}
		if (!sc->waiting)
			return;
		result = mt_reply(p, n, sc->waiting, sc->seq);
		if (result == EAGAIN)
			return;
		if (!result) {
			sc->bus.status = p[32];
			if (sc->waiting == MT_CAP)
				result = mt_caps(p+36, n-36, sc->bus.mac,
				    &sc->bus.streams);
		}
		sc->waiting = 0;
		sc->response = result;
		wakeup(&sc->response);
		return;
	}
	if (!sc->running || sc->queued >= MT_RXQ)
		return;
	if (mt_type(p) != 2 && mt_type(p) != 8) {
		sc->rx_other++;
		return;
	}
	off = mt_rxoff(p, n, &rssi);
	if (!off || n-off > MCLBYTES-4) {
		if (!off) {
			sc->rx_desc_bad++;
			if (n < 24)
				sc->rx_short++;
			else if (mt32(p+4) & 0x08000000)
				sc->rx_crc++;
			else if (mt32(p+4) & 0x06000000)
				sc->rx_sec++;
			else if (mt32(p+8) & 0x2000)
				sc->rx_trans++;
			else if (mt32(p+8) & 0x03800000)
				sc->rx_format++;
			else
				sc->rx_short++;
		} else
			sc->rx_large++;
		sc->rx_bad++;
		return;
	}
	sc->rx_frames++;
	MGETHDR(m, M_DONTWAIT, MT_DATA);
	if (!m)
		return;
	MCLGET(m, M_DONTWAIT);
	if (!(m->m_flags & M_EXT)) {
		m_freem(m);
		return;
	}
	/* Store signal in four bytes of private headroom until dequeue. */
	*mtod(m, uint8_t *) = rssi;
	m->m_data += 4;
	m->m_pkthdr.len = m->m_len = n-off;
	memcpy(mtod(m, void *), p+off, n-off);
	m_set_rcvif(m, &sc->ec.ec_if);
	m->m_nextpkt = NULL;
	if (sc->rxtail)
		sc->rxtail->m_nextpkt = m;
	else
		sc->rxhead = m;
	sc->rxtail = m;
	sc->queued++;
	wakeup(sc);
}

static void
mt_rxeof(struct usbd_xfer *x, void *arg, usbd_status status)
{
	struct mt_softc *sc = arg;
	uint32_t n;
	uint8_t *p = usbd_get_buffer(x);
	if (sc->dying || sc->fatal || status == USBD_CANCELLED)
		return;
	if (status == USBD_NORMAL_COMPLETION) {
		usbd_get_xfer_status(x, NULL, NULL, &n, NULL);
		if (n >= 4 && n <= MT_RXMAX && mt16(p) >= 4 && mt16(p) <= n)
			mt_receive(sc, p, mt16(p));
		else {
			sc->rx_usb_bad++;
			sc->rx_bad++;
		}
	} else if (status == USBD_STALLED && ++sc->stalls <= 3)
		usbd_clear_endpoint_stall_async(sc->pipe[x == sc->xfer[0] ? 0 : 1]);
	else
		sc->fatal = EIO;
	if (sc->fatal || mt_submit(sc, x)) {
		sc->fatal = EIO;
		wakeup(sc);
		wakeup(&sc->response);
	}
}

static void
mt_start(struct ifnet *ifp)
{
	wakeup(ifp->if_softc);
}

static void
mt_watchdog(struct ifnet *ifp)
{
	struct mt_softc *sc = ifp->if_softc;
	ifp->if_timer = 0;
	if (!sc->dying && (ifp->if_flags & IFF_RUNNING))
		ieee80211_watchdog(&sc->ic);
}

static int
mt_state(struct ieee80211com *ic, enum ieee80211_state state, int arg)
{
	struct mt_softc *sc = ic->ic_ifp->if_softc;
	if (ic->ic_state == IEEE80211_S_RUN &&
	    (ic->ic_ifp->if_flags & IFF_DEBUG))
		if_printf(ic->ic_ifp, "linkdiag RUN -> %d arg %d deauth %u disassoc %u\n",
		    (int)state, arg, ic->ic_stats.is_rx_deauth,
		    ic->ic_stats.is_rx_disassoc);
	sc->checking = sc->beacon_loss = ic->ic_bmiss_count = 0;
	sc->generation++;
	sc->scanning = 0;
	sc->target = state;
	sc->arg = arg;
	sc->pending = 1;
	wakeup(sc);
	return 0;
}

static void
mt_stop(struct ifnet *ifp, int disable)
{
	struct mt_softc *sc = ifp->if_softc;
	ifp->if_flags &= ~(IFF_RUNNING | IFF_OACTIVE);
	ifp->if_timer = 0;
	sc->generation++;
	sc->pending = sc->scanning = 0;
	sc->checking = sc->beacon_loss = sc->ic.ic_bmiss_count = 0;
	if (sc->ic.ic_state != IEEE80211_S_INIT)
		(void)sc->newstate(&sc->ic, IEEE80211_S_INIT, -1);
	wakeup(sc);
}

static int
mt_init(struct ifnet *ifp)
{
	struct mt_softc *sc = ifp->if_softc;
	if (sc->dying || sc->fatal)
		return ENXIO;
	if (sc->ic.ic_opmode != IEEE80211_M_STA)
		return EOPNOTSUPP;
	if (ifp->if_flags & IFF_RUNNING)
		mt_stop(ifp, 0);
	ifp->if_flags |= IFF_RUNNING;
	return mt_state(&sc->ic, IEEE80211_S_SCAN, -1);
}

static int
mt_media(struct ifnet *ifp)
{
	int err = ieee80211_media_change(ifp);
	if (err == ENETRESET)
		return (ifp->if_flags & IFF_RUNNING) ? mt_init(ifp) : 0;
	return err;
}

static int
mt_ioctl(struct ifnet *ifp, u_long cmd, void *data)
{
	struct mt_softc *sc = ifp->if_softc;
	int err, s;

	if (sc->dying)
		return ENXIO;
	s = splnet();
	switch (cmd) {
	case SIOCSIFFLAGS:
		err = ifioctl_common(ifp, cmd, data);
		if (!err) {
			if (!(ifp->if_flags & IFF_UP))
				mt_stop(ifp, 1);
			else if (!(ifp->if_flags & IFF_RUNNING))
				err = mt_init(ifp);
		}
		break;
	case SIOCADDMULTI:
	case SIOCDELMULTI:
		err = ether_ioctl(ifp, cmd, data);
		if (err == ENETRESET)
			err = 0;
		break;
	default:
		err = ieee80211_ioctl(&sc->ic, cmd, data);
		break;
	}
	if (err == ENETRESET) {
		if (sc->ic.ic_state == IEEE80211_S_RUN && (ifp->if_flags & IFF_DEBUG))
			if_printf(ifp, "linkdiag ioctl %#lx reset\n", cmd);
		err = (ifp->if_flags & IFF_RUNNING) ? mt_init(ifp) : 0;
	}
	splx(s);
	return err;
}

static void
mt_register(struct mt_softc *sc, const char *name)
{
	struct ifnet *ifp = &sc->ec.ec_if;
	struct ieee80211com *ic = &sc->ic;
	unsigned i;

	ic->ic_ifp = ifp;
	memcpy(ic->ic_myaddr, sc->bus.mac, 6);
	ic->ic_phytype = IEEE80211_T_OFDM;
	ic->ic_opmode = IEEE80211_M_STA;
	ic->ic_state = IEEE80211_S_INIT;
	/* No hardware cipher caps. net80211 handles CCMP in software. */
	ic->ic_caps = IEEE80211_C_WPA | IEEE80211_C_SHPREAMBLE;
	ic->ic_sup_rates[IEEE80211_MODE_11B] = ieee80211_std_rateset_11b;
	ic->ic_sup_rates[IEEE80211_MODE_11G] = ieee80211_std_rateset_11g;
	for (i = 1; i <= MT_NCHAN; i++) {
		ic->ic_channels[i].ic_freq = ieee80211_ieee2mhz(i, IEEE80211_CHAN_2GHZ);
		ic->ic_channels[i].ic_flags = IEEE80211_CHAN_2GHZ |
		    IEEE80211_CHAN_CCK | IEEE80211_CHAN_OFDM | IEEE80211_CHAN_DYN;
	}
	ifp->if_softc = sc;
	ifp->if_flags = IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST;
	ifp->if_init = mt_init;
	ifp->if_start = mt_start;
	ifp->if_stop = mt_stop;
	ifp->if_ioctl = mt_ioctl;
	ifp->if_watchdog = mt_watchdog;
	IFQ_SET_READY(&ifp->if_snd);
	strlcpy(ifp->if_xname, name, IFNAMSIZ);
	if_initialize(ifp);
	ieee80211_ifattach(ic);
	sc->newstate = ic->ic_newstate;
	ic->ic_newstate = mt_state;
	mutex_init(&sc->media_lock, MUTEX_DEFAULT, IPL_SOFTUSB);
	ieee80211_media_init_with_lock(ic, mt_media, ieee80211_media_status,
	    &sc->media_lock);
	/* net80211 delivers decapsulated data through this queue.  Publish
	 * the interface only after allocation.  if_detach destroys it. */
	ifp->if_percpuq = if_percpuq_create(ifp);
	if_register(ifp);
	sc->registered = 1;
	if_printf(ifp, "firmware ready, %u streams, US channels 1-11\n",
	    sc->bus.streams);
}

/* Snapshot node fields before a sleeping operation. Never retain a borrowed
 * node reference across a USB wait. */
/* Only the worker issues scan commands. Invalidate the cookie before
 * sleeping so a late completion cannot finish a subsequent scan. */
static int
mt_scan_cancel(struct mt_softc *sc)
{
	uint8_t cancel[4] = {0};
	cancel[0] = sc->scan_wait;
	sc->scan_wait = 0;
	if (!cancel[0])
		return 0;
	return sc->bus.msg(sc->bus.cookie, MT_CE | 0x1b, cancel, 4, 0);
}

static int
mt_transition(struct mt_softc *sc)
{
	struct ieee80211com *ic = &sc->ic;
	enum ieee80211_state state = sc->target;
	int arg = sc->arg, s, err = 0;
	unsigned gen = sc->generation, ch = 0, aid, interval;
	uint8_t addr[6];

	sc->pending = 0;
	s = splnet();
	if (ic->ic_curchan && ic->ic_curchan != IEEE80211_CHAN_ANYC)
		ch = ieee80211_chan2ieee(ic, ic->ic_curchan);
	aid = IEEE80211_NODE_AID(ic->ic_bss);
	interval = ic->ic_bss->ni_intval;
	memcpy(addr, ic->ic_bss->ni_bssid, 6);
	splx(s);

	TRY(mt_scan_cancel(sc));
	if (state != IEEE80211_S_SCAN || ic->ic_state != IEEE80211_S_SCAN)
		sc->scan_channel = 0;
	if ((sc->ec.ec_if.if_flags & IFF_DEBUG) &&
	    (state != IEEE80211_S_SCAN || !sc->last_diag ||
	    (unsigned)getticks() - sc->last_diag >= (unsigned)hz * 3)) {
		sc->last_diag = getticks();
		if_printf(&sc->ec.ec_if, "rxdiag chan %u done %u timeout %u fwbeacon %u input %u beacon %u probe %u action %u tx %u\n",
		    ch, sc->scan_done, sc->scan_timeout, sc->fw_beacons,
		    sc->rx_input, sc->rx_beacons, sc->rx_probes, sc->rx_action,
		    sc->tx_frames);
		if_printf(&sc->ec.ec_if, "rxdiag usb %u other %u crc %u security %u translated %u format %u layout %u large %u\n",
		    sc->rx_usb_bad, sc->rx_other, sc->rx_crc, sc->rx_sec,
		    sc->rx_trans, sc->rx_format, sc->rx_short, sc->rx_large);
	}
	if (state <= IEEE80211_S_AUTH && sc->linked) {
		TRY(mt_station(&sc->bus, sc->peer, 0, 0));
		TRY(mt_bss(&sc->bus, NULL, 0, 1));
		sc->linked = 0;
	}
	if (state == IEEE80211_S_SCAN && ic->ic_state == IEEE80211_S_SCAN) {
		if (!ch || ch > MT_NCHAN)
			return EINVAL;
		if (sc->scan_channel != ch) {
			TRY(mt_channel(&sc->bus, ch, 1));
			sc->scan_channel = ch;
		}
		sc->scan_seq = sc->scan_seq % 127 + 1;
		sc->scan_wait = sc->scan_seq;
		TRY(mt_scan_request(&sc->bus, sc->scan_seq, ch));
		sc->scan_start = getticks();
		sc->scanning = 1;
	} else if (state == IEEE80211_S_AUTH || state == IEEE80211_S_RUN) {
		TRY(mt_channel(&sc->bus, ch, 0));
		TRY(mt_bss(&sc->bus, addr, interval, 1));
		TRY(mt_station(&sc->bus, addr, state == IEEE80211_S_RUN ? aid : 0, 1));
		memcpy(sc->peer, addr, 6);
		sc->linked = 1;
	}
	s = splnet();
	if (gen == sc->generation && !sc->dying) {
		/* Firmware owns this passive dwell. Do not queue a host probe. */
		if (sc->scanning)
			ic->ic_flags &= ~IEEE80211_F_ASCAN;
		err = sc->newstate(ic, state, arg);
	} else
		sc->scanning = 0;
	splx(s);
	return err;
}

static int
mt_input(struct mt_softc *sc, int discard)
{
	struct ieee80211com *ic = &sc->ic;
	struct ieee80211_node *ni;
	struct mbuf *m;
	int s = splusb();

	m = sc->rxhead;
	if (m) {
		sc->rxhead = m->m_nextpkt;
		m->m_nextpkt = NULL;
		if (!--sc->queued)
			sc->rxtail = NULL;
	}
	splx(s);
	if (!m)
		return 0;
	if (discard) {
		m_freem(m);
		return 1;
	}
	s = splnet();
	ni = ieee80211_find_rxnode(ic, mtod(m, struct ieee80211_frame_min *));
	if (ni) {
		uint8_t rssi = *(mtod(m, uint8_t *) - 4);
		sc->rx_input++;
		if (*mtod(m, uint8_t *) == 0xd0)
			sc->rx_action++;
		if (*mtod(m, uint8_t *) == IEEE80211_FC0_SUBTYPE_BEACON)
			sc->rx_beacons++;
		if (*mtod(m, uint8_t *) == IEEE80211_FC0_SUBTYPE_PROBE_RESP)
			sc->rx_probes++;
		ieee80211_input(ic, m, ni, rssi, 0);
		ieee80211_free_node(ni);
	} else
		m_freem(m);
	splx(s);
	return 1;
}

/* ieee80211_encap accesses the complete Ethernet header in the first
 * mbuf. Both pullup and encapsulation consume the chain on failure.
 * The caller releases any node reference, even when encapsulation fails. */
static struct mbuf *
mt_encap(struct mt_softc *sc, struct mbuf *m, struct ieee80211_node **np)
{
	struct ieee80211com *ic = &sc->ic;

	*np = NULL;
	if (m->m_pkthdr.len < ETHER_HDR_LEN) {
		m_freem(m);
		return NULL;
	}
	if (m->m_len < ETHER_HDR_LEN) {
		m = m_pullup(m, ETHER_HDR_LEN);
		if (!m)
			return NULL;
	}
	*np = ieee80211_find_txnode(ic, mtod(m, const uint8_t *));
	if (!*np) {
		m_freem(m);
		return NULL;
	}
	bpf_mtap(ic->ic_ifp, m, BPF_D_OUT);
	return ieee80211_encap(ic, m, *np);
}

static int
mt_output(struct mt_softc *sc)
{
	struct ifnet *ifp = &sc->ec.ec_if;
	struct ieee80211com *ic = &sc->ic;
	struct ieee80211_node *ni = NULL;
	struct mbuf *m;
	struct usbd_xfer *x = sc->xfer[3];
	uint8_t *buf = usbd_get_buffer(x);
	size_t n = 0;
	int s = splnet();

	IF_DEQUEUE(&ic->ic_mgtq, m);
	if (m) {
		ni = M_GETCTX(m, struct ieee80211_node *);
		M_CLEARCTX(m);
	} else if (ic->ic_state == IEEE80211_S_RUN) {
		IFQ_DEQUEUE(&ifp->if_snd, m);
		if (m) {
			m = mt_encap(sc, m, &ni);
			if (!m)
				goto done;
		}
	}
	if (!m) {
		splx(s);
		return 0;
	}
	if (!ni || m->m_len < 24)
		goto done;
	if ((mtod(m, uint8_t *)[1] & IEEE80211_FC1_WEP) &&
	    !ieee80211_crypto_encap(ic, ni, m))
		goto done;
	if (m->m_pkthdr.len <= MT_BUF-76) {
		m_copydata(m, 0, m->m_pkthdr.len, buf+68);
		n = mt_txdesc(buf, m->m_pkthdr.len, sc->linked);
	}
done:
	if (ni)
		ieee80211_free_node(ni);
	if (m)
		m_freem(m);
	splx(s);
	if (n && !mt_out(sc, x, n)) {
		sc->tx_frames++;
		if_statinc(ifp, if_opackets);
	} else {
		if_statinc(ifp, if_oerrors);
		if (n)
			sc->fatal = EIO;
	}
	return 1;
}

/* One MCU report is a hint. NetBSD probes the current AP on the
 * first miss and rescans on the second. Its receive path clears the
 * miss count for a valid beacon/probe response. Accepted data also
 * proves reachability when firmware filters management traffic.
 * Run only in worker context. Duplicates cannot shorten or extend
 * the response window, and a single loss event still has a deadline. */
static void
mt_check_link(struct mt_softc *sc, unsigned now)
{
	struct ieee80211com *ic = &sc->ic;
	int s = splnet();
	int report = sc->beacon_loss;
	const char *msg = NULL;

	sc->beacon_loss = 0;
	if (sc->pending || ic->ic_state != IEEE80211_S_RUN ||
	    (ic->ic_flags & IEEE80211_F_SCAN)) {
		sc->checking = ic->ic_bmiss_count = 0;
	} else if (sc->checking) {
		if (!ic->ic_bmiss_count ||
		    ic->ic_bss->ni_stats.ns_rx_data != sc->check_data) {
			sc->checking = ic->ic_bmiss_count = 0;
			msg = "AP responded";
		} else if (now - sc->check_start >= 2U * hz) {
			sc->check_start = now;
			msg = "AP silent after probe";
			ieee80211_beacon_miss(ic);
		}
	} else if (report) {
		sc->check_data = ic->ic_bss->ni_stats.ns_rx_data;
		sc->check_start = now;
		sc->checking = 1;
		msg = "firmware beacon miss, probing AP";
		ieee80211_beacon_miss(ic);
	}
	if (msg && (ic->ic_ifp->if_flags & IFF_DEBUG))
		if_printf(ic->ic_ifp, "linkdiag %s\n", msg);
	splx(s);
}

static int
mt_service(struct mt_softc *sc)
{
	struct ifnet *ifp = &sc->ec.ec_if;
	int active, worked, s;

	while (!sc->dying && !sc->fatal) {
		active = (ifp->if_flags & IFF_RUNNING) != 0;
		if (active != sc->running) {
			TRY(mt_scan_cancel(sc));
			sc->scan_channel = 0;
			if (!active && sc->linked) {
				TRY(mt_station(&sc->bus, sc->peer, 0, 0));
				sc->linked = 0;
			}
			TRY(mt_radio(&sc->bus, active));
			sc->running = active;
			continue;
		}
		if (active && (sc->beacon_loss || sc->checking))
			mt_check_link(sc, getticks());
		if (active && sc->pending) {
			TRY(mt_transition(sc));
			continue;
		}
		worked = mt_input(sc, !active);
		if (active && sc->scanning &&
		    (unsigned)getticks() - sc->scan_start >=
		    (unsigned)mstohz(sc->scan_wait ? 1000 : 200)) {
			if (sc->scan_wait) {
				sc->scan_timeout++;
				TRY(mt_scan_cancel(sc));
				if (sc->pending || !sc->scanning)
					continue;
			}
			sc->scanning = 0;
			s = splnet();
			ieee80211_next_scan(&sc->ic);
			splx(s);
			continue;
		}
		if (active && !sc->pending)
			worked |= mt_output(sc);
		if (!worked)
			(void)tsleep(sc, PWAIT, "mtidle", MAX(1,hz/20));
	}
	return sc->fatal;
}

static void
mt_worker(void *arg)
{
	struct mt_softc *sc = arg;
	int err = mt_firmware(sc);
	if (!err && sc->fatal)
		err = sc->fatal;
	if (!err && !sc->dying && !sc->fatal) {
		mt_register(sc, device_xname(sc->dev));
		err = mt_service(sc);
	}
	if (err && !sc->dying) {
		sc->fatal = err;
		aprint_error_dev(sc->dev, "%s failed (%d), events %u stalls %u, unplug and reconnect\n",
		    sc->bus.stage, err, sc->rx_events, sc->stalls);
		if (sc->registered)
			mt_stop(&sc->ec.ec_if, 1);
	}
	kthread_exit(0);
}

static void
mt_cancel(struct mt_softc *sc)
{
	sc->dying = 1;
	wakeup(sc);
	wakeup(&sc->response);
}

static int
mt_activate(device_t self, enum devact act)
{
	struct mt_softc *sc = device_private(self);
	if (act != DVACT_DEACTIVATE)
		return EOPNOTSUPP;
	mt_cancel(sc);
	if (sc->registered)
		if_deactivate(&sc->ec.ec_if);
	return 0;
}

static int
mt_detach(device_t self, int flags)
{
	struct mt_softc *sc = device_private(self);
	if (sc->pmf)
		pmf_device_deregister(self);
	mt_cancel(sc);
	/* OUT and control waits have deadlines. Join before destroying the
	 * transfers since the worker can still be opening a pipe. */
	if (sc->thread)
		kthread_join(sc->thread);
	mt_close(sc);
	while (mt_input(sc, 1))
		continue;
	if (sc->registered) {
		mt_stop(&sc->ec.ec_if, 1);
		ieee80211_ifdetach(&sc->ic);
		if_detach(&sc->ec.ec_if);
		mutex_destroy(&sc->media_lock);
	}
	return 0;
}
