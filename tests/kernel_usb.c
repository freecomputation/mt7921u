/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Host-side link test. Use NetBSD's real declarations and driver translation
 * unit. Provide a scripted USB bus at the boundary with the host controller.
 * No kernel thread, NIC, radio or firmware code runs here.
 */
#include "../src/sys/dev/usb/if_mt7921u.c"

#define CHECK(x) do { if (!(x)) { printf("fail %d step %d at %d\n", __LINE__,step,fail_at); __builtin_trap(); } } while (0)
extern const uint8_t _binary_firmware_WIFI_MT7961_patch_mcu_1_2_hdr_bin_start[];
extern const uint8_t _binary_firmware_WIFI_RAM_CODE_MT7961_1_bin_start[];
struct firmware_handle { const uint8_t *data; size_t len; };
static struct firmware_handle images[] = {
	{_binary_firmware_WIFI_MT7961_patch_mcu_1_2_hdr_bin_start, MT_PATCH_LEN},
	{_binary_firmware_WIFI_RAM_CODE_MT7961_1_bin_start, MT_RAM_LEN}
};
static uint8_t patchbuf[MT_PATCH_LEN], rambuf[MT_RAM_LEN];
static unsigned acquired, allocated, pipes, transfers, sent, received;
static int fail_at, step, noanswer, drop, clockticks, ready, shortio;
static struct mt_softc sc;
static usb_interface_descriptor_t id;
static usb_endpoint_descriptor_t ed[8];
static const uint8_t ends[8] = {0x84,0x85,4,5,6,7,8,9};
struct usbd_pipe { int idx; };
struct usbd_xfer {
	struct usbd_pipe *p;
	usbd_callback cb;
	void *arg;
	uint8_t buf[MT_RXMAX];
	uint32_t length;
};
static struct usbd_pipe pp[4];
static struct usbd_xfer xx[4];

int hz = 100;
int splraise(int level) { return 0; }
void spllower(int level) {}
int getticks(void) { return clockticks; }
int kpause(const char *w, bool sig, int t, kmutex_t *mtx)
{ clockticks += t; return 0; }
void wakeup(wchan_t w) {}
int tsleep(wchan_t w, pri_t pri, const char *name, int t)
{
	clockticks += t;
	if (drop)
		mt_cancel(&sc);
	return EWOULDBLOCK;
}
void aprint_error_dev(device_t dev, const char *fmt, ...) {}
const char *usbd_errstr(usbd_status s) { return "simulation"; }
void usbd_clear_endpoint_stall_async(struct usbd_pipe *p) {}
struct mbuf *m_gethdr(int a, int b) { __builtin_trap(); }
void m_clget(struct mbuf *m, int h) { __builtin_trap(); }
void m_freem(struct mbuf *m) { __builtin_trap(); }

int firmware_open(const char *dev, const char *file, firmware_handle_t *fh)
{
	CHECK(!strcmp(dev,"mt7921u"));
	if (++step == fail_at)
		return ENOENT;
	*fh = &images[!strcmp(file,MT_RAM)];
	acquired++;
	return 0;
}
off_t firmware_get_size(firmware_handle_t h) { return h->len; }
int firmware_close(firmware_handle_t h) { acquired--; return 0; }
void *firmware_malloc(size_t len)
{
	if (++step == fail_at)
		return NULL;
	allocated++;
	return len == MT_RAM_LEN ? rambuf : patchbuf;
}
void firmware_free(void *p, size_t n) { allocated--; }
int firmware_read(firmware_handle_t h, off_t off, void *p, size_t len)
{
	CHECK(off == 0 && len == h->len);
	if (++step == fail_at)
		return EIO;
	memcpy(p,h->data,len);
	return 0;
}

usb_interface_descriptor_t *usbd_get_interface_descriptor(struct usbd_interface *i)
{ return &id; }
usb_endpoint_descriptor_t *usbd_interface2endpoint_descriptor(
    struct usbd_interface *i, uint8_t n)
{ CHECK(n < 8); return &ed[n]; }

