// runs on the PowerPC of a SCPH-75000+: a CD drive for the PS1 made of an image on the SD card (MX4SIO, slot 2). RAM only: gone at power off.
// Hook points as documented by PPC-Monitor (MIT) and checked against a v2.20 ROM. Nothing is ever written to the card.
#include "rep.h"
#include "cd.h"
#include "exfat.h"
#include "cue.h"
#include "mc.h"
#include "usb.h"
// what to play: whoever loads this finds the mark in the image and fills it in
static const volatile struct { char mark[12]; unsigned char dev, pad[3]; char want[176]; } ask __attribute__((aligned(4))) = {"NULD-PS1-ASK",
#ifdef USB
	1
#endif
};
#define DEV ask.dev // 1 = on a USB disk, 0 = on an SD card in slot 2
typedef unsigned char u8;
#define BIG __attribute__((section(".big,\"aw\",@nobits#"))) // buffers, apart from the small state
// A00000h and the RAM of the PS1 are write-through (TLB 22 and 30 to 37 of the boot code): what is written is in memory at once, and the dccci the ROM does on every DMA loses nothing.
#define SEND(at, len) ((void (*)(u32r, u32r))0xA03044)((u32r)(at), len) // dcbst over a range, the ROM's own
extern char _state[], _small[], _bss[], _end[];
static void leave(void) { __asm__ volatile("sync"); }
#define V(a) (*(volatile u32r *)(a))
#define R (*(volatile rep_t *)REP_AT)
#define SIO(x) V(0x1F808200 + (x))
#define AddEvent(cycles, f, arg) ((void *(*)(u32r, void (*)(u32r), u32r))0xA04FF4)(cycles, f, arg)
#define GetMipsClock() ((u32r (*)(void))0xA05480)()
#define IntcAssertRequest(n) ((void (*)(int))0xA06D04)(n)
#define DmacScheduleTransfer(ch, n) ((void (*)(int, int))0xA08040)(ch, n)
#define DmacRegisterHandler(ch, start, exec) ((void (*)(int, void *, void *))0xA080E8)(ch, start, exec)
#define MemMapHardware(at, len, rd, wr) ((void (*)(u32r, u32r, void *, void *))0xA069A4)(at, len, rd, wr)
#define PERIOD 12000 // cycles of the PS1 between ticks: 354 us. One tick moves 256 bytes at most
static void mark(u32r m) { R.mark = m; __asm__ volatile("dcbf 0,%0; sync" ::"r"(&R.reads)); __asm__ volatile("dcbf 0,%0; sync" ::"r"(&R.mark)); }
static void publish(void) { u32r a; for (a = REP_AT; a < REP_AT + sizeof(rep_t) + 32; a += 32) __asm__ volatile("dcbf 0,%0; sync" ::"r"(a)); }
static u32r now(void) { u32r t; __asm__ volatile("mfspr %0,268" : "=r"(t)); return t; }

