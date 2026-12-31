/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef MT7921U_STA_H
#define MT7921U_STA_H
#include "mt7921u_hw.h"

#define MT_VIF 19
#define MT_PEER 1
#define MT_NCHAN 11

static inline void
mt_tlv(uint8_t *p, unsigned tag, unsigned len)
{
	put16(p, tag);
	put16(p+2, len);
}

static inline int
mt_bss(struct mt_bus *b, const uint8_t *ap, unsigned interval, int active)
{
	uint8_t msg[44] = {0};
	uint8_t *t = msg + 4;
	mt_tlv(t, 0, 32);
	t[4] = active;
	put32(t+8, 0x10001); /* infrastructure station */
	t[12] = ap == NULL;
	if (ap)
		memcpy(t+14, ap, 6);
	put16(t+20, ap ? MT_PEER : MT_VIF);
	put16(t+22, interval);
	t[24] = 1;
	t[25] = 6; /* b/g */
	put16(t+26, ap ? MT_PEER : MT_VIF);
	put16(t+28, 3);
	mt_tlv(t+32, 15, 8); /* no QoS */
	return mt_send(b, MT_UNI | 2, msg, ap ? sizeof(msg) : 36);
}

static inline int
mt_station(struct mt_bus *b, const uint8_t *addr, unsigned aid, int enable)
{
	uint8_t msg[120] = {0};
	uint8_t *t = msg+8;

	msg[1] = MT_PEER;
	msg[2] = enable ? 5 : 2;
	msg[4] = 1;
	mt_tlv(t, 0, 20); /* station basic */
	put32(t+4, 0x10002);
	t[8] = enable ? 2 : 0;
	put16(t+10, aid);
	memcpy(t+12, addr, 6);
	t[18] = enable && !aid ? 3 : 1;
	t += 20;
	if (enable) {
		mt_tlv(t, 0x15, 12); /* PHY */
		put16(t+4, 0xf);
		t[6] = 3;
		t[9] = 100;
		t += 12;
		mt_tlv(t, 1, 16); /* legacy CCK and OFDM */
		put16(t+4, 0x3fcf);
		t += 16;
		mt_tlv(t, 7, 12);
		t[8] = aid ? 2 : 0;
		t += 12;
	}
	mt_tlv(t, 13, enable ? 52 : 12); /* nested wireless table */
	t[4] = MT_PEER;
	t[5] = 1;
	t[6] = enable ? 3 : 0;
	t += 12;
	if (enable) {
		mt_tlv(t, 0, 20);
		memcpy(t+4, addr, 6);
		put16(t+16, aid);
		t += 20;
		mt_tlv(t, 1, 12);
		t[5] = t[6] = t[7] = 1;
		t += 12;
		mt_tlv(t, 6, 8);
		t[4] = t[6] = 1; /* to DS, retain native 802.11 frames */
		t += 8;
	}
	return mt_send(b, MT_UNI | 3, msg, t-msg);
}

/* Conservative 2.4 GHz timing, long slots. Restore arbitration even
 * on a failed access. The USB round trip exceeds the required settle time. */
static inline int
mt_timing(struct mt_bus *b)
{
	int err, restore;
	TRY(mt_mod(b, 0, 0x820e3080, 0, 0x300));
	err = mt_write(b, 0x820e4090, (48 << 16) | 231);
	if (!err)
		err = mt_write(b, 0x820e4094, (28 << 16) | 60);
	if (!err)
		err = mt_write(b, 0x820e40a4, (20 << 24) | (10 << 16) | (2 << 10) | 360);
	if (!err)
		err = mt_mod(b, 0, 0x820e2084, 0x3fff, 3);
	restore = mt_mod(b, 0, 0x820e3080, 0x300, 0);
	return err ? err : restore;
}

static inline int
mt_channel(struct mt_bus *b, unsigned channel, int scan)
{
	uint8_t c[76] = {0}, rlm[20] = {0}, filter[68] = {0};
	if (channel < 1 || channel > MT_NCHAN || !b->streams || b->streams > 2)
		return EINVAL;
	b->stage = "channel";
	c[0] = c[1] = channel;
	c[3] = b->streams;
	c[4] = (1 << b->streams) - 1;
	TRY(mt_send(b, MT_EXT(0x4e), c, sizeof(c)));
	c[4] = b->streams;
	c[5] = scan ? 9 : 0;
	TRY(mt_send(b, MT_EXT(8), c, sizeof(c)));
	if (!scan) {
		mt_tlv(rlm+4, 2, 16);
		rlm[8] = rlm[9] = channel;
		rlm[12] = b->streams;
		rlm[13] = (1 << b->streams) - 1;
		TRY(mt_send(b, MT_UNI | 2, rlm, sizeof(rlm)));
	}
	TRY(mt_timing(b));
	/* Let the firmware admit other BSS traffic only while scanning. */
	filter[4] = 1;
	put32(filter+8, scan ? 0x80000040U : 0x80000000U);
	TRY(b->msg(b->cookie, MT_CE | 0x0a, filter, sizeof(filter), 0));
	if (!scan)
		return 0;
	/* Firmware handles beacon suppression separately from OTHER_BSS.
	 * Mode 2 updates individual RFCR bits. Clear DROP_OTHER_BEACON. */
	memset(filter, 0, sizeof(filter));
	filter[4] = 2;
	put32(filter+12, 1U << 11);
	filter[16] = 2;
	return b->msg(b->cookie, MT_CE | 0x0a, filter, sizeof(filter), 0);
}

