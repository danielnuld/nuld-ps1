#include "cd.h"
enum { IDLE, SEEK, READ, PLAY };
static const cd_host *H;
static struct { cd_u8 irq, n, r[16]; cd_u32 due; } q[8]; // answers on their way: one at a time, each waits for the last one's acknowledge
static cd_u8 idx, ie, ifl, mode, stat, prm[16], np, rsp[16], nr, pr, ffile, fchan, seekp[2352], last[2352], fifo[2352], line, fresh;
static cd_u32 now, quiet, rung, rings, nq, loc, pos, next, fpos, fend; static int act, locset, mute, lid; // lid: 1 open, 2 closed again and the game has not asked yet
static int bcd(int v) { return v / 10 * 16 + v % 10; }
static int unbcd(cd_u8 v) { return (v & 15) > 9 || v > 0x99 ? -1 : (v >> 4) * 10 + (v & 15); }
static void line_set(void) { int l = (ifl & ie & 7) != 0; if (l != line) line = l, rung = now, H->irq(l); }
static void answer(int irq, cd_u32 us, const cd_u8 *r, int n)
{
	int i;
	if (nq == 8) return; // ponytail: no game leaves eight answers unread
	q[nq].irq = irq, q[nq].due = now + us, q[nq].n = n;
	for (i = 0; i < n; i++) q[nq].r[i] = r[i];
	nq++;
}
static cd_u8 now_stat(void) { return lid ? stat | 0x10 : stat; }
static void st(int irq, cd_u32 us) { cd_u8 r = now_stat(); answer(irq, us, &r, 1); }
static void error(cd_u8 why) { cd_u8 r[2] = {now_stat() | 1, why}; answer(5, 1000, r, 2); }
static void msf(cd_u8 *o, cd_u32 f) { o[0] = bcd(f / 4500), o[1] = bcd(f / 75 % 60), o[2] = bcd(f % 75); }
int cd_live(void) { return act == PLAY || (act == READ && mode & 0x40); }
static void halt(void) { if (cd_live() && H->xa) H->xa(0); act = IDLE, stat &= 2; }
static cd_u32 period(void) { return mode & 0x80 && act != PLAY ? 6667 : 13333; }
static int track(cd_u32 l) { int t = 1; while (t < H->tracks && H->toc[t] <= l) t++; return t; } // from 1
static cd_u32 begins(int t) { return t < 2 ? 0 : t > H->tracks ? H->sectors : H->toc[t - 1]; }
static void go(int what) // to the last Setloc, if there was one since
{
	cd_u32 d = locset ? (loc > pos ? loc - pos : pos - loc) : 0;
	if (locset) pos = loc, locset = 0;
	act = what, stat = 2 | (what == READ ? 0x20 : what == PLAY ? 0x80 : 0x40);
	if (pos < H->sectors) H->sector(pos, seekp); // the card starts looking while the head moves
	next = now + period() + (d > 1 ? 20000 + d / 3 : 0); // ponytail: a rough seek curve, tune if a game times it
}
static void command(cd_u8 c)
{
	cd_u8 r[8] = {0};
	int a, b, d, n = np;
	np = nr = pr = 0;
	if (lid == 1 && (c == 6 || c == 7 || (c >= 0x10 && c != 0x19))) { error(0x80); return; } // nothing to read
	switch (c) {
	case 0x0B: case 0x0C: mute = c == 0x0B; // Mute, Demute, then the same as
	case 0x01: st(3, 1000); if (lid == 2) lid = 0; break; // Getstat: it tells once that the lid was open
	case 0x02: // Setloc
		a = unbcd(prm[0]), b = unbcd(prm[1]), d = unbcd(prm[2]);
		if (n != 3) { error(0x20); break; }
		if (a < 0 || b < 0 || b > 59 || d < 0 || d > 74 || a * 4500 + b * 75 + d < 150) { error(0x10); break; }
		loc = a * 4500 + b * 75 + d - 150, locset = 1, st(3, 1000);
		break;
	case 0x03: // Play, from a track or from where the head is
		a = n ? unbcd(prm[0]) : 0;
		if (a < 0 || a > (H->tracks > 1 ? H->tracks : 1)) { error(0x10); break; }
		if (a) loc = begins(a), locset = 1;
		st(3, 1000), last[15] = fresh = 0, go(PLAY);
		break;
	case 0x06: case 0x1B: st(3, 1000), go(READ); break; // ReadN, ReadS
	case 0x07: stat |= 2, st(3, 1000), st(2, 5000); break; // MotorOn
	case 0x08: st(3, 1000), halt(), stat = 0, st(2, 20000); break; // Stop
	case 0x09: a = act; st(3, 1000), halt(), st(2, a >= READ ? 5 * period() : 2000); break; // Pause
	case 0x0A: nq = 0, halt(), mode = 0x20, stat = 2, st(3, 1000), st(2, 4000); break; // Init: the BIOS of a SCPH-75001 tries again after 22 ms
	case 0x0D: ffile = prm[0], fchan = prm[1], st(3, 1000); break;
	case 0x0E: mode = prm[0], st(3, 1000); break;
	case 0x0F: r[0] = now_stat(), r[1] = mode, r[3] = ffile, r[4] = fchan, answer(3, 1000, r, 5); break;
	case 0x10: if (!last[15]) error(0x80); else answer(3, 1000, last + 12, 8); break; // GetlocL
	case 0x11: a = track(pos), r[0] = bcd(a), r[1] = 1, msf(r + 2, pos - begins(a)), msf(r + 5, pos + 150), answer(3, 1000, r, 8); break; // GetlocP
	case 0x13: r[0] = now_stat(), r[1] = 1, r[2] = H->tracks > 1 ? bcd(H->tracks) : 1, answer(3, 1000, r, 3); break; // GetTN
	case 0x14: a = unbcd(prm[0]); if (a < 0 || a > (H->tracks > 1 ? H->tracks : 1)) { error(0x10); break; }	r[0] = now_stat(), msf(r + 1, (a ? begins(a) : H->sectors) + 150), answer(3, 1000, r, 4); break; // GetTD: stat and three bytes of time
	case 0x15: case 0x16: st(3, 1000), go(SEEK); break;
	case 0x19: if (prm[0] == 0x20) { static const cd_u8 v[4] = {0x94, 0x09, 0x19, 0xC0}; answer(3, 1000, v, 4); } else error(0x10); break;
	case 0x1A: { static const cd_u8 id[8] = {2, 0, 0x20, 0, 'S', 'C', 'E', 'A'}; st(3, 1000), answer(2, 5000, id, 8); break; } // GetID. ponytail: the region should come from the image's licence
	case 0x1E: st(3, 1000), st(2, 500000); break; // ReadTOC
	default: error(0x40);
	}
}
cd_u32 cd_state(void) { return ifl << 28 | (ie & 15) << 24 | nq << 20 | act << 16 | (rings & 0xFFFF); }
int cd_muted(void) { return mute; }
void cd_lid(int open)
{
	int was = act;
	if (!open) { lid = 2, stat = 2; return; }
	halt(), lid = 1, stat = 0, nq = 0, fresh = last[15] = 0, pos = loc = locset = 0;
	if (was != IDLE) { cd_u8 r[2] = {0x11, 8}; answer(5, 0, r, 2); } // what it was reading is gone
}
void cd_reset(const cd_host *h)
{
	H = h;
	idx = ie = ifl = np = nr = pr = ffile = fchan = line = fresh = last[15] = 0;
	nq = quiet = loc = pos = fpos = fend = 0, act = IDLE, locset = mute = lid = 0, stat = 2, mode = 0x20;
}
cd_u8 cd_read(int reg)
{
	switch (reg) {
	case 0: return idx | (np == 0) << 3 | (np < 16) << 4 | (pr < nr) << 5 | (fpos < fend) << 6;
	case 1: return pr < nr ? rsp[pr++] : 0;
	case 2: { cd_u8 b = 0; cd_dma(&b, 1); return b; }
	default: return 0xE0 | (idx & 1 ? ifl : ie);
	}
}
void cd_write(int reg, cd_u8 v)
{
	if (reg == 0) idx = v & 3;
	else if (reg == 1 && idx == 0) command(v);
	else if (reg == 2 && idx == 0) { if (np < 16) prm[np++] = v; }
	else if (reg == 2 && idx == 1) ie = v & 31, line_set();
	else if (reg == 3 && idx == 1) {
		if (ifl & v & 7) quiet = now + 300; // the BIOS clears the interrupt controller after this: an answer at once would be wiped with it, and never seen
		ifl &= ~(v & 31); if (v & 0x40) np = 0; line_set(); }
	else if (reg == 3 && idx == 0) {
		if (!(v & 0x80)) fpos = fend = 0;
		else if (fpos == fend && fresh) { // the newest sector moves to the FIFO
			int i;
			for (i = 0; i < 2352; i++) fifo[i] = last[i];
			fresh = 0, fpos = mode & 0x20 ? 12 : 24, fend = fpos + (mode & 0x20 ? 2340 : 2048);
		}
	} // the rest is volume and sound map
}
int cd_dma(cd_u8 *dst, int n) { int i = 0; while (i < n && fpos < fend) dst[i++] = fifo[fpos++]; return i; }
static void sector(void)
{
	cd_u8 *s = seekp;
	int i, xa;
	if (act == PLAY && pos >= H->sectors) { halt(), st(4, 0); return; }
	i = pos < H->sectors ? H->sector(pos, s) : 0;
	if (i < 0) { next = now + 500; return; } // still on its way from the card
	if (!i) { cd_u8 r[2] = {6, 4}; halt(), answer(4 + 1, 0, r, 2); return; }
	pos++, next += period();
	if (act == PLAY) {
		cd_u8 r[8] = {stat}; int t = track(pos - 1), f = (pos - 1 + 150) % 75;
		if (t > 1 && H->cdda) H->cdda(s);
		if (mode & 2 && track(pos) != t) { halt(), st(4, 0); return; } // it stops by itself at the end of the track
		if (!(mode & 4) || f % 10) return;
		r[1] = bcd(t), r[2] = 1, msf(r + 3, f / 10 & 1 ? pos - 1 - begins(t) : pos - 1 + 150);
		if (f / 10 & 1) r[4] |= 0x80; // by turns: the time in the track, and in the disc. ponytail: the loudness, bytes 6 and 7, stays at 0
		for (i = 0; i < (int)nq; i++) if (q[i].irq == 1) return;
		answer(1, 0, r, 8);
		return;
	}
	xa = s[15] == 2 && (s[18] & 0x44) == 0x44; // real time + audio
	if (xa && mode & 0x40) { if (H->xa && (!(mode & 8) || (s[16] == ffile && s[17] == fchan))) H->xa(s); return; }
	if (xa && mode & 8) return;
	for (i = 0; i < 2352; i++) last[i] = s[i];
	fresh = 1;
	for (i = 0; i < (int)nq; i++) if (q[i].irq == 1) return; // the game is late: the new sector takes the old one's place
	st(1, 0);
}
void cd_tick(cd_u32 t)
{
	cd_u32 i;
	now = t;
	if (line && now - rung > 2000) rung = now, rings++, H->irq(1); // not acknowledged: the PS1 may have wiped it unseen (it can stand still through all of `quiet`), so ring again
	if (act != IDLE && (int)(now - next) >= 0) {
		if (act == SEEK) halt(), st(2, 0);
		else sector();
	}
	if (nq && !ifl && (int)(now - q[0].due) >= 0 && (int)(now - quiet) >= 0) {
		for (i = 0; i < q[0].n; i++) rsp[i] = q[0].r[i];
		nr = q[0].n, pr = 0, ifl = q[0].irq;
		for (i = 1; i < nq; i++) q[i - 1] = q[i];
		nq--, line_set();
	}
}