// ---- the SIO2 and the card
static u8 rv[256]; static unsigned short ct[256];
#define SYNC() __asm__ volatile("eieio; sync" ::: "memory")
// The PowerPC may run a load before an earlier store reaches the SIO2: without the barriers "finished" can be the last transfer's, and reading its empty FIFO never ends.
static void begin(const u8 *tx, int nt, int nr) // one PIO transfer on slot 2
{
	int i;
	SIO(0x68) = 0xBC; SYNC();
	SIO(0x80) = SIO(0x80); SYNC();
	for (i = 0; i < 20 && SIO(0x6C) & 1 << 12; i++) SYNC();
	SIO(0) = 3 | 1 << 6 | nt << 8 | nr << 18 | 1 << 30;
	SIO(4) = 0;
	for (i = 0; i < nt; i++) *(volatile u8 *)0x1F808260 = rv[tx[i]];
	SYNC();
	SIO(0x68) = SIO(0x68) | 1; SYNC();
	(void)SIO(0x68); SYNC(); // the start has arrived
}
static int end(u8 *rx, int nr) // 0 = the SIO2 never finished
{
	int i;
	u32r n = 0, t = now(), e;
	while (!(SIO(0x6C) & 1 << 12)) if (++n > 200000) return 0;
	SYNC();
	e = now(), R.part[4] += (e - t) >> 4;
	for (i = 0; i < nr; i++) rx[i] = rv[*(volatile u8 *)0x1F808264];
	R.part[5] += (now() - e) >> 4;
	return 1;
}
static int xfer(const u8 *tx, int nt, u8 *rx, int nr) { begin(tx, nt, nr); return end(rx, nr); }
static u8 crc7(const u8 *p, int n) { u8 c = 0, b; int i; while (n--) for (b = *p++, i = 0; i < 8; i++, b <<= 1) c = c << 1 ^ ((b ^ c) & 0x80 ? 0x12 : 0); return c | 1; }
static u32r wait(u8 idle, int n) // the first byte that is not idle; 1FFh none, 2FFh a stuck SIO2
{
	u8 r;
	while (n--) { if (!xfer(0, 0, &r, 1)) return 0x2FF; if (r != idle) return r; }
	return 0x1FF;
}
static u32r cmd(u8 c, u32r a) // the R1 answer
{
	u8 p[7] = {0xFF, c | 0x40, a >> 24, a >> 16, a >> 8, a, 0};
	p[6] = crc7(p + 1, 5);
	return xfer(p, 7, 0, 0) ? wait(0xFF, 64) : 0x2FF;
}
static u32r keep[3];
static void clock(int div) { SIO(0x58) = 5 | 5 << 8 | (u32r)div << 16 | (u32r)div << 24; SIO(0x5C) = 0x12C; SYNC(); }
static void give(void);
// 256 bytes take 85 us to arrive: the PS1 runs meanwhile, and whoever wants the wires next collects them first
static u8 *fly;
static void finish(void) { if (fly) end(fly, 256), fly = 0, give(); }
static void take(void) { finish(), keep[0] = SIO(0x58), keep[1] = SIO(0x5C), keep[2] = SIO(0x68), clock(2); }
static void give(void) { SIO(0x58) = keep[0], SIO(0x5C) = keep[1], SIO(0x68) = (keep[2] & ~1) | 0xC; SYNC(); } // the port as it was
static int byte_addr; // an old card, addressed in bytes
static int card(void) // 0 = ready, or the step that failed
{
	static const u8 ff[10] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
	u8 e[4];
	u32r i, k = 1;
	int r = 0;
	if (DEV) { while (!(r = usb_init(usb.step != 99))) {} return r == 1 ? 0 : -r; }
	take(), clock(0x78); // 400 kHz
	xfer(ff, 10, 0, 0);
	for (i = 0; i < 20 && k; i++) k = cmd(0, 0) == 1 ? 0 : 1;
	if (k) r = 1;
	else {
		cmd(8, 0x1AA), xfer(0, 0, e, 4);
		for (i = 0, k = 1; i < 4000 && k == 1; i++) { if (cmd(55, 0) > 1) break; k = cmd(41, 0x40000000); }
		if (k) r = 2;
		else if (cmd(58, 0)) r = 3;
		else xfer(0, 0, e, 4), byte_addr = !(e[0] & 0x40);
	}
	give();
	return r;
}
static int crc_ok(const u8 *a, const u8 *b, const volatile u8 *x) // x volatile: the console boots with misaligned accesses forbidden (CCR0 E140h), and the compiler would read both bytes at once. 256 + 256 bytes and their CRC
{
	u32r c = 0, t = now(); int i;
	for (i = 0; i < 256; i++) c = (c << 8 ^ ct[(c >> 8 ^ a[i]) & 255]) & 0xFFFF;
	for (i = 0; i < 256; i++) c = (c << 8 ^ ct[(c >> 8 ^ b[i]) & 255]) & 0xFFFF;
	R.part[6] += (now() - t) >> 4;
	return c == (u32r)(x[0] << 8 | x[1]);
}
static int one(u32r lba, u8 *b) // a sector at once, for finding the image before the PS1 starts
{
	u8 x[3];
	int t, r = 0;
	R.reads++, R.lba = lba, mark(1);
	if (DEV) return usb_wait(0, lba, 1, b) || (usb.step = 99, !card() && usb_wait(0, lba, 1, b));
	take();
	for (t = 0; t < 3 && !r; t++) if (!cmd(17, byte_addr ? lba * 512 : lba) && wait(0xFF, 20000) == 0xFE) xfer(0, 0, b, 256), xfer(0, 0, b + 256, 256), xfer(0, 0, x, 3), r = crc_ok(b, b + 256, x);
	give();
	mark(r ? 3 : 4);
	return r;
}

