/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include "mt7921u_sta.h"

static uint8_t patch[MT_PATCH_LEN], ram[MT_RAM_LEN];
static struct mt_region regions[5];
static const uint8_t ap[6] = {2, 2, 3, 4, 5, 6};

struct model {
	struct mt_bus bus;
	unsigned scans, aborts, beacon_enables;
	unsigned calls, fail, bytes, blocks, downloads, power, writes;
	int warm, ready, acquired, released, skip, timeout, qsel, badchip;
};

static void
wait_ms(unsigned n)
{
	assert(n == 1 || n == 10);
}

static int
ctrl(void *arg, uint8_t type, uint8_t req, uint16_t hi, uint16_t lo,
    void *data, int len)
{
	struct model *m = arg;
	uint32_t addr = (uint32_t)hi<<16 | lo;
	if (++m->calls == m->fail)
		return EIO;
	if (req == 4) {
		assert(type == 0x5f && hi == 0 && lo == 1 && !len);
		m->power = 1;
		return 0;
	}
	assert(len == 4);
	if (type == 0xdf || type == 0xde) {
		assert(req == (type == 0xdf ? 0x63 : 1));
		uint32_t v = 0;
		switch (addr) {
		case 0x70010200: v = m->badchip ? 0x7925 : 0x7961; break;
		case 0x70010204: v = 0x8a10; break;
		case 0x74000a20: v = 1<<22; break;
		case MT_MISC: v = m->power ? (m->ready ? 3 : 1) : m->warm ? 3 : 0; break;
		case MT_QSEL: v = m->qsel; break;
		}
		put32(data, v);
	} else {
		assert((type == 0x5e && req == 2) || (type == 0x5f && req == 0x66));
		m->writes++;
		if (addr == MT_QSEL)
			m->qsel = mt32(data);
	}
	return 0;
}

static int
msg(void *arg, unsigned id, const void *data, size_t len, int wait)
{
	struct model *m = arg;
	const uint8_t *p = data;
	uint8_t buf[MT_BUF];
	size_t n = mt_command(buf, id, 9, p, len);
	assert(n && !(n%4) && n <= sizeof(buf) && mt32(buf+n-4) == 0);
	if (++m->calls == m->fail)
		return EIO;
	switch (id) {
	case MT_SEM:
		assert(wait && len == 4 && (m->qsel & 8));
		if (*p) {
			m->acquired++;
			m->bus.status = m->skip ? 1 : 2;
		} else {
			m->released++;
			m->bus.status = 3;
		}
		break;
	case MT_FINISH:
		assert(m->bytes == 92032 && wait);
		m->bus.status = 0;
		break;
	case 1: case 5: {
		const struct mt_region *r = &regions[m->downloads++ + m->skip];
		assert(mt32(p) == r->addr && mt32(p+4) == r->len);
		assert(mt32(p+8) == 0x80000000 && wait && len == 12);
		assert((id == 5) == (mt32(p) == 0x900000));
		break;
	}
	case MT_SCATTER:
		assert(!wait && len && len <= 4096 && mt32(buf) == len);
		assert(!memcmp(buf+4, p, len));
		m->blocks++;
		m->bytes += len;
		break;
	case 2:
		assert(wait && len == 8 && mt32(p) == 1 && mt32(p+4) == 0x915000);
		m->ready = !m->timeout;
		break;
	case MT_CAP:
		assert(m->ready && m->qsel && wait);
		m->bus.streams = 2;
		memcpy(m->bus.mac, ap, 6);
		break;
	case MT_CE | 3:
		assert(!wait && len == 1186 && p[0] == ++m->scans);
		assert(!p[2] && p[3] == 1 && !p[5] && p[7] == 1);
		assert(p[158] == 4 && p[159] == 1 && p[160] == 1);
		assert(p[161] == m->scans && mt16(p+154) == 120);
		assert(mt16(p+828) == 120 && mt16(p+156) >= 120);
		for (unsigned j = 1110; j < 1116; j++)
			assert(p[j] == 255);
		break;
	case MT_CE | 0x17:
		assert(!wait && len == 4 && !mt32(p));
		m->aborts++;
		break;
	case MT_CE | 0x0a:
		assert(!wait && len == 68);
		if (p[4] == 2) {
			assert(m->aborts && mt32(p+12) == 0x800 && p[16] == 2);
			m->beacon_enables++;
		} else {
			assert(p[4] == 1);
		}
		break;
	case MT_CE | 0x5d:
		assert(!wait && len == 44U + p[4]*162U);
		assert(p[5] == 1 && p[8] == 'U' && p[9] == 'S');
		for (unsigned i = 0; i < p[4]; i++) {
			unsigned ch = p[44+162*i];
			assert(ch >= 1 && ch <= 11);
			for (unsigned j = 1; j <= 161; j++)
				assert(p[44+162*i+j] == 20);
		}
		break;
	case MT_UNI | 3:
		assert(len == 120 || len == 40);
		assert(mt16(p+2) == (len == 120 ? 5 : 2));
		assert(mt16(p+len-(len == 120 ? 52 : 12)) == 13);
		break;
	}
	return 0;
}

