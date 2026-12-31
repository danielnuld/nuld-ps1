#include "usb.h"
typedef unsigned char u8; typedef unsigned int u32;
#ifdef USB_TEST
u32 ohci_get(int r); void ohci_set(int r, u32 v); u32 usb_clock(void);
#define GET(r) ohci_get(r)
#define SET(r, v) ohci_set(r, v)
#define now usb_clock
#define LE(x) (x)
#define SYNC() ((void)0)
#define FORGET(p, n) ((void)0)
#define DMA_ON() ((void)0)
#define ADDR(p) ((u32)(unsigned long)(p))
#else
static inline void SYNC(void) { __asm__ volatile("eieio; sync" ::: "memory"); }
#define GET(r) (*(volatile u32 *)(0x1F801600 + (r)))
static void SET(int r, u32 v) { SYNC(), GET(r) = v, SYNC(); }
#define DPCR2 (*(volatile u32 *)0x1F801570)
static void DMA_ON(void) { DPCR2 = (DPCR2 & 0xF0FFFFFF) | 0x0B000000, SYNC(); }
#define LE(x) __builtin_bswap32(x)
#define FORGET(p, n) ((void (*)(u32, u32))0xA03010)((u32)(p), n) // what the cache holds of it. The memory is write-through: nothing of ours is lost
#define ADDR(p) ((u32)(p))
static u32 now(void) { u32 t; __asm__ volatile("mfspr %0,268" : "=r"(t)); return t; }
#endif
#ifndef BIG
#define BIG __attribute__((section(".big,\"aw\",@nobits#")))
#endif
#define MS 442368u
usb_info usb;
typedef struct { volatile u32 w[4]; } quad;
static struct { u8 hcca[256]; quad ed[4][2], td[8]; volatile u8 cbw[32], csw[32], buf[256], setup[32]; } m __attribute__((aligned(256))) BIG; // each on its own cache lines: ed[0] control, [1] out, [2] in
static u32 since, tag, len, err; static int st, tries, port, mps, nin, in_t, out_t, iface;

static void td(quad *t, u32 kind, volatile void *b, u32 n) // kind: 0 setup, 1 out, 2 in; + 8: no toggle of its own; + 4: DATA1
{
	t->w[0] = LE(0xF0E00000 | (kind & 3) << 19 | (kind & 8 ? 0 : 2u << 24 | (kind & 4) << 22));
	t->w[1] = LE(n ? ADDR(b) : 0), t->w[2] = LE(ADDR(t + 1)), t->w[3] = LE(n ? ADDR(b) + n - 1 : 0);
}
static void ed(int i, u32 flags, quad *first, quad *end, u32 carry) { quad *e = m.ed[i]; e->w[0] = LE(1 << 14), e->w[3] = LE(i == 1 ? ADDR(m.ed[2]) : 0), e->w[2] = LE(ADDR(first) | carry << 1), e->w[1] = LE(ADDR(end)); SYNC(); e->w[0] = LE(flags); SYNC(); }
static int empty(int i) // the list of an endpoint: 1 = all of it went through, 0 = not yet, -1 = it stopped
{
	u32 h;
	FORGET(m.ed[i], 32);
	h = LE(m.ed[i]->w[2]);
	if (h & 1) { FORGET(m.td, sizeof m.td); return -1; }
	return (h & ~15u) == LE(m.ed[i]->w[1]);
}
static int control(int addr, u32 a, u32 b, volatile u8 *data) // the 8 bytes of the request. Waits: a stick answers in a few ms
{
	int i, n = b >> 16, in = a >> 7 & 1, k = 1; u32 t = now();
	for (i = 0; i < 4; i++) m.setup[i] = a >> i * 8, m.setup[4 + i] = b >> i * 8;
	td(m.td, 0, m.setup, 8);
	if (n) td(m.td + k++, (in ? 2 : 1) | 4, data, n);
	td(m.td + k++, (in ? 1 : 2) | 4, 0, 0);
	ed(0, addr | mps << 16, m.td, m.td + k, 0);
	SET(8, 2); // the control list has work
	while (!(i = empty(0))) if (now() - t > 500 * MS) break;
	if (i != 1) m.ed[0]->w[0] = LE(1 << 14), SYNC(), usb.last = 0x100 | (LE(m.td[0].w[0]) >> 28) << 4 | (i < 0);
	if (n && in) FORGET(data, n);
	return i == 1;
}
static void quiet(void) { SET(4, 0); since = now(); }