// ---- the image, read ahead a little on every tick
#define NB 128 // sectors of 512 in the ring
enum { SHUT, TOKEN, HALF, REST, SUM };
static ex_file D[4] BIG, X BIG, M BIG; static int nd, cur; // the game's discs; X: the memory card a second disc does not have. ponytail: 4 discs, the most a game sold in the West has
#define F D[cur]
static u8 ring[NB * 512] BIG;
static u32r lo, hi, left; static int st, polls, sel;
static void shut(void) // CMD12: the card stops sending
{
	static const u8 c[7] = {0xFF, 0x4C, 0, 0, 0, 0, 0x61};
	u8 r;
	if (st == SHUT) return;
	xfer(c, 7, 0, 0), xfer(0, 0, &r, 1), wait(0xFF, 16), wait(0, 2000);
	st = SHUT;
}
// ---- what the game saves goes to its own file on the card, over sectors that were already the file's
static int put512(u32r lba, const u8 *d) // 1 = the card took it, and is now writing
{
	static const u8 token[2] = {0xFF, 0xFE};
	u32r c = 0, i; u8 x[2];
	for (i = 0; i < 512; i++) c = (c << 8 ^ ct[(c >> 8 ^ d[i]) & 255]) & 0xFFFF;
	x[0] = c >> 8, x[1] = c;
	if (cmd(24, byte_addr ? lba * 512 : lba)) return 0;
	return xfer(token, 2, 0, 0) && xfer(d, 256, 0, 0) && xfer(d + 256, 256, 0, 0) && xfer(x, 2, 0, 0) && (wait(0xFF, 8) & 0x11F) == 5;
}
static int save(void) // 1 = this tick was for saving
{
	static int at = -1, polls; static u32r rest;
	u32r run, s; int i; u8 r = 0;
	if (at < 0) {
		if (R.save != 1 || R.ticks < rest) return 0;
		for (i = 0; i < 256 && !(mc_dirty[i / 32] >> (i & 31) & 1); i++);
		if (i == 256) return 0;
		take(), shut();
		at = i, polls = 0, mc_dirty[i / 32] &= ~(1u << (i & 31)); // before sending: the game may write there again meanwhile
		s = ex_map(&M, i, &run);
		if (!s || !put512(s, mc_data + i * 512)) goto bad;
	} else {
		take();
		for (i = 0; i < 8 && r != 0xFF; i++) if (!xfer(0, 0, &r, 1)) goto bad;
		if (r != 0xFF) { if (++polls > 4000) goto bad; give(); return 1; } // still writing: up to 1.5 s
		r = 0xFF;
		if (cmd(13, 0) || !xfer(0, 0, &r, 1) || r) goto bad;
		at = -1, R.saves++;
	}
	give();
	return 1;
bad:
	mc_dirty[at / 32] |= 1u << (at & 31), at = -1, R.unsaved++, rest = R.ticks + 500; // again in a while
	give();
	return 1;
}
static int air, drop, down; // USB: sectors on their way; nobody wants them any more; the stick has to start over
static void ustep(void) // the controller brings up to 8 KB on its own, straight into the ring
{
	static int at = -1; static u32r rest;
	int r, i; u32r n, s, run;
	if (down) {
		if (R.ticks < rest) return;
		if ((r = usb_init(down++ > 1)) == 1) down = 0;
		if (r < 0) R.sdfail++, down = 1, rest = R.ticks + 1500;
		return;
	}
	if (air || at >= 0) {
		if (!(r = usb_done())) return;
		if (at >= 0) { if (r == 1) R.saves++; else mc_dirty[at / 32] |= 1u << (at & 31), R.unsaved++; at = -1; }
		else if (r == 1 && !drop) ((void (*)(u32r, u32r))0xA03010)((u32r)(ring + hi % NB * 512), air * 512), hi += air;
		air = drop = 0;
		if (r < 0) { R.badcrc++, down = 1; return; }
	}
	if (R.save == 1) for (i = 0; i < 256; i++) if (mc_dirty[i / 32] >> (i & 31) & 1) {
		if (!(s = ex_map(&M, i, &run))) break;
		mc_dirty[i / 32] &= ~(1u << (i & 31)), at = i, usb_go(1, s, 1, mc_data + i * 512); // before sending: the game may write there again meanwhile
		return;
	}
	if (hi * 512 >= F.bytes || NB - (hi - lo) < USB_MAX || !(s = ex_map(&F, hi, &run))) return;
	n = NB - hi % NB; // to the end of the ring
	if (n > USB_MAX) n = USB_MAX;
	if (n > run) n = run;
	if (n > (F.bytes + 511) / 512 - hi) n = (F.bytes + 511) / 512 - hi;
	R.opens++, air = n, usb_go(0, s, n, ring + hi % NB * 512);
}
static void step(void) // one short move: two of them per 512 bytes
{
	u8 *b, r, x[2];
	int i;
	u32r s;
	if (save()) return;
	if (hi - lo >= NB || (st == SHUT && hi * 512 >= F.bytes)) return;
	take();
	b = ring + hi % NB * 512;
	switch (st) {
	case SHUT:
		if (!(s = ex_map(&F, hi, &left))) break;
		R.opens++;
		if (cmd(18, byte_addr ? s * 512 : s)) R.sdfail++, st = TOKEN, shut();
		else st = TOKEN, polls = 0;
		break;
	case SUM:
		xfer(0, 0, x, 2);
		if (!crc_ok(b, b + 256, x)) { R.badcrc++, shut(); break; }
		hi++, st = TOKEN, polls = 0;
		if (!--left || hi * 512 >= F.bytes) { shut(); break; }
		if (hi - lo >= NB) break;
		b = ring + hi % NB * 512; // and on to the next
	case TOKEN:
		for (i = 0; i < 12; i++) {
			if (!xfer(0, 0, &r, 1)) { R.sdfail++; break; }
			if (r == 0xFE) { st = HALF; break; }
			if (r != 0xFF || ++polls > 12 * 2000) { R.sdfail++, shut(); break; }
		}
		if (st != HALF) break;
	case HALF: begin(0, 0, 256), fly = b, st = REST; break;
	case REST: begin(0, 0, 256), fly = b + 256, st = SUM;
	}
	if (!fly) give();
	else if (sel) finish(); // a game that never lets go of a controller: do not leave it halfway
}
// The controllers and the SD share wires. While the PS1 has a controller or memory card selected, the SD waits.
// Slot 2 holds the SD itself: the PS1 may never select it, or what a game writes to its memory card 2 would reach the SD as commands.
static int held;
// Slot 1 has a memory card that is not there: a conversation that starts with 81h never reaches the wires. Any other is a controller's.
static struct { u8 on, first, out, rx, irq, gen; } P;
static u32r mct;
static u32r sent_at, asked; // when the last byte was written, and the PS1's cycles waited since
#define ANSWER 8000 // 18 us. A real card takes 37 or more, but the PS1 loses that much in our traps, and a frame has to fit in one picture
static u32r two, ctl; // slot 2 is chosen: the SD is there, so the wires are left alone and nothing answers. What the game wrote to the control register
static void ack(u32r gen) // the byte has gone through, and the card has answered
{
	if (gen >> 1 == P.gen && (P.on || two)) {
		u32r t = now() - sent_at, c;
		if (t + 500 < ANSWER) { // events count the PS1's cycles, and it may be running at a tenth of its speed: how fast is it now?
			c = asked * ((ANSWER - t) / 16) / (t / 16 + 1) + 8;
			if (c > 1400) c = 1400;
			asked += c, AddEvent(c, ack, gen);
			leave();
			return;
		}
		P.rx = 1;
		if (gen & 1 && *(volatile unsigned short *)0x1F80104A & 0x1000) P.irq = 1, IntcAssertRequest(7);
	}
	leave();
}
static u32r askt, asks; // since when the game waits for a byte
static void seen(u32r what) { R.port[R.ports++ % 12] = what; } // the last of what went through the port
// The in-game menu: the game's own reads of the controller tell what is pressed, and while it is open they say that nothing is. menu.c draws it.
static u32r mst, mrow, mdisc, m0; static u32r swal, kwas; static u32r us; // mst: rep.h, menu[0]. swal: until every button is let go
static u8 pn, pcmd, plow; // of a conversation with controller 1: bytes sent, the command, the first half of the buttons
#define COMBO ((u32r)ask.pad[0] << 8 | ask.pad[1])
static void show(void) { R.menu[0] = mst, R.menu[1] = mrow, R.menu[2] = nd << 16 | cur << 8 | mdisc; }
static void keys(u32r k) // every button held, as libpad numbers them
{
	u32r n = k & ~kwas; kwas = k;
	if (swal) { if (!k) swal = 0; return; }
	if (!mst) { if (COMBO && (k & COMBO) == COMBO) mst = swal = 1, mrow = 0, mdisc = cur; }
	else if (mst == 1) {
		if (n & 0x10) do mrow = (mrow + ROWS - 1) % ROWS; while (mrow == 1 && nd < 2);
		if (n & 0x40) do mrow = (mrow + 1) % ROWS; while (mrow == 1 && nd < 2);
		if (mrow == 1 && n & 0xA0) mdisc = (mdisc + (n & 0x20 ? 1 : nd - 1)) % nd;
		if (n & 0x2000 || (n & 0x4000 && (!mrow || (mrow == 1 && mdisc == (u32r)cur)))) mst = 0, swal = 1;
		else if (n & 0x4000) mst = mrow == 1 ? 2 : 3, m0 = us, swal = 1;
		if (mst == 2) cd_lid(1);
	}
	show();
}
static u32r pad(u32r v) // a byte the game takes from the controller
{
	if (pcmd != 0x42 || pn < 4) return v;
	if (pn == 4) plow = v; else if (pn == 5) keys(~(plow | v << 8) & 0xFFFF);
	if (!mst && !swal) return v;
	return (v & ~255u) | (pn < 6 ? 0xFF : 0x80); // nothing pressed, the sticks in the middle
}
static void siow(u32r a, u32r v, u32r size)
{
	int sh;
	finish();
	asks = 0;
	if (!R.nudged) seen((a & 15) << 24 | P.on << 20 | (v & 0xFFFF)); // kept as it was at the first rescue
	if (!(a & 15) && sel && P.first && R.save == 1) P.first = 0, P.on = (v & 255) == 0x81, R.talks += P.on, mct = now();
	if (!(a & 15) && (P.on || two)) {
		P.rx = 0;
		if (two) sh = 0, P.out = 0xFF; else sh = mc_byte(v, &P.out);
		sent_at = now(), asked = 150, AddEvent(150, ack, // the BIOS clears the last notice about 100 cycles after it writes
		          (u32r)P.gen << 1 | sh);
		leave();
		return;
	}
	if (!(a & 15) && sel) { if (pn < 255) pn++; if (pn == 1) pcmd = (v & 255) == 1; else if (pn == 2 && pcmd) pcmd = v; }
	sh = (a & 15) == 10 ? 0 : (a & 15) == 8 && size == 4 ? 16 : -1;
	if (sh >= 0) {
		int was = sel, w2 = two;
		two = v >> sh & 0x2000, ctl = v >> sh & 0xFFAF;
		sel = two ? 0 : v >> sh & 2, held = 0;
		if (v >> sh & 0x10) P.irq = 0;
		if (P.on && (!sel || v >> sh & 0x2040)) {
			u32r w = mc_where(), n = w >> 16 & 255, c = w >> 24, d = (now() - mct) / 442;
			if (d > R.mclong) R.mclong = d;
			if (n != (c == 'R' ? 140 : c == 'W' ? 138 : c == 'S' ? 10 : 2)) R.mcodd[R.odd < 3 ? R.odd : 3 + R.odd % 3] = w, R.odd++;
		}
		if (!(v >> sh & 2) || v >> sh & 0x40 || two != w2) P.on = 0, // not for 3013h after 3003h: that dropped the byte on its way
			 P.first = !!sel, P.gen++, mc_select(), pn = pcmd = 0;
		else if (!was) P.first = 1, pn = pcmd = 0;
		if (two) v &= ~(0xFFFFu << sh);
	}
	((void (*)(u32r, u32r, u32r))0xA0B12C)(a, v, size);
	leave();
}
static u32r late(u32r v) // Tekken 3 waits for a byte with no limit, interrupts closed: when none comes in 3 ms (the slowest takes 0.4) say one did, and it reads FF
{
	if (v & 2) { asks = 0; return v; }
	if (!asks++) askt = now();
	if (now() - askt < 1327000) return v;
	if (!R.nudged++) R.stuckat = V(0xBE0340), R.stuckp = R.ports, R.stucks = P.on << 28 | sel << 24 | (v & 0xFFFF);
	return v | 3;
}
static u32r sior(u32r a, u32r size)
{
	u32r v; finish();
	if (two && (a & 15) == 10) { leave(); return ctl; }
	if ((P.on || two) && !(a & 15)) { v = P.rx ? P.out : 0xFF, P.rx = 0; asks = 0; leave(); return v; }
	if ((P.on || two) && (a & 15) == 4) { v = 1 | P.rx << 1 | 4 | P.irq << 9; v = late(v); leave(); return v; }
	 v = ((u32r (*)(u32r, u32r))0xA0B0B8)(a, size);
	if ((a & 15) == 4) v = late(v); else if (!(a & 15)) { asks = 0; if (sel) v = pad(v); }
	leave(); return v; }