static void
init(struct model *m)
{
	memset(m, 0, sizeof(*m));
	m->bus.cookie = m;
	m->bus.ctrl = ctrl;
	m->bus.msg = msg;
	m->bus.wait_ms = wait_ms;
}

static int
run(struct model *m)
{
	uint32_t chip, rev;
	TRY(mt_identify(&m->bus, &chip, &rev));
	assert(!m->writes && !m->power);
	TRY(mt_power(&m->bus));
	TRY(mt_boot(&m->bus, regions));
	TRY(mt_radio(&m->bus, 1));
	for (unsigned i = 1; i <= 11; i++) {
		TRY(mt_channel(&m->bus, i, 1));
		TRY(mt_scan_request(&m->bus, i, i));
	}
	TRY(mt_channel(&m->bus, 6, 0));
	TRY(mt_bss(&m->bus, ap, 100, 1));
	TRY(mt_station(&m->bus, ap, 0, 1));
	TRY(mt_station(&m->bus, ap, 123, 1));
	TRY(mt_station(&m->bus, ap, 0, 0));
	return mt_radio(&m->bus, 0);
}

static void
test_model(void)
{
	struct model m;
	init(&m);
	assert(run(&m) == 0 && m.released == 1 && !m.qsel);
	assert(m.downloads == 5 && m.bytes == 92032+791648-0x15960);
	assert(m.scans == 11);
	assert(m.aborts == 1 && m.beacon_enables == MT_NCHAN);
	unsigned count = m.calls;
	printf("Cold start, scan and association model: %u operations, %u blocks\n",
	    count, m.blocks);
	for (unsigned i = 1; i <= count; i++) {
		init(&m);
		m.fail = i;
		assert(run(&m) != 0);
	}
	printf("Injected I/O failures at all %u operations\n", count);
	init(&m);
	m.badchip = 1;
	assert(run(&m) == ENXIO && !m.power && !m.writes);
	init(&m);
	m.skip = m.warm = 1;
	assert(!run(&m) && m.downloads == 4 && !m.released);
	init(&m);
	m.timeout = 1;
	assert(run(&m) == ETIMEDOUT && m.released && !m.qsel);
	assert(mt_channel(&m.bus, 0, 1) && mt_channel(&m.bus, 12, 0));
}

