/* SPDX-License-Identifier: BSD-2-Clause */
/* Wire formats for the MT7961 USB transport. All offsets are byte offsets. */
#ifndef MT7921U_WIRE_H
#define MT7921U_WIRE_H
#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#endif

#define MT_PATCH "WIFI_MT7961_patch_mcu_1_2_hdr.bin"
#define MT_RAM "WIFI_RAM_CODE_MT7961_1.bin"
#define MT_PATCH_LEN 92192
#define MT_RAM_LEN 792036
#define MT_BUF 8192
#define MT_UNI 0x10000
#define MT_CE  0x20000
#define MT_EXT(x) (0xed | ((x) << 8))
#define MT_SCATTER 0xee
#define MT_SEM 0x10
#define MT_FINISH 7
#define MT_CAP (MT_CE | 0x8a)

static inline uint16_t
mt16(const uint8_t *p)
{
	return p[0] | p[1] << 8;
}

static inline uint32_t
mt32(const uint8_t *p)
{
	return mt16(p) | (uint32_t)mt16(p + 2) << 16;
}

static inline uint32_t
mtbe(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static inline void
put16(uint8_t *p, uint16_t v)
{
	p[0] = v;
	p[1] = v >> 8;
}

static inline void
put32(uint8_t *p, uint32_t v)
{
	put16(p, v);
	put16(p + 2, v >> 16);
}

struct mt_ep {
	uint8_t addr[8]; /* data IN, event IN, command OUT, BE, BK, VI, VO, HCCA */
	unsigned nin, nout;
};

static inline int
mt_match_id(unsigned vendor, unsigned product, int cls, int sub, int proto)
{
	return vendor == 0x0846 && product == 0x9060 &&
	    cls == 255 && sub == 255 && proto == 255;
}

static inline int
mt_ep_add(struct mt_ep *ep, uint8_t a, unsigned size)
{
	unsigned i;
	if ((a & 0x70) || !(a & 15) ||
	    (size != 64 && size != 512 && size != 1024))
		return EINVAL;
	for (i = 0; i < 8; i++)
		if (ep->addr[i] == a)
			return EINVAL;
	if (a & 128) {
		if (ep->nin == 2)
			return EINVAL;
		ep->addr[ep->nin++] = a;
	} else {
		if (ep->nout == 6)
			return EINVAL;
		ep->addr[2 + ep->nout++] = a;
	}
	return 0;
}

struct mt_region {
	uint32_t addr, len;
	const uint8_t *data;
};

/* Only accept the reviewed pair. No untrusted download addresses. */
static inline int
mt_images(const uint8_t *p, size_t pn, const uint8_t *r, size_t rn,
    struct mt_region out[5])
{
	static const uint32_t addr[5] = {0x915000, 0x2015c00, 0x404400,
	    0xe0270000, 0};
	static const uint32_t len[5] = {0x58c10, 0x42810, 0x3c10,
	    0xcad0, 0x15960};
	const uint8_t *tr, *d;
	size_t off = 0;
	unsigned i;
	if (pn != MT_PATCH_LEN || rn != MT_RAM_LEN ||
	    memcmp(p, "20260224110909a", 15) || mtbe(p+44) != 1 ||
	    mtbe(p+96) != 0x40002 || mtbe(p+100) != 160 ||
	    mtbe(p+104) != pn-160 || mtbe(p+108) != 0x900000 ||
	    mtbe(p+112) != pn-160 || mtbe(p+116) != 0)
		return EINVAL;
	out[0] = (struct mt_region){0x900000, pn-160, p+160};
	tr = r + rn - 36;
	if (tr[0] != 13 || tr[2] != 5 || tr[3] != 2 ||
	    memcmp(tr+17, "20260224110949", 14))
		return EINVAL;
	for (i = 0; i < 5; i++) {
		d = tr - 200 + 40*i;
		if (mt32(d+16) != addr[i] || mt32(d+20) != len[i] ||
		    d[24] != (i == 0 ? 32 : i == 4 ? 64 : 0) ||
		    len[i] > rn - 236 - off)
			return EINVAL;
		if (i < 4)
			out[i+1] = (struct mt_region){addr[i], len[i], r+off};
		off += len[i]; /* final CLC region is not downloaded */
	}
	/* A separate 152-byte build record precedes the region table. */
	if (rn - 236 - off != 152 || memcmp(r+off, "################", 16) ||
	    mt32(r+off+16) != 116 || memcmp(tr-216, "################", 16))
		return EINVAL;
	return 0;
}

static inline size_t
mt_command(uint8_t *buf, unsigned cmd, unsigned seq,
    const void *data, size_t n)
{
	unsigned hdr = cmd == MT_SCATTER ? 0 : (cmd & MT_UNI) ? 48 : 64;
	uint8_t *p = buf + 4;
	size_t total;
	if (n > MT_BUF - 76 || !seq || seq > 15)
		return 0;
	total = ((hdr + n + 3) & ~(size_t)3) + 8;
	memset(buf, 0, total);
	put32(buf, hdr + n);
	if (n)
		memcpy(p + hdr, data, n);
	if (!hdr)
		return total;
	put32(p, 0x41000000U | (hdr + n));
	put32(p+4, 0x80010000U);
	put16(p+32, hdr + n - 32);
	p[37] = 0xa0;
	p[39] = seq;
	if (cmd & MT_UNI) {
		put16(p+34, cmd & 255);
		p[43] = 7;
	} else {
		put16(p+34, 0x8000);
		p[36] = cmd & 255;
		p[41] = (cmd >> 8) & 255;
		p[38] = p[41] || (cmd & MT_CE) ? 1 : 3;
		p[43] = p[41] != 0;
	}
	return total;
}

static inline unsigned
mt_type(const uint8_t *p)
{
	unsigned t = p[3] >> 3;
	return t == 7 && (p[2] & 15) == 1 ? 8 : t;
}

static inline int
mt_reply(const uint8_t *p, size_t n, unsigned cmd, unsigned seq)
{
	if (n < 33 || mt16(p) != n || mt_type(p) != 7 ||
	    p[29] != seq || !seq || (p[30] & 4))
		return EAGAIN;
	/* Never treat a notification as a solicited reply on sequence wrap. */
	switch (p[28]) {
	case 0x07: case 0x0d: case 0x0f: case 0x13: case 0x23:
	case 0x27: case 0x96: case 0xf0:
		return EAGAIN;
	}
	if (cmd == MT_SEM || cmd == MT_FINISH)
		return 0; /* status byte at offset 32 */
	if (n < 36 && cmd != 1 && cmd != 2 && cmd != 5)
		return EINVAL;
	if (cmd & MT_UNI) {
		if (n < 44 || p[36] != (cmd & 255))
			return EAGAIN;
		return mt32(p+40) ? EIO : 0;
	}
	if (cmd == 1 || cmd == 2 || cmd == 5)
		return p[32] ? EIO : 0;
	return 0;
}

static inline int
mt_caps(const uint8_t *p, size_t n, uint8_t *mac, uint8_t *streams)
{
	unsigned count, type, len, found = 0;
	if (n < 4)
		return EINVAL;
	count = mt16(p);
	p += 4;
	n -= 4;
	while (count--) {
		if (n < 8)
			return EINVAL;
		type = mt32(p);
		len = mt32(p+4);
		p += 8;
		n -= 8;
		if (len > n)
			return EINVAL;
		if (type == 7) {
			if (len < 6 || (p[0] & 1) || (!mt32(p) && !mt16(p+4)))
				return EINVAL;
			memcpy(mac, p, 6);
			found |= 1;
		} else if (type == 8) {
			if (len < 11 || !(p[10] & 1) || !p[4] || p[4] > 2)
				return EINVAL;
			*streams = p[4];
			found |= 2;
		}
		n -= len;
		p += len;
	}
	return found == 3 ? 0 : EINVAL;
}

/* Hardware header translation and crypto must stay off for raw net80211. */
static inline size_t
mt_rxoff(const uint8_t *p, size_t n, uint8_t *rssi)
{
	uint32_t a, b;
	size_t off = 24, rcpi = 0;
	if (n < 24 || mt16(p) != n || (mt_type(p) != 2 && mt_type(p) != 8))
		return 0;
	a = mt32(p+4);
	b = mt32(p+8);
	if ((a & 0x0e000000) || (b & 0x03802000))
		return 0;
	if (a & 0x4000) off += 16;
	if (a & 0x0800) off += 16;
	if (a & 0x1000) off += 8;
	if (a & 0x2000) {
		rcpi = off + 4;
		off += 8;
		if (a & 0x8000) {
			rcpi = off + 24;
			off += 72;
		}
	} else if (a & 0x8000)
		return 0;
	off += 2 * ((b >> 14) & 3);
	if (off + 24 > n)
		return 0;
	*rssi = rcpi && p[rcpi] <= 220 ? p[rcpi]/2 : 1;
	return off;
}
#endif