static int busy(void) { return sel && held < 300; } // ponytail: 0.1 s at most, for a game that never lets go
static int sector(cd_u32 l, cd_u8 *o)
{
	u32r p = l * 2352, a = p / 512, e = (p + 2352 + 511) / 512, i;
	if (DEV && (a < lo || a > hi)) drop = air, lo = hi = a;
	if (a < lo || a > hi) { if (busy()) return -1; take(), shut(), give(); lo = hi = a; }
	lo = a;
	if (hi < e) { R.late++; return -1; }
	for (i = 0; i < 2352; i++) o[i] = ring[(p + i) % (NB * 512)];
	R.sectors++;
	return 1;
}

// ---- the PS1's side
static void irq(int l) { if (l) R.irqs++, IntcAssertRequest(2); }
static void xa(const cd_u8 *s) { if (s) R.xas++, snd_xa(s); else snd_reset(); }
// voices 22 and 23 and the registers that start and stop them, while our music is on them: silent for the game, and out of its reach. Else, straight to the chip
static u32r spur(u32r a, u32r size)
{
	u32r v;
	if (size == 1) v = *(volatile u8 *)a; else if (size == 2) v = *(volatile unsigned short *)a; else v = *(volatile u32r *)a;
	SYNC();
	if (a < 0x1F801D80 && snd_on()) { if ((a & 15) == 12) v = size == 4 ? v & 0xFFFF0000 : 0; else if ((a & 14) == 12) v = 0; }
	return v;
}
static void spuw(u32r a, u32r v, u32r size)
{
	if (snd_on()) {
		if (a < 0x1F801D80) return;
		if (a == 0x1F801D8A || a == 0x1F801D8E) v &= ~0xC0;
		if (size == 4 && (a == 0x1F801D88 || a == 0x1F801D8C)) v &= ~0xC00000;
	}
	if (size == 1) *(volatile u8 *)a = v; else if (size == 2) *(volatile unsigned short *)a = v; else *(volatile u32r *)a = v;
	SYNC();
}
static void cdda(const cd_u8 *s) { R.xas++, snd_cdda(s); }
static cd_host H = {sector, irq, xa, 0, cdda};
static u32r toc[4][99] BIG; static int nt[4];
static void image(void) { H.sectors = F.bytes / 2352, H.toc = toc[cur], H.tracks = nt[cur]; }
#ifndef GAME
#define GAME 0
#endif
static u32r prm, tclk, tpart;
static void time(void) // the real clock, 442.4 MHz: a PS1 running from its ROM counts a tenth of its cycles, and the disc does not wait for it
{
	u32r t = now(), e;
	e = (t - tclk) + tpart, tclk = t, tpart = e % 442, R.us += e / 442;
	if (R.us >= 1000000) {
		static u32r c0, bad0, polls0; u32r c = GetMipsClock(), k = (c - c0) / 1000, b = R.badcrc - bad0, w = R.sec / 10;
		if (R.sec && w < 24) R.run[w] += k, R.bad[w] += b; // the first second has no beginning
		if (R.sec < 40) R.polled += R.polls - polls0;
		polls0 = R.polls;
		c0 = c, bad0 = R.badcrc, R.us -= 1000000, R.sec++;
	}
	us += e / 442;
	cd_tick(us);
}
static void ms(int n) { u32r t; while (n--) for (t = now(); now() - t < 442368;) {} }
#ifdef RESTART
static void note(int n) // how the drive's chip answers, left in the PS1's memory for the EE to pick up (menu.c)
{
	volatile u32r *o = (volatile u32r *)0x401F0000; volatile u8 *cd = (volatile u8 *)0x1F402000;
	o[1 + n * 2] = cd[5] << 24 | cd[0x0A] << 16 | cd[0x0F] << 8 | cd[0x17], o[2 + n * 2] = *(volatile u32r *)0x1F801450;
	o[0] = 0x4E554C44 + n; SYNC(); SEND(o, 64);
}
static void ps2(void) // out of PS1 mode, which Sony's code never does: GmifSetPSMode the other way round. With that bit left on, the ROM starts a PS1 again
{
	u32r sp, msr, i, up;
	__asm__ volatile("mfmsr %0; wrteei 0; mr %1,1" : "=r"(msr), "=r"(sp));
	*(volatile u32r *)0x1F801604 = 0; SYNC(); // USB
	note(0);
	__asm__ volatile("mtdcr 51,%0" ::"r"(0x40000000));
	*(volatile u32r *)0x1F801450 &= ~8; SYNC(); ms(20);
	__asm__ volatile("mtdcr 51,%0" ::"r"(0xC0000000)); ms(20);
	note(1), ms(200);
	V(0xA04CA4) = 0x4E800020; // no hook: a PS1 disc started later is Sony's own business
	__asm__ volatile("dcbst 0,%0; sync; icbi 0,%0; isync" ::"r"(0xA04CA4));
	((void (*)(u32r))0xA04BF8)(0); // CoreReset(PS2 mode)
	for (up = sp, i = 0; i < 12 && up > 0xA00000 && up < 0xC00000; i++) if (up = V(up), V(up + 4) == 0xA04E8C) { sp = up; break; } // the events are new: back to the main loop, not to who called this one
	__asm__ volatile("mtmsr %0; isync; mr 1,%1; mtctr %2; bctr" ::"r"(msr), "r"(sp), "r"(0xA04E88));
	__builtin_unreachable();
}
#endif
static void menu(void) // what was chosen, a little per tick
{
	static u32r gone; u32r i, d = us - m0;
	if (mst == 2) { // the disc is out for 2 s: games look for the lid open, and then closed
		if (!gone && d > 1500000 && (DEV || !busy())) {
			if (DEV) drop = air; else take(), shut(), give();
			gone = 1, cur = mdisc, lo = hi = 0, image(), show();
		} else if (gone && d > 2000000) gone = 0, cd_lid(0), mst = 0, show();
	}
#ifdef RESTART
	else if (mst == 3) { // not before what the game saved is on the card, and its last write has had time to end
		for (i = 0; i < 8; i++) if (mc_dirty[i] && d < 10000000) m0 += gone ? d : 0, gone = 0;
		if (!gone) gone = 1, m0 = us; else if (d > 1600000) {
			R.menu[3] = mrow, publish();
			for (d = now(); now() - d < 442368 * 100;) {} // the EE lets go of this side
			ps2();
		}
	}
#endif
}
static void sound(void)
{
	snd_tick(now(), cd_muted());
	if (R.ticks & 31) return;
	R.snd = snd;
}
#define PART(n, x) do { u32r t0 = now(); x; R.part[n] += (now() - t0) >> 4; } while (0)
static void tick(u32r arg)
{
	static u32r last;
	u32r t = now(), n;
	AddEvent(PERIOD, tick, 0);
	PART(0, finish()); // nothing on the card's wires while the music is sent
	PART(2, time()); PART(1, sound()); menu();
	n = (t - last) / 156000, last = t; // a slow PS1 ticks less often: the card catches up
	if (n > 8) n = 8;
	if (DEV) PART(0, ustep());
	else if (busy()) held++, R.waits++;
	else PART(0, do step(); while (n-- > 1));
	t = now() - t, R.used += t;
	if (t > R.slowest) R.slowest = t;
	R.now = now(), R.cd = cd_state(), R.istat = V(0xBE040C), R.imask = V(0xBE0410), R.sr = V(0xBE0374), R.epc = V(0xBE037C);
#ifdef WHERE
	if (!(R.ticks & 63)) R.pcs[R.ticks / 64 % 12] = R.epc;
	if (!(R.ticks & 1023)) {
		R.ch4[0] = V(0xBE040C), R.ch4[1] = *(volatile u32r *)0x1F8010C8, R.ch4[2] = *(volatile u32r *)0x1F8010F4, R.ch4[3] = *(volatile unsigned short *)0x1F801DAA << 16 | *(volatile unsigned short *)0x1F801DAE;
		for (n = 0; n < 24; n++) R.voice[n][0] = *(volatile unsigned short *)(0x1F801C06 + n * 16) << 16 | *(volatile unsigned short *)(0x1F801C0C + n * 16), R.voice[n][1] = *(volatile unsigned short *)(0x1F801C0E + n * 16);
		if ((R.epc & 0x1FFFFFFF) - 0x100 < 0x1FFEC0) for (n = 0; n < 24; n++) R.ram[n] = __builtin_bswap32(*(volatile u32r *)(0x40000000 + (R.epc & 0x1FFFFC) - 48 + n * 4));
	}
#endif
	if (!(++R.ticks & 31)) { if (DEV) for (n = 0; n < 8; n++) R.usb[n] = ((u32r *)&usb)[n]; publish(); }
	leave();
}
static u32r cdr(u32r a, u32r size)
{
	u32r v = 0, i, t0 = now();
	R.polls++;
	if (size == 1 && (a + 1 & 3) < 2) { v = cd_read(a & 3); R.part[3] += (now() - t0) >> 4; return v; } // 0 and 3 change nothing, and a loading game asks without end: the PS1 stands still meanwhile
	time();
	for (i = 0; i < size; i++) v |= (u32r)cd_read((a & 3) == 2 ? 2 : (a + i) & 3) << i * 8;
	leave();
	return v;
}
static void cdw(u32r a, u32r v, u32r size)
{
	int reg = a & 3, ix = cd_read(0) & 3;
	time();
	if (reg == 2 && !ix) prm = prm << 8 | (v & 255);
	if (reg == 1 && !ix) { R.log[R.cmds < 16 ? R.cmds : 16 + (R.cmds - 16) % (NLOG - 16)] = v << 24 | (prm & 0xFFFFFF), R.cmds++, prm = 0; if (R.cmds < 64) publish(); }
	cd_write(reg, v);
	leave();
}
static void dma_start(volatile u32r *c) { DmacScheduleTransfer(3, 1); }
static void dma_exec(volatile u32r *c, int stop) // c: MADR, BCR, CHCR
{
	u32r n = c[1] & 0xFFFF, a = c[0] & 0x1FFFFC, i, t0 = now();
	u8 b;
	if (stop) return;
	if ((c[2] >> 9 & 3) == 1) n *= c[1] >> 16;
	else if (!n) n = 0x10000;
	for (i = 0; i < n * 4; i++) b = 0, cd_dma(&b, 1), *(volatile u8 *)(0x40000000 | ((a + i) & 0x1FFFFF)) = b; // as Sony's own DMA 6 reaches the PS1's RAM
	c[0] = a + n * 4, c[1] = 0, c[2] &= ~0x10000000;
	R.dmas++, R.part[3] += (now() - t0) >> 4;
	leave();
}
#ifdef USBPROBE
#define U(r) (*(volatile u32r *)(0x1F801600 + (r)))
#define DPCR2 (*(volatile u32r *)0x1F801570)
static void usb_probe(void) // before the PS1 starts: which memory does the USB controller reach in this mode? Running, it writes its frame number at HCCA + 80h every ms
{
	static const u32r at[2] = {0xC000, 0xA7E000}; // free in the PS1's kernel; and the PowerPC's own
	volatile u32r *low, *m; u32r pr = DPCR2, old[2], k, i;
	R.usb[0] = 1, R.usb[1] = pr, publish();
	R.usb[2] = U(0), R.usb[3] = U(4), publish();
	DPCR2 = (pr & 0xF0FFFFFF) | 0x0B000000; SYNC(); // its DMA on
	U(0x14) = 0xFFFFFFFF, U(4) = 0; SYNC(); ms(20);
	U(8) = 1; SYNC();
	for (i = 0; i < 100 && U(8) & 1; i++) ms(1);
	R.usb[0] = 2, R.usb[4] = i, publish();
	for (k = 0; k < 2; k++) {
		low = (volatile u32r *)(0x40000080 + (at[k] & 0x1FFFFF)), m = k ? (volatile u32r *)(at[k] + 0x80) : low;
		old[0] = *low, old[1] = *m, *low = 0xEEEEEEEE, *m = 0xEEEEEEEE; SYNC();
		U(0x18) = at[k], U(0x34) = 0x27782EDF, U(0x40) = 0x2A2F, U(4) = 0x80; SYNC(); ms(6);
		((void (*)(u32r, u32r))0xA03010)((u32r)low & ~31, 32), ((void (*)(u32r, u32r))0xA03010)((u32r)m & ~31, 32);
		R.usb[5 + k * 4] = U(0x18), R.usb[6 + k * 4] = U(0x3C), R.usb[7 + k * 4] = *m, R.usb[8 + k * 4] = *low;
		U(4) = 0; SYNC(); ms(2), *low = old[0], *m = old[1]; SYNC();
		R.usb[0] = 3 + k, publish();
	}
	U(0x18) = at[0], U(4) = 0x80; SYNC(); low = (volatile u32r *)(0x40000080 + at[0]), old[0] = *low;
	R.usb[13] = U(0x48), U(0x50) = 0x10000; SYNC(); ms(150);
	for (k = 0; k < 2; k++) {
		R.usb[14 + k * 2] = U(0x54 + k * 4);
		if (R.usb[14 + k * 2] & 1) { U(0x54 + k * 4) = 0x10; SYNC(); ms(80); } // reset what is plugged in: enabled (bit 1) and slow (bit 9)?
		R.usb[15 + k * 2] = U(0x54 + k * 4), publish();
	}
	U(4) = 0; SYNC(); ms(2), *low = old[0], DPCR2 = pr; SYNC();
	R.usb[0] = 9, publish();
}
#endif
void after_reset(void) // the end of CoreReset: its tables are new
{
	R.resets++;
	R.mode = V(0xBE00A4);
	if (R.mode == 1) {
#ifdef USBPROBE
		usb_probe();
#endif
		*(volatile u32r *)0x1F801604 = 0; // the USB controller, left running since PS2 mode: it writes to memory every ms
		usb.step = 99, air = drop = down = 0;
		fly = 0, R.sdinit = card(), st = SHUT, lo = hi = 0;
		cd_reset(&H), us = prm = 0, tclk = now(), tpart = 0, snd.probe = 0;
		MemMapHardware(0x1F801800, 16, cdr, cdw);
		MemMapHardware(0x1F801D60, 48, spur, spuw);
		sel = 0, MemMapHardware(0x1F801040, 16, sior, siow);
		DmacRegisterHandler(3, dma_start, dma_exec);
		AddEvent(PERIOD, tick, 0);
		SEND(0xA80000, 0x80000); // the tables MemMapHardware changed: CoreReset sent them just before this
	}
	publish(), leave();
}
// The search runs again from the start on every call, with what was read before kept here: a few new reads per call, so the console is never held for long.
#define NK 200 // a ring: the oldest gives way. Far more than the folders and the FAT sector in hand
static u8 kept[NK][512] BIG; static u32r keptat[NK] BIG; static int nk, more, fresh; // fresh: reads still allowed in this call
static int peek(u32r lba, u8 *b)
{
	int i;
	for (i = 0; i < NK && i < nk; i++) if (keptat[i] == lba) { __builtin_memcpy(b, kept[i], 512); return 1; }
	if (!fresh) { more = 1; return 0; }
	fresh--, i = nk % NK, keptat[i] = 0xFFFFFFFF;
	if (!one(lba, kept[i])) return 0;
	keptat[i] = lba, nk++;
	__builtin_memcpy(b, kept[i], 512);
	return 1;
}
static const char *disc(int n) // the name of the game's disc n, from 0. NULL: it has no number
{
	static char w[176]; int i, at = 0;
	for (i = 0; i < 175 && ask.want[i]; i++) {
		w[i] = ask.want[i];
		if (i > 5 && w[i] == '1' && w[i - 1] == ' ' && ((w[i - 2] | 32) == 'c' ? (w[i - 3] | 32) == 's' && w[i - 6] == '(' : (w[i - 2] | 32) == 'd' && (w[i - 3] | 32) == 'c' && w[i - 4] == '(')) at = i; // (Disc 1 or (CD 1
	}
	w[i] = 0;
	if (at) w[at] += n;
	return at || !n ? w : 0;
}
static int mcat;
static int stage = 1; // not in .bss
static int tracked;
static int cue(unsigned i, unsigned char *b) { u32r run, s = ex_map(&X, i, &run); return s && peek(s, b); }
static u32r run(void) // called once per stage, so that the screen can tell where it stops
{
	static u8 b[512];
	u32r a, i, c, run;
	switch (stage++) {
	case 1: break;
	case 2:
		if (DEV) { // up to 10 ms per call
			static int again; u32r t = now(); int r;
			while (!(r = usb_init(again)) && now() - t < 4423680) again = 1;
			again = 1;
			if (!r) { stage = 2; return 0x50000000 | usb.step; }
			R.sdinit = r == 1 ? 0 : -r;
		} else R.sdinit = card();
		publish();
		return 0xFEEDFACE;
	case 3: if (!R.sdinit) R.sdfail = !one(0, b); publish(); return 0xFEEDFACE;
	case 4: // entering the search, reading nothing
	case 5:
		more = 0, fresh = stage - 5;
		R.found = R.sdinit || R.sdfail ? 99 : (ex_skip = GAME, ex_want = (const char *)ask.want, ex_find(peek, &F, &M));
		if (stage == 5) more = 0;
		publish();
		return 0xFEEDFACE;
	case 6:
		more = 0, fresh = 16;
		i = R.sdinit || R.sdfail ? 99 : (ex_skip = GAME, ex_want = disc(nd), ex_find(peek, &D[nd], nd ? &X : &M));
		publish();
		if (more) { stage = 6; return 0x50000000 | R.lba; }
		if (!nd) R.found = i;
		if (!i && ++nd < 4 && disc(nd)) stage = 6; // the same name with the next number
		return stage == 6 ? 0x50000000 | R.lba : 0xFEEDFACE;
	case 7: // the audio tracks of each disc
		if (tracked < nd) {
			more = 0, fresh = 16, i = 1;
			if (!ex_cue(&D[tracked], &X)) i = cue_tracks(cue, X.bytes, D[tracked].bytes / 2352, toc[tracked]);
			publish();
			if (!more) nt[tracked++] = i;
			stage = 7;
			return 0x50000000 | R.lba;
		} // fall through
	default:
		if (R.found || !M.n || R.save) goto last;
		for (i = 0; i < 16; i++, mcat++) if (!one(ex_map(&M, mcat, &run), mc_data + mcat * 512)) { R.save = 2; goto last; } // unreadable: the game sees no memory card, and nothing is written
		if (mcat == 256) R.save = mc_data[0] == 'M' && mc_data[1] == 'C' ? 1 : 3;
		return 0x50000000 | R.lba;
	}
	for (a = 0xA14000; a < (u32r)_bss; a += 32) __asm__ volatile("dcbst 0,%0; sync; icbi 0,%0" ::"r"(a));
	__asm__ volatile("isync");
	if (V(0xA04CA4) != 0x4E800020 || V(0xA04FF4) != 0x9421FFD8 || V(0xA06D04) != 0x9421FFF8 || V(0xA080E8) != 0x1C63002C || V(0xA0B12C) != 0x9421FFE8 || V(0xA0B0B8) != 0x9421FFE8) return 0xBAD00001; // not the code this was checked against
	for (a = (u32r)_bss; a < (u32r)_end; a += 4) V(a) = 0;
	for (a = REP_AT; a < REP_AT + sizeof(rep_t); a += 4) V(a) = 0;
	for (i = 0; i < 256; i++) {
		for (c = i << 8, a = 0; a < 8; a++) c = c << 1 ^ (c & 0x8000 ? 0x1021 : 0);
		ct[i] = c;
		for (c = 0, a = 0; a < 8; a++) c |= (i >> a & 1) << (7 - a);
		rv[i] = c;
	}
	R.magic = REP_MAGIC, R.found = 98;
	publish();
	return 0xFEEDFACE;
last:
	if (ask.pad[2] < nd) cur = ask.pad[2]; // the one asked for; ask.want is always disc 1, which has the memory card
	if (!R.found) {
		image(), R.bytes = F.bytes, R.pieces = F.n;
		if (one(ex_map(&F, 16 * 2352 / 512, &run), b)) R.sector0 = b[256 + 24 + 1] == 'C' && b[256 + 24 + 2] == 'D' && b[256 + 15] == 2; // 16 * 2352 = 73 * 512 + 256
		for (i = 0; i < 31; i++) R.name[i] = F.name[i];
	}
	publish();
	V(0xA04CA4) = 0x48000002 | (u32r)after_reset; // blr -> ba after_reset
	__asm__ volatile("dcbst 0,%0; sync; icbi 0,%0; isync" ::"r"(0xA04CA4));
	return 0xFEEDFACE;
}
u32r start(void) { u32r r = run(); SEND(_state, _end - _state), publish(); return r; }
void *memcpy(void *d, const void *s, unsigned n) { volatile u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
char stack[8192] __attribute__((aligned(16), section(".stack,\"aw\",@nobits#"))); // the console's own may be short. Outside .bss, which start() clears while standing on it
__asm__(".section .entry,\"ax\"\n mflr 0\n stw 0,4(1)\n lis 12,stack+8176@ha\n la 12,stack+8176@l(12)\n stw 1,0(12)\n mr 1,12\n stwu 1,-16(1)\n bl start\n lwz 1,16(1)\n lwz 0,4(1)\n mtlr 0\n blr\n.text");