// ---- the stick's commands: 31 bytes out, the data, 13 bytes in
static void send(int write, const u8 *c, u32 n, volatile u8 *b)
{
	quad *t = m.td + 3; int i, k; u32 p;
	for (i = 0; i < 31; i++) m.cbw[i] = 0;
	m.cbw[0] = 'U', m.cbw[1] = 'S', m.cbw[2] = 'B', m.cbw[3] = 'C', m.cbw[4] = ++tag, m.cbw[5] = tag >> 8;
	for (i = 0; i < 4; i++) m.cbw[8 + i] = n >> i * 8;
	m.cbw[12] = write ? 0 : 0x80, m.cbw[14] = c[0] < 0x20 ? 6 : 10;
	for (i = 0; i < 10; i++) m.cbw[15 + i] = c[i];
	m.csw[0] = 0, len = n;
	td(m.td, 1 | 8, m.cbw, 31), k = 1;
	if (write && n) td(m.td + k++, 1 | 8, b, n); // out: td 0 to 2. In: from 3 on
	for (p = 0; !write && p < n; p += 4096) td(t++, 2 | 8, b + p, n - p < 4096 ? n - p : 4096);
	td(t++, 2 | 8, m.csw, 13);
	SYNC();
	ed(2, 1 | (usb.ep >> 8) << 7 | 2 << 11 | 64 << 16, m.td + 3, t, in_t);
	ed(1, 1 | (usb.ep & 15) << 7 | 1 << 11 | 64 << 16, m.td, m.td + k, out_t);
	SET(8, 4), since = now(), nin = 1;
}
int usb_done(void)
{
	int i, o; u32 h;
	if (!nin) return -1;
	i = empty(2), o = empty(1);
	if (i == 1 && o == 1) {
		nin = 0, in_t = LE(m.ed[2]->w[2]) >> 1 & 1, out_t = LE(m.ed[1]->w[2]) >> 1 & 1;
		FORGET(m.csw, 32);
		for (h = i = 0; i < 4; i++) h |= m.csw[8 + i];
		if (m.csw[0] == 'U' && m.csw[3] == 'S' && m.csw[4] == (u8)tag && !m.csw[12] && !h) return 1;
		usb.last = 0x200 | m.csw[12], err = m.csw[0] == 'U' && m.csw[4] == (u8)tag && m.csw[12] == 1; // it refused, and says why if asked
		return -1;
	}
	if (i >= 0 && o >= 0 && now() - since < 1500 * MS) return 0;
	usb.last = 0x300 | (i < 0) << 4 | (o < 0), err = 0, nin = 0, m.ed[1]->w[0] = m.ed[2]->w[0] = LE(1 << 14); SYNC();
	return -1;
}
int usb_go(int write, u32 lba, int n, u8 *b)
{
	u8 c[10] = {write ? 0x2A : 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, 0, n, 0};
	if (nin) return 0;
	if (!write) FORGET(b, n * 512);
	SYNC(), send(write, c, n * 512, b);
	return 1;
}
int usb_wait(int write, u32 lba, int n, u8 *b)
{
	int r;
	if (!usb_go(write, lba, n, b)) return 0;
	while (!(r = usb_done())) {}
	if (r == 1 && !write) FORGET(b, n * 512);
	return r == 1;
}
static int small(u8 c, int n) // a short command that reads n bytes into buf
{
	u8 q[10] = {c, 0, 0, 0, c == 3 ? 18 : 0, 0, 0, 0, 0, 0}; int r;
	send(0, q, n, m.buf);
	while (!(r = usb_done())) {}
	FORGET(m.buf, 256);
	return r == 1;
}
static u32 be(volatile u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
#define PORT (0x54 + port * 4)
static int fail(int n) { quiet(), usb.fails++; return -n; }
int usb_init(int again)
{
	u32 e = now() - since; int i, n, ok;
	if (!again) st = 0, port = 1, nin = 0;
	usb.step = st;
	switch (st) {
	case 0:
		DMA_ON(), SET(0x14, 0xFFFFFFFF), quiet(), tries = 0;
		break;
	case 1: // a fresh controller
		if (e < 20 * MS) return 0;
		SET(8, 1);
		for (since = now(); GET(8) & 1;) if (now() - since > MS) return fail(1);
		for (i = 0; i < 256; i++) m.hcca[i] = 0;
		for (i = 0; i < 3; i++) ed(i, 1 << 14, 0, 0, 0);
		SET(0x18, ADDR(m.hcca)), SET(0x20, ADDR(m.ed[0])), SET(0x28, ADDR(m.ed[1])), SET(0x34, 0xA7782EDF), SET(0x40, 0x2A2F), SET(0x44, 0x628);
		SET(4, 0xB3), SET(0x50, 0x10000), since = now();
		break;
	case 2: // power, and the first port with something in it
		if (e < 150 * MS) return 0;
		while (port >= 0 && !(GET(PORT) & 1)) port--;
		if (port < 0) return fail(2);
		usb.port = port + 1, SET(PORT, 0x10), since = now();
		break;
	case 3:
		if (GET(PORT) & 0x10 && e < 200 * MS) return 0;
		SET(PORT, 0x1F0000), since = now();
		if ((GET(PORT) & 0x203) != 3) goto other; // gone, or a slow one: a keyboard
		break;
	case 4:
		if (e < 20 * MS) return 0;
		mps = 8, in_t = out_t = 0;
		if (!control(0, 0x01000680, 8 << 16, m.buf)) goto retry;
		mps = m.buf[7];
		if (mps != 8 && mps != 16 && mps != 32 && mps != 64) goto retry;
		if (!control(0, 0x00010500, 0, 0)) goto retry;
		since = now();
		break;
	case 5: // what it is
		if (e < 10 * MS) return 0;
		if (!control(1, 0x01000680, 18 << 16, m.buf)) goto retry;
		usb.id = (m.buf[8] | m.buf[9] << 8) << 16 | m.buf[10] | m.buf[11] << 8;
		if (!control(1, 0x02000680, 9 << 16, m.buf)) goto retry;
		n = m.buf[2] | m.buf[3] << 8;
		if (n > 255) n = 255;
		if (!control(1, 0x02000680, (u32)n << 16, m.buf)) goto retry;
		for (i = ok = 0, usb.ep = 0; i + 2 <= n && m.buf[i] >= 2; i += m.buf[i]) {
			if (m.buf[i + 1] == 4 && i + 9 <= n) { if (usb.ep >> 8 && usb.ep & 15) break; usb.ep = 0, ok = m.buf[i + 5] == 8 && m.buf[i + 7] == 0x50, iface = m.buf[i + 2]; }
			if (m.buf[i + 1] == 5 && i + 7 <= n && ok && (m.buf[i + 3] & 3) == 2) { if (m.buf[i + 2] & 0x80) usb.ep |= (m.buf[i + 2] & 15) << 8; else usb.ep |= m.buf[i + 2] & 15; }
		}
		if (!(usb.ep >> 8) || !(usb.ep & 15)) goto other;
		if (!control(1, 0x00000900 | (u32)m.buf[5] << 16, 0, 0)) goto retry;
		tries = 0, since = now();
		break;
	case 6: // a stick refuses the first commands: asking why settles it
		if (e < 20 * MS) return 0;
		if (!small(0, 0)) {
			if (!err) goto retry;
			if (small(3, 18)) usb.sense = m.buf[2] << 16 | m.buf[12] << 8 | m.buf[13];
			else if (!err) goto retry;
			since = now();
			if (++tries < 750) return 0; // 15 s: a hard disk has to spin up
			goto other;
		}
		if (!small(0x25, 8) || be(m.buf + 4) != 512) goto other;
		usb.sectors = be(m.buf) + 1;
		return st = 7, usb.step = 7, 1;
	default: return 1;
	}
	st++;
	return 0;
retry: // the port again, three times
	usb.fails++;
	if (++tries < 3) { SET(PORT, 0x10), since = now(), st = 3; return 0; }
other: // not a stick: the other port
	SET(PORT, 1), tries = 0, usb.fails++; // off
	if (--port < 0) return fail(st + 1);
	st = 2, since = now() - 150 * MS;
	return 0;
}