usbd_status usbd_do_request_flags(struct usbd_device *d, usb_device_request_t *r,
    void *data, uint16_t flags, int *actual, uint32_t timeout)
{
	uint32_t addr = (uint32_t)UGETW(r->wValue)<<16 | UGETW(r->wIndex);
	*actual = UGETW(r->wLength);
	if (++step == fail_at)
		return USBD_IOERROR;
	if (shortio)
		*actual = 2;
	if (r->bmRequestType == 0xdf || r->bmRequestType == 0xde) {
		uint32_t v = 0;
		if (addr == 0x70010200) v = 0x7961;
		if (addr == 0x70010204) v = 0x8a10;
		if (addr == MT_MISC) v = ready;
		put32(data,v);
	} else if (r->bRequest == 4)
		ready = 1;
	return USBD_NORMAL_COMPLETION;
}
usbd_status usbd_open_pipe(struct usbd_interface *i, uint8_t a, uint8_t f,
    struct usbd_pipe **p)
{
	if (++step == fail_at)
		return USBD_IOERROR;
	CHECK(pipes < 4 && a == ends[pipes]);
	*p = &pp[pipes];
	(*p)->idx = pipes++;
	return USBD_NORMAL_COMPLETION;
}
void usbd_close_pipe(struct usbd_pipe *p) { CHECK(pipes); pipes--; }
void usbd_abort_pipe(struct usbd_pipe *p)
{
	struct usbd_xfer *x = &xx[p->idx];
	if (x->cb)
		x->cb(x,x->arg,USBD_CANCELLED);
}
int usbd_create_xfer(struct usbd_pipe *p, size_t n, unsigned flags,
    unsigned nframes, struct usbd_xfer **x)
{
	if (++step == fail_at)
		return ENOMEM;
	CHECK(n <= MT_RXMAX);
	*x = &xx[p->idx];
	(*x)->p = p;
	transfers++;
	return 0;
}
void usbd_destroy_xfer(struct usbd_xfer *x) { CHECK(transfers); transfers--; }
void *usbd_get_buffer(struct usbd_xfer *x) { return x->buf; }
void usbd_setup_xfer(struct usbd_xfer *x, void *priv, void *buf, uint32_t len,
    uint16_t flags, uint32_t t, usbd_callback cb)
{
	CHECK(buf == x->buf && len <= MT_RXMAX);
	x->cb = cb;
	x->arg = priv;
	x->length = len;
}
void usbd_get_xfer_status(struct usbd_xfer *x, void **priv, void **buf,
    uint32_t *len, usbd_status *status)
{ *len = x->length; }
usbd_status usbd_transfer(struct usbd_xfer *x)
{
	CHECK(x->cb && x->p->idx < 2);
	return ++step == fail_at ? USBD_IOERROR : USBD_IN_PROGRESS;
}

usbd_status usbd_sync_transfer(struct usbd_xfer *x)
{
	uint8_t *p = x->buf;
	unsigned n = mt32(p);
	CHECK(x->length == 8 + ((n+3)&~3U));
	if (++step == fail_at)
		return USBD_IOERROR;
	if (x->p->idx == 3) {
		CHECK(n <= 4096 && n > 0);
		sent += n;
		return USBD_NORMAL_COMPLETION;
	}
	CHECK(x->p->idx == 2 && p[41] == 0xa0 && p[43]);
	if (p[40] == 2) ready = 3;
	if (noanswer || !sc.waiting)
		return USBD_NORMAL_COMPLETION;
	/* Route events over either IN pipe. Include short stale records. */
	struct usbd_xfer *in = &xx[received++ % 2];
	uint8_t *q = in->buf;
	memset(q,0,128);
	in->length = p[40] == 0x8a ? 74 : 44;
	put16(q,in->length);
	q[3] = 7 << 3;
	q[28] = 1;
	q[29] = p[43];
	if (p[40] == 0x10)
		q[32] = p[68] ? 2 : 3;
	if (p[40] == 0x8a) {
		put16(q+36,2);
		put32(q+40,7);
		put32(q+44,6);
		q[48] = 2;
		put32(q+54,8);
		put32(q+58,12);
		q[66] = 2;
		q[72] = 1;
	}
	in->cb(in,in->arg,USBD_NORMAL_COMPLETION);
	return USBD_NORMAL_COMPLETION;
}

static int
attempt(void)
{
	uint32_t c,r;
	int err;
	struct usbif_attach_arg ua = { .uiaa_vendor = 0x0846,
	    .uiaa_product = 0x9060, .uiaa_class = 255, .uiaa_subclass = 255,
	    .uiaa_proto = 255 };
	memset(&sc,0,sizeof(sc));
	memset(xx,0,sizeof(xx));
	step = ready = sent = received = clockticks = 0;
	sc.bus.cookie = &sc;
	sc.bus.ctrl = mt_control;
	sc.bus.msg = mt_msg;
	sc.bus.wait_ms = mt_delay;
	CHECK(mt_match(NULL,NULL,&ua));
	ua.uiaa_product++;
	CHECK(!mt_match(NULL,NULL,&ua));
	CHECK(!mt_layout(NULL,&sc.ep));
	err = mt_identify(&sc.bus,&c,&r);
	if (!err)
		err = mt_firmware(&sc);
	if (!err)
		err = sc.fatal;
	mt_cancel(&sc);
	mt_close(&sc);
	CHECK(!pipes && !transfers && !allocated && !acquired);
	return err;
}

int main(void)
{
	id.bNumEndpoints = 8;
	for (unsigned i=0; i<8; i++) {
		ed[i].bEndpointAddress = ends[i];
		ed[i].bmAttributes = UE_BULK;
		USETW(ed[i].wMaxPacketSize,512);
	}
	CHECK(!attempt() && sent == 92032+791648-0x15960 && sc.bus.streams == 2);
	int operations = step;
	for (fail_at = 1; fail_at <= operations; fail_at++)
		CHECK(attempt());
	fail_at = 0;
	shortio = 1;
	CHECK(attempt() == EIO && !ready);
	shortio = 0;
	noanswer = 1;
	CHECK(attempt() == ETIMEDOUT);
	drop = 1;
	CHECK(attempt() == ENXIO);
	printf("PASS: kernel USB simulation, %d fault positions, short read, timeout, unplug\n",operations);
	return 0;
}
