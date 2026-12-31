/* SPDX-License-Identifier: BSD-2-Clause */
/* MT7921U initialization. See SOURCES.md for the hardware references. */
#ifndef MT7921U_HW_H
#define MT7921U_HW_H
#include "mt7921u_wire.h"

struct mt_bus {
	void *cookie;
	int (*ctrl)(void *, uint8_t, uint8_t, uint16_t, uint16_t, void *, int);
	int (*msg)(void *, unsigned, const void *, size_t, int);
	void (*wait_ms)(unsigned);
	uint8_t status, streams, mac[6];
	const char *stage;
};

#define TRY(expr) do { int mt_err_ = (expr); if (mt_err_) return mt_err_; } while (0)
#define MT_MISC 0x7c0600f0
#define MT_GLO 0x7c024208
#define MT_QSEL 0x74000008

/* The device uses vendor-specific recipient numbers 31 and 30. */
static inline int
mt_reg(struct mt_bus *b, int uhw, int write, uint32_t a, uint32_t *v)
{
	uint8_t data[4] = {0};
	if (write)
		put32(data, *v);
	TRY(b->ctrl(b->cookie, (write ? 0x40 : 0xc0) | (uhw ? 30 : 31),
	    uhw ? (write ? 2 : 1) : (write ? 0x66 : 0x63),
	    a >> 16, a & 65535, data, 4));
	if (!write)
		*v = mt32(data);
	return 0;
}

static inline int
mt_identify(struct mt_bus *b, uint32_t *chip, uint32_t *rev)
{
	uint32_t c, r;
	TRY(mt_reg(b, 0, 0, 0x70010200, chip));
	TRY(mt_reg(b, 0, 0, 0x70010204, rev));
	TRY(mt_reg(b, 0, 0, 0x70010200, &c));
	TRY(mt_reg(b, 0, 0, 0x70010204, &r));
	return c == *chip && r == *rev && r != 0xffffffffU &&
	    (c & 65535) == 0x7961 ? 0 : ENXIO;
}

static inline int
mt_write(struct mt_bus *b, uint32_t addr, uint32_t value)
{
	return mt_reg(b, 0, 1, addr, &value);
}

static inline int
mt_mod(struct mt_bus *b, int uhw, uint32_t a, uint32_t clear, uint32_t set)
{
	uint32_t v;
	TRY(mt_reg(b, uhw, 0, a, &v));
	if (v == 0xffffffffU)
		return EIO;
	v = (v & ~clear) | set;
	return mt_reg(b, uhw, 1, a, &v);
}

static inline int
mt_poll(struct mt_bus *b, int uhw, uint32_t a, uint32_t mask,
    uint32_t want, int count)
{
	uint32_t v;
	while (count-- > 0) {
		TRY(mt_reg(b, uhw, 0, a, &v));
		if (v != 0xffffffffU && (v & mask) == want)
			return 0;
		b->wait_ms(10);
	}
	return ETIMEDOUT;
}

static inline int
mt_power(struct mt_bus *b)
{
	uint32_t v;
	b->stage = "power";
	TRY(mt_reg(b, 0, 0, MT_MISC, &v));
	if (v == 0xffffffffU)
		return EIO;
	if (v & 3) {
		b->stage = "warm reset";
		TRY(mt_mod(b, 1, 0x74011890, 0x7003f0, 0));
		TRY(mt_mod(b, 1, 0x70002600, 0, 1));
		b->wait_ms(1);
		TRY(mt_mod(b, 1, 0x70002600, 1, 0));
		v = 0;
		TRY(mt_reg(b, 1, 1, 0x74000a24, &v));
		TRY(mt_poll(b, 1, 0x74000a20, 1<<22, 1<<22, 200));
	}
	b->stage = "MCU power";
	TRY(b->ctrl(b->cookie, 0x5f, 4, 0, 1, NULL, 0));
	return mt_poll(b, 0, MT_MISC, 1, 1, 50);
}

