#include "snd.h"
#include "xa.h"
#ifdef SND_TEST
unsigned short spu_get(unsigned a); void spu_set(unsigned a, unsigned short v); unsigned spu_dma(int channel); unsigned spu_clock(void); int spu_back(unsigned a, unsigned char *b);
#define BIG
#define GET spu_get
#define SET spu_set
#define DMA(n) spu_dma(n)
#define tb spu_clock
static int lock(void) { return 0; }
static void unlock(int k) {}
#else
#define BIG __attribute__((section(".big"), aligned(32)))
static unsigned short GET(unsigned a) { unsigned short v = *(volatile unsigned short *)a; __asm__ volatile("eieio; sync" ::: "memory"); return v; }
static void SET(unsigned a, unsigned short v) { *(volatile unsigned short *)a = v; __asm__ volatile("eieio" ::: "memory"); }
static unsigned tb(void) { unsigned v; __asm__ volatile("mfspr %0,268" :"=r"(v)); return v; }
#define DMA(n) (*(volatile unsigned *)(0x1F801088 + (n) * 16))
static int lock(void) { int k; __asm__ volatile("mfmsr %0" :"=r"(k)); __asm__ volatile("mtmsr %0; isync" ::"r"(k & ~0x8000) : "memory"); return k; }
static void unlock(int k) { __asm__ volatile("eieio; sync; mtmsr %0; isync" ::"r"(k) : "memory"); }
#endif
enum { KON = 0x18A, KOFF = 0x18E, FM = 0x192, NOISE = 0x196, ECHO = 0x19A, TSA = 0x1A6, FIFO = 0x1A8, CNT = 0x1AA, STAT = 0x1AE, ENDX = 0x19E, CDL = 0x1B0, CDR = 0x1B2 };
#define RD(r) GET(0x1F801C00 + (r))
#define WR(r, v) SET(0x1F801C00 + (r), v)
// ponytail: fixed voices and place, free in Tony Hawk's Pro Skater (it plays 0-7, and never writes 62F10h-7093Fh). Marvel vs. Capcom uses all of them: its registers are answered for us in ppc.c, and its bytes are put away and given back here
#define V 22
#define BITS(st) ((st) ? 0xC0 : 0x40) // voices 22 and 23 in the upper halves
#define SIDE 0x2400 // bytes of the ring of each side: 8 stereo sectors, 0.4 s
#define BASE 0x6AE00
#define AHEAD 360 // blocks waiting before it starts: 5 stereo sectors, 0.27 s
#define NQ 8
#define CH 64 // bytes sent at a time
snd_info snd;
static struct { int len, st; unsigned pitch; unsigned short sum[2][XA_BLOCKS * 16 / CH]; unsigned char d[2][XA_BLOCKS * 16]; int pad[1]; } q[NQ] BIG;
static unsigned qr, qw, off, wrote, played, sub, ph, last, pitch; static int st, side, on, vol[2]; static unsigned n;
static unsigned sample = 10031, since; // PowerPC clocks in a 44.1 kHz sample: 442.368 MHz / 44100, until the chip itself tells
static int wait(int mask, int want) { unsigned t = tb(); while ((RD(STAT) & mask) != want) if (tb() - t > 40000) { snd.stuck++; return 0; } return 1; } // 0.1 ms at most
static unsigned sum(const unsigned char *b) { unsigned s = 1, i; for (i = 0; i < CH; i++) s = (s << 1 ^ s >> 15 ^ b[i]) & 0xFFFF; return s; }
static void rest(unsigned n) { unsigned t = tb(); while (tb() - t < n) {} }
static int quiet(void) // is the bus free? Blocks sent while a film moves through it (channels 0 to 2) may arrive shifted. The PS1 stands still during a tick, so nothing starts halfway
{
	int i, b = 0;
	for (i = 0; i < 3; i++) if (DMA(i) & 0x1000000) snd.dma[i]++, b = 1;
	if (!b) return 1;
	if ((!on || (int)(wrote - played) > 120) && qw - qr < NQ - 1) return 0; // there is music for 75 ms yet, and room for another sector
	return snd.forced++, 1;
}
static int put(unsigned a, const unsigned char *b) // 64 bytes, between two of the game's own transfers; 0 = not now
{
	unsigned t = tb(); int c = RD(CNT), old = RD(TSA), i;
	if (DMA(4) & 0x1000000 || RD(STAT) & 0x400) { snd.busy++; return 0; }
	WR(CNT, c & ~0x30), wait(0x30, 0), WR(TSA, a >> 3);
	RD(TSA);
	rest(2200); // writes wait in a queue while a film fills the bus: reading back empties it. Data on the heels of the address is lost, and the block comes out shifted
	for (i = 0; i < 64; i += 2) { WR(FIFO, b[i] | b[i + 1] << 8); if (i % 8 == 6) RD(STAT); }
	WR(CNT, (c & ~0x30) | 0x10), wait(0x30, 0x10), i = RD(STAT) & 0x400;
	rest(4000), i |= RD(STAT) & 0x400, wait(0x400, 0); // it says "busy" a moment late, and cutting it short leaves half a block: 9 us first
	if (!i) snd.unseen++;
	WR(CNT, c & ~0x30), wait(0x30, 0), WR(TSA, old), WR(CNT, c);
	if (snd.blind) rest(10000); // before the PS1 goes on: without it, blocks came damaged during films, and here nobody looks
	if ((t = tb() - t) > snd.slow) snd.slow = t;
	return 1;
}
#ifdef SND_TEST
#define back spu_back
#else
#define IO(a) (*(volatile unsigned *)(0x1F801000 + (a)))
#define SYNC() __asm__ volatile("eieio; sync" ::: "memory")
#define LOAN ((volatile unsigned char *)0x40000100) // bytes of the PS1's RAM: the channel reaches nothing else, and the PS1 stands still meanwhile
static int back(unsigned a, unsigned char *b) // CH bytes out of the chip's memory; 0 = not now, -1 = the channel hung
{
	static unsigned char keep[CH]; unsigned t, ma, bc, en, ic, pace; int c, old, i, ok = 1;
	// The game's own transfer, or its notice not seen yet. In this order: the transfer goes on while the PS1 stands still, and one that ended between the two looks lost its notice. Marvel vs. Capcom waits for it forever
	if (IO(0xC8) & 0x1000000) return 0;
	SYNC(); rest(440); // 1 us: the notice may come a moment after
	if ((ic = IO(0xF4)) & 0x10000000) return 0;
	ma = IO(0xC0), bc = IO(0xC4), en = IO(0xF0), pace = IO(0x14), c = RD(CNT), old = RD(TSA);
	snd.pace = pace;
	for (i = 0; i < CH; i++) keep[i] = LOAN[i];
	WR(CNT, c & ~0x30), wait(0x30, 0), WR(TSA, a >> 3), RD(TSA), rest(1000);
	IO(0x14) = (pace & 0xF0FFFFFF) | 0x22000000; SYNC(); // the pace for reading, as the games' own library sets it: without it all that comes is FF
	WR(CNT, c | 0x30), wait(0x30, 0x30), rest(1000);
	IO(0xF4) = ic & 0xEFFFFF, IO(0xF0) = en | 0x80000; SYNC(); // no notice to the game: flags written as 0 stay as they are
	IO(0xC0) = 0x100, IO(0xC4) = CH / 64 << 16 | 16; SYNC(); IO(0xC8) = 0x1000200; SYNC();
	for (t = tb(); IO(0xC8) & 0x1000000;) if (tb() - t > 40000) { IO(0xC8) = 0x200; SYNC(); ok = -1; break; }
	((void (*)(unsigned, unsigned))0xA03010)(0x40000100, CH); // forget what the cache holds of it
	for (i = 0; i < CH; i++) b[i] = LOAN[i];
	for (i = 0; i < CH; i++) LOAN[i] = keep[i];
	IO(0xC0) = ma, IO(0xC4) = bc, IO(0xF0) = en, IO(0xF4) = (ic & 0xFFFFFF) | (IO(0xF4) & 0x10000000), IO(0x14) = pace; SYNC();
	WR(CNT, c & ~0x30), wait(0x30, 0), WR(TSA, old), WR(CNT, c);
	return ok;
}
#endif
static int same(unsigned a, const unsigned char *b) // did it arrive? 2 = cannot tell
{
	static unsigned char g[CH]; int i, k = back(a, g);
	if (k < 0) snd.blind = 1;
	if (k < 1) return 2;
	for (i = 0; i < CH && g[i] == b[i]; i++) {}
	if (i == CH) return 1;
	if (!snd.bad && !snd.misread) snd.first[0] = a << 8 | i, snd.first[1] = g[i] << 8 | b[i];
	return 0;
}
static int send(unsigned a, const unsigned char *b) // put, look, and again if it came damaged
{
	static int row, later; int k, i;
	for (k = 0; k < 2; k++) {
		if (!put(a, b)) return 0;
		if (snd.blind) return 1;
		i = same(a, b);
		if (!i && (i = same(a, b)) == 1) snd.misread++;
		if (i == 2) return 1;
		snd.checked++;
		if (i) return row = later = 0, 1;
		snd.bad++;
	}
	if (++later < 24) return 0; // whatever spoils it lasts longer than this: on another tick, for 8 ms. There is music for 75 or more
	later = 0, snd.unfixed++;
	if (++row == 8) snd.blind = 2; // reading does not work here: as before, without looking
	return 1;
}
#define DOOR (2 * SIDE / CH) // one piece more, right below the ring: blocks that end a voice. A sound of the game's that starts further down stops there instead of walking into the music and never ending
#define AT(p) ((p) == DOOR ? BASE - CH : BASE + (p) * CH)
static unsigned laid[DOOR + 1]; static int used; // sums of what we last left in each piece of the ring; 0: it is the game's; 1: ours, but it may have arrived damaged
static unsigned char held[2 * SIDE + CH] BIG, has[DOOR + 1]; // what the game had there
#define MARK(b) (sum(b) | 0x10000)
static int ours(unsigned p, unsigned char *g) // is it still what we left there? 0 = the game's, and g holds it; -1 = not now; -2 = cannot tell
{
	static unsigned char h[CH]; int i, k, n, same = 0;
	if (laid[p] == 1) return 1;
	if ((k = back(AT(p), g)) < 1) goto no;
	for (n = 0; n < 16; n++) { // a reading may come wrong: three alike, five where our music was, or ours
		if (laid[p] && MARK(g) == laid[p]) return 1;
		if ((k = back(AT(p), h)) < 1) goto no;
		for (i = 0; i < CH && g[i] == h[i]; i++) {}
		if (i < CH) same = 0; else if (++same == (laid[p] ? 4 : 2)) return 0;
		for (i = 0; i < CH; i++) g[i] = h[i];
	}
	return -2;
no:
	if (k < 0) snd.blind = 1;
	return k < 0 ? -2 : -1;
}
static int keep(unsigned p) // before our music goes over a piece: put the game's bytes away. 0 = not now
{
	static unsigned char g[CH]; static int tries; int i, k = snd.blind ? -2 : ours(p, g);
	if (k == -1) { snd.busy++; if (tries < 8) return tries++, 0; } // a game that never looks at its channel's notice would keep us waiting for ever: once is enough, and its bytes are not kept
	else tries = 0;
	if (!k) { for (i = 0; i < CH; i++) held[p * CH + i] = g[i]; has[p] = 1, snd.kept++; }
	else if (!laid[p]) has[p] = 0;
	return laid[p] = 1;
}
static int door(void) // looked at once per round: the game may have brought something there
{
	static unsigned char b[CH] __attribute__((aligned(4))); int i; // put() takes halfwords, and here a misaligned one stops the console
	for (i = 1; i < CH; i += 16) b[i] = 1;
	if (!keep(DOOR) || !send(AT(DOOR), b)) return 0;
	return used = 1, laid[DOOR] = MARK(b);
}
static void mend(void) // the music is over: everything back in its place, three pieces per tick
{
	static unsigned char g[CH]; static unsigned p; int i, n = 0, k;
	for (i = 0; i <= DOOR; i++, p = (p + 1) % (DOOR + 1)) {
		if (!laid[p]) continue;
		if (n++ == 3) return;
		k = snd.blind || !has[p] ? -2 : ours(p, g);
		if (k == -1) return;
		if (k == 1) { laid[p] = 1; if (!send(AT(p), held + p * CH)) return; }
		laid[p] = 0;
	}
	used = 0;
}
// A game may keep samples of its own where our ring is. One we have written over has no end any more: it would sound for ever, and games wait for silence.
static void hush(void) // one of the game's voices per tick
{
	static int v, back2 = -1, was; static unsigned char g[CH]; unsigned a, d; int k, bit;
	if (back2 >= 0) { if (!RD(back2 * 16 + 10)) WR(back2 * 16 + 10, was); back2 = -1; return; } // its release, as the game had it, unless it has set another
	if (!used) return;
	v = (v + 1) % V, a = RD(v * 16 + 6) << 3, d = a - BASE;
	if (d >= 2 * SIDE && d + 0x8000 >= 0x8000) return; // it starts neither in the ring nor in the 32 KB before it
	if (!RD(v * 16 + 12)) return;
	bit = 1 << (v & 15), k = v >> 4 << 1;
	if (d < 2 * SIDE) { if (!laid[d / CH] || back(a & ~(CH - 1), g) != 1 || MARK(g) != laid[d / CH]) return; } // the game put it there after us: it is whole
	else if (!(RD(0x19C + k) & bit) || RD(v * 16 + 14) << 3 != a || back(a & ~(CH - 1), g) != 1 || g[(a & (CH - 1)) + 1] & 4) return; // it has not gone round, or it is a loop of the game's own
	was = RD(v * 16 + 10), back2 = v, WR(v * 16 + 10, 0), WR(0x18C + k, bit), snd.hushed++;
}
int snd_on(void) { return on; }
static void voice(int v, unsigned a, unsigned p) { v *= 16, WR(v, 0), WR(v + 2, 0), WR(v + 4, p), WR(v + 6, a >> 3), WR(v + 8, 0x000F), WR(v + 10, 0), WR(v + 14, a >> 3); }
static void stop(void) { WR(KOFF, 0xC0); on = 0, wrote = played = sub = ph = off = 0, side = 0, vol[0] = vol[1] = -1; }
static void start(unsigned clock) // both voices, from block `played` on
{
	unsigned a = played % (SIDE / 16) * 16;
	voice(V, BASE + a, pitch), voice(V + 1, BASE + SIDE + a, pitch), WR(FM, RD(FM) & ~0xC0), WR(NOISE, RD(NOISE) & ~0xC0), WR(ECHO, RD(ECHO) & ~0xC0), WR(KON, BITS(st));
	on = 1, n = sub = ph = 0, vol[0] = vol[1] = -1, since = a ? 0 : clock | 1;
	if (a) rest(3 * 10031), WR(V * 16 + 14, BASE >> 3), WR(V * 16 + 30, (BASE + SIDE) >> 3); // a new note repeats from its own start: put the ring's back, once it has begun
}
static unsigned fed; static int part, heard[2][2]; // sectors of an audio track already in the place being filled
void snd_reset(void) { qr = qw = part = 0, heard[0][0] = heard[0][1] = heard[1][0] = heard[1][1] = 0; if (on || wrote || off || side) stop(); }
void snd_xa(const unsigned char *s)
{
	int c = s[19], i = qw % NQ;
	snd.probe = 2, fed = last;
	if (qw - qr == NQ || xa_spu(s, q[i].d[0], q[i].d[1]) < 0) { snd.dropped++; return; }
	q[i].st = c & 1, q[i].len = c & 1 ? XA_BLOCKS * 8 : XA_BLOCKS * 16, q[i].pitch = c & 4 ? 0x6DB : 0xDB7, qw++;
	for (c = 0; c < q[i].len / CH; c++) q[i].sum[0][c] = sum(q[i].d[0] + c * CH), q[i].sum[1][c] = sum(q[i].d[1] + c * CH);
}
void snd_cdda(const unsigned char *s) // four sectors make 84 blocks a side: a whole number of sends
{
	int c, i = qw % NQ;
	snd.probe = 2, fed = last;
	if (qw - qr == NQ) { snd.dropped++; return; }
	pcm_spu(s, q[i].d[0] + part * 336, q[i].d[1] + part * 336, heard);
	if (++part < 4) return;
	part = 0, q[i].st = 1, q[i].len = 1344, q[i].pitch = 0x1000, qw++;
	for (c = 0; c < 1344 / CH; c++) q[i].sum[0][c] = sum(q[i].d[0] + c * CH), q[i].sum[1][c] = sum(q[i].d[1] + c * CH);
}
void snd_tick(unsigned clock, int muted)
{
	int more;
	unsigned dt = clock - last, a, e; int l, r, i; unsigned char *b;
	last = clock, hush();
	if (!on && qr == qw && wrote < AHEAD) {
		if (wrote && clock - fed > 200000000) snd_reset(); // 0.45 s and nothing more came: it was the end
		if (used && !wrote && quiet()) i = lock(), mend(), unlock(i);
		return;
	}
	i = RD(CNT), l = RD(CDL), r = RD(CDR), snd.vol = (unsigned)i << 16 | l; // the game's own CD switch and volume
	if (muted || !(i & 1)) l = r = 0;
	if (on) {
		sub += dt, ph += sub / sample * pitch, sub %= sample;
		for (; ph >= 28 << 12; ph -= 28 << 12) played++;
		if (since && RD(ENDX) & 0x40) { // our voice has just reached the end of its ring for the first time: how long did it take? It happened somewhere within this tick: half of it, then
			e = (clock - since - dt / 2) / ((SIDE / 16 * 28 << 12) / pitch), since = 0;
			if (e > 8000 && e < 12000) snd.rate = sample = e;
		}
		if ((int)(wrote - played) < 8) { snd.dry++, stop(); return; } // the disc stopped or is late: start again when there is enough
		if (l != vol[0] || r != vol[1]) {
			vol[0] = l, vol[1] = r, l = (short)l >> 1 & 0x7FFF, r = (short)r >> 1 & 0x7FFF;
			WR(V * 16, l), WR(V * 16 + 2, st ? 0 : r), WR(V * 16 + 16, 0), WR(V * 16 + 18, st ? r : 0);
		}
		if (!(++n & 31)) for (i = 0; i <= st; i++) { // is each voice still sounding, and still on our ring? The game may have started its sound over, or a bad block have sent it elsewhere
			l = RD((V + i) * 16 + 12), a = RD((V + i) * 16 + 14), e = (BASE + i * SIDE) >> 3;
			if (!l || a != e) l = RD((V + i) * 16 + 12), a = RD((V + i) * 16 + 14); // sure?
			if (!l || a != e) {
				if (snd.lost < 6) snd.log[snd.lost][0] = i << 16 | snd.played, snd.log[snd.lost][1] = (unsigned)l << 16 | RD((V + i) * 16 + 6), snd.log[snd.lost][2] = a << 16 | e;
				snd.lost++, played += 8, start(clock); return; // on from a little further
			}
			snd.level = l;
		}
	}
	if (qr != qw && !quiet()) goto out;
	for (more = 0; more < 2 && qr != qw && (!more || qw - qr > 1); more++) { // two at a time when behind
		i = qr % NQ;
		if (q[i].st != st || q[i].pitch != pitch) { if (on) { if (off) goto out; stop(); } st = q[i].st, pitch = q[i].pitch; }
		e = SIDE / 16;
		if (!off && !side && (int)(wrote - played) > (int)(e - q[i].len / 16 - 8)) goto out; // full: the sector waits
		a = (wrote % e * 16 + off) % SIDE, b = q[i].d[side] + off;
		if (sum(b) != q[i].sum[side][off / CH]) { snd.spoiled++; for (l = 0; l < CH; l++) b[l] = 0; q[i].sum[side][off / CH] = sum(b); } // silence, rather than noise
		r = b[CH - 15]; if (a + CH == SIDE) b[CH - 15] = 3; // the last block goes back to the first
		l = lock(), e = (a || side || door()) && keep((side * SIDE + a) / CH) && send(BASE + side * SIDE + a, b), unlock(l), l = MARK(b), b[CH - 15] = r;
		if (!e) goto out;
		used = 1, laid[(side * SIDE + a) / CH] = l;
		if ((off += CH) == (unsigned)q[i].len) {
			off = 0;
			if (side || !st) side = 0, wrote += q[i].len / 16, snd.played++, qr++;
			else side = 1;
		}
	}
out:
	if (!on && wrote >= AHEAD) {
		played = 0, start(clock);
	}
}