/* MT7961 v1 scan command. Keep firmware and net80211 on the same
 * channel so the scan cache can validate the DS channel element. */
#define MT_SCAN_SIZE 1186
static inline int
mt_scan_request(struct mt_bus *b, uint8_t seq, unsigned ch)
{
	uint8_t r[MT_SCAN_SIZE] = {0};
	if (!seq || seq > 127 || !ch || ch > MT_NCHAN)
		return EINVAL;
	b->stage = "passive firmware scan";
	r[0] = seq;
	r[3] = 1; /* wildcard, passive, no injected SSID */
	r[7] = 1;
	put16(r+154, 120);
	put16(r+156, 300);
	r[158] = 4; /* explicit channel list */
	r[159] = 1;
	r[160] = 1; /* 2.4 GHz */
	r[161] = ch;
	put16(r+828, 120);
	memset(r+1110, 0xff, 6);
	return b->msg(b->cookie, MT_CE | 3, r, sizeof(r), 0);
}

static inline int
mt_radio(struct mt_bus *b, int on)
{
	uint8_t enable[4] = {0}, dev[16] = {0}, edca[44] = {0};
	uint8_t domain[12+8*MT_NCHAN] = {'U','S',0,0,1,1,1,0,MT_NCHAN};
	uint8_t power[44+4*162], abort_pm[4] = {0};
	unsigned ch, i, count;
	b->stage = "station setup";
	mt_tlv(dev+4, 0, 12);
	memcpy(dev+10, b->mac, 6);
	if (!on) {
		TRY(mt_bss(b, NULL, 0, 0));
		TRY(mt_send(b, MT_UNI | 1, dev, sizeof(dev)));
		return mt_send(b, MT_EXT(0x46), enable, 4);
	}
	enable[0] = dev[8] = 1;
	TRY(mt_send(b, MT_EXT(0x46), enable, 4));
	for (i = 0; i < MT_NCHAN; i++)
		put16(domain+12+8*i, i+1);
	TRY(b->msg(b->cookie, MT_CE | 15, domain, sizeof(domain), 0));
	/* US test profile, 20 MHz, request a 10 dBm ceiling in half-dBm. */
	for (ch = 1; ch <= MT_NCHAN; ch += count) {
		count = MT_NCHAN - ch + 1;
		if (count > 4)
			count = 4;
		memset(power, 0, 44);
		power[4] = count;
		power[5] = 1;
		power[6] = (ch + count > MT_NCHAN);
		memcpy(power+8, "US", 2);
		for (i = 0; i < count; i++) {
			power[44+162*i] = ch+i;
			memset(power+45+162*i, 20, 161);
		}
		TRY(b->msg(b->cookie, MT_CE | 0x5d, power, 44+162*count, 0));
	}
	TRY(mt_send(b, MT_UNI | 1, dev, sizeof(dev)));
	TRY(mt_bss(b, NULL, 0, 1));
	/* Leave firmware BSS power management before host scanning. */
	TRY(b->msg(b->cookie, MT_CE | 0x17, abort_pm, sizeof(abort_pm), 0));
	for (i = 0; i < 4; i++) {
		put16(edca+10*i, 5);
		put16(edca+10*i+2, 10);
		put16(edca+10*i+6, 2);
	}
	return b->msg(b->cookie, MT_CE | 0x1d, edca, sizeof(edca), 0);
}

/* Caller has placed the MPDU at offset 68. Use the lowest CCK rate.
 * No hardware key or header conversion. Preserve the host sequence. */
static inline size_t
mt_txdesc(uint8_t *buf, size_t len, int peer)
{
	uint8_t *d = buf+4, *f = d+64;
	unsigned fc, mc, type, st, total;
	if (len < 24 || len > MT_BUF-76)
		return 0;
	fc = f[0];
	mc = f[4] & 1;
	type = (fc >> 2) & 3;
	st = fc >> 4;
	if (type != 0 && type != 2)
		return 0;
	total = 72 + ((len+3) & ~3U);
	memset(buf, 0, 68);
	memset(f+len, 0, total-68-len);
	put32(buf, len+64);
	put32(d, 0x02800000U | (len+64));
	put32(d+4, 0x80026000U | (peer ? MT_PEER : MT_VIF));
	put32(d+8, 0x80002000U | mc<<10 | type<<4 | st);
	put32(d+12, 0x90007800U | ((uint32_t)(mt16(f+22)>>4)<<16) | mc);
	put32(d+24, 4);
	put32(d+32, type<<4 | st);
	return total;
}
#endif