static void
test_wire(void)
{
	struct mt_ep ep = {0};
	uint8_t buf[MT_BUF] = {0}, mac[6], nss, sig;
	assert(mt_match_id(0x846,0x9060,255,255,255));
	assert(!mt_match_id(0xbda,0xb812,255,255,255));
	assert(!mt_match_id(0x846,0x9060,8,6,80));
	assert(!mt_ep_add(&ep,0x84,512) && !mt_ep_add(&ep,0x85,1024));
	assert(mt_ep_add(&ep,0x86,512) && mt_ep_add(&ep,4,0));
	for (unsigned i = 4; i < 10; i++)
		assert(!mt_ep_add(&ep,i,512));
	assert(mt_ep_add(&ep,4,512) && ep.addr[3] == 5);
	assert(mt_command(buf,MT_SEM,1,"\1\0\0\0",4) == 76);
	assert(mt32(buf) == 68 && mt32(buf+4) == 0x41000044);
	assert(mt32(buf+8) == 0x80010000 && mt32(buf+36) == 0x80000024);
	assert(mt32(buf+40) == 0x0103a010 && mt32(buf+68) == 1);
	assert(mt_command(buf,MT_UNI|3,15,NULL,0) == 56);
	assert(mt16(buf+38) == 3 && buf[47] == 7 && buf[43] == 15);
	assert(!mt_command(buf,MT_CAP,0,NULL,0));
	assert(!mt_command(buf,MT_CAP,1,NULL,SIZE_MAX));
	memset(buf,0,sizeof(buf));
	put16(buf,44);
	buf[3] = 7<<3;
	buf[29] = 1;
	buf[36] = 3;
	assert(!mt_reply(buf,44,MT_UNI|3,1));
	assert(mt_reply(buf,44,MT_UNI|2,1) == EAGAIN);
	assert(mt_reply(buf,44,MT_UNI|3,2) == EAGAIN);
	buf[30] = 4;
	assert(mt_reply(buf,44,MT_UNI|3,1) == EAGAIN);
	buf[30] = 0;
	buf[40] = 1;
	assert(mt_reply(buf,44,MT_UNI|3,1) == EIO);
	memset(buf,0,sizeof(buf));
	put16(buf,2);
	put32(buf+4,7);
	put32(buf+8,6);
	memcpy(buf+12,ap,6);
	put32(buf+18,8);
	put32(buf+22,12);
	buf[30] = 2;
	buf[36] = 1;
	assert(!mt_caps(buf,38,mac,&nss) && nss == 2 && !memcmp(mac,ap,6));
	for (unsigned i = 0; i < 38; i++)
		assert(mt_caps(buf,i,mac,&nss));
	memset(buf,0,sizeof(buf));
	put16(buf,56);
	buf[3] = 2<<3;
	put32(buf+4,0x2000);
	buf[28] = 124;
	assert(mt_rxoff(buf,56,&sig) == 32 && sig == 62);
	put32(buf+4,0x8000000);
	assert(!mt_rxoff(buf,56,&sig));
	buf[68] = 8;
	assert(mt_txdesc(buf,25,1) == 100 && mt32(buf) == 89);
	assert(mt32(buf+4) == 0x02800059 && mt32(buf+36) == 32);
	assert(!mt_txdesc(buf,23,0) && !mt_txdesc(buf,MT_BUF,1));
	/* Vary the length and groups independently under ASan and UBSan. */
	uint32_t seed = 42;
	for (unsigned i = 0; i < 50000; i++) {
		seed = seed*1664525U + 1013904223U;
		size_t n = seed % 240;
		put16(buf,n);
		buf[3] = 2<<3;
		put32(buf+4,seed & 0xf800);
		put32(buf+8,(seed>>5)&0xc000);
		size_t off = mt_rxoff(buf,n,&sig);
		assert(!off || off+24 <= n);
	}
}

static void
read_image(const char *name, uint8_t *p, size_t n)
{
	FILE *f = fopen(name,"rb");
	assert(f && fread(p,1,n,f) == n && fgetc(f) == EOF);
	fclose(f);
}

int
main(void)
{
	read_image("firmware/" MT_PATCH,patch,sizeof(patch));
	read_image("firmware/" MT_RAM,ram,sizeof(ram));
	assert(mt_images(patch,sizeof(patch)-1,ram,sizeof(ram),regions));
	assert(mt_images(patch,sizeof(patch),ram,sizeof(ram)-1,regions));
	patch[108] ^= 1;
	assert(mt_images(patch,sizeof(patch),ram,sizeof(ram),regions));
	patch[108] ^= 1;
	ram[sizeof(ram)-236+20] ^= 1;
	assert(mt_images(patch,sizeof(patch),ram,sizeof(ram),regions));
	ram[sizeof(ram)-236+20] ^= 1;
	assert(!mt_images(patch,sizeof(patch),ram,sizeof(ram),regions));
	test_wire();
	test_model();
	puts("PASS: firmware, USB, MCU, station and frame tests");
	return 0;
}