static inline int
mt_dma(struct mt_bus *b)
{
	static const uint8_t ring[] = {0,1,2,3,4,16,17};
	static const uint32_t map[] = {0x32013201,0x32013201,0x55555444,
	    0x55555444,0x76540132,0xfedcba98};
	unsigned i;
	b->stage = "USB DMA";
	for (i = 0; i < 7; i++) {
		uint32_t start = i < 5 ? 0x80+64*i : 0x280+64*(i-5);
		TRY(mt_mod(b, 0, 0x7c024600+4*ring[i], 0xffff00ff,
		    (start << 16) | 4));
	}
	TRY(mt_mod(b, 0, MT_GLO, 1<<27, 0x10200205));
	TRY(mt_mod(b, 0, 0x7c026010, 0xffff0000, 0xffe00000));
	TRY(mt_mod(b, 0, 0x7c02600c, 1<<16, 0));
	TRY(mt_mod(b, 0, 0x7c02601c, 0x0fff0fff, 1));
	for (i = 0; i < 16; i++)
		TRY(mt_write(b, 0x7c026020+4*i, i < 5 ? 0xfff0003 : 0));
	for (i = 0; i < 6; i++)
		TRY(mt_write(b, 0x7c026060+4*i, map[i]));
	TRY(mt_mod(b, 0, 0x54000120, 0, 2));
	/* One record per USB transaction, no RX aggregation. */
	TRY(mt_mod(b, 0, 0x74000018, 0x28ffff, 0xd40000));
	TRY(mt_mod(b, 0, 0x7400000c, 255, 0));
	TRY(mt_poll(b, 0, MT_GLO, 8, 0, 100));
	TRY(mt_mod(b, 0, MT_GLO, 4, 0));
	TRY(mt_mod(b, 0, 0x7c027030, 0, 64));
	TRY(mt_mod(b, 0, MT_GLO, 0, 4));
	TRY(mt_mod(b, 1, 0x74011890, 0x7003f0, 0));
	return mt_write(b, 0x41f23c, 0);
}

static inline int
mt_send(struct mt_bus *b, unsigned cmd, const void *data, size_t len)
{
	return b->msg(b->cookie, cmd, data, len, 1);
}

static inline int
mt_region_send(struct mt_bus *b, const struct mt_region *r)
{
	uint8_t req[12];
	size_t off, chunk;
	put32(req, r->addr);
	put32(req+4, r->len);
	put32(req+8, 0x80000000U);
	TRY(mt_send(b, r->addr == 0x900000 ? 5 : 1, req, sizeof(req)));
	for (off = 0; off < r->len; off += chunk) {
		chunk = r->len - off;
		if (chunk > 4096)
			chunk = 4096;
		TRY(b->msg(b->cookie, MT_SCATTER, r->data+off, chunk, 0));
	}
	return 0;
}

static inline int
mt_download(struct mt_bus *b, const struct mt_region r[5])
{
	uint8_t op[8] = {1};
	int err, release;
	unsigned i;

	b->stage = "patch semaphore";
	TRY(mt_send(b, MT_SEM, op, 4));
	if (b->status == 2) {
		b->stage = "ROM patch";
		op[0] = 0;
		err = mt_region_send(b, &r[0]);
		if (!err) {
			err = mt_send(b, MT_FINISH, op, 4);
			if (!err && b->status)
				err = EIO;
		}
		release = mt_send(b, MT_SEM, op, 4);
		if (err || release || b->status != 3)
			return err ? err : EIO;
	} else if (b->status != 1)
		return EBUSY;

	b->stage = "RAM transfer";
	for (i = 1; i <= 4; i++)
		TRY(mt_region_send(b, &r[i]));
	b->stage = "N9 ready";
	op[0] = 1;
	put32(op+4, r[1].addr);
	TRY(mt_send(b, 2, op, 8));
	return mt_poll(b, 0, MT_MISC, 3, 3, 150);
}

static inline int
mt_boot(struct mt_bus *b, const struct mt_region r[5])
{
	int err, clear;
	uint8_t efuse[4] = {0,1,0,0};
	uint8_t rts[12] = {1,0,0,0,0x2b,9,0,0,2};

	TRY(mt_dma(b));
	TRY(mt_mod(b, 0, MT_QSEL, 0, 8));
	err = mt_download(b, r);
	if (!err) {
		b->stage = "NIC capabilities";
		err = mt_send(b, MT_CAP, NULL, 0);
	}
	clear = mt_mod(b, 0, MT_QSEL, 8, 0);
	if (err || clear)
		return err ? err : clear;
	b->stage = "factory calibration";
	TRY(mt_send(b, MT_EXT(0x21), efuse, 4));
	b->stage = "MAC setup";
	TRY(mt_mod(b, 0, 0x820cd004, 0xfff8, 1536<<3));
	TRY(mt_mod(b, 0, 0x820cd000, 0x88000, 0));
	TRY(mt_mod(b, 0, 0x820e7000, 0x80fff8, 1536<<3));
	TRY(mt_mod(b, 0, 0x820f7000, 0x80fff8, 1536<<3));
	return mt_send(b, MT_EXT(0x3e), rts, sizeof(rts));
}
#endif
