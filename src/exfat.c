#include "exfat.h"
typedef unsigned char u8; typedef unsigned int u32;
static int (*RD)(u32, u8 *);
static u8 b[512], fb[512]; static int f32; static u32 fat, heap, spc, fbat; // fb: the FAT sector in hand
static u32 le(const volatile u8 *p) // byte by byte: a PowerPC may refuse a misaligned word
 { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 next(u32 c) { u32 s = fat + c / 128; if (s != fbat) { if (!RD(s, fb)) return 0xFFFFFFFF; fbat = s; } c = le(fb + c % 128 * 4); if (f32 && (c &= 0x0FFFFFFF) >= 0x0FFFFFF7) c = 0xFFFFFFFF; return c; }
static int kind(const u8 *b) // of a volume's first sector
 { return b[3] == 'E' && b[4] == 'X' && b[5] == 'F' && b[108] == 9 ? 1 : b[82] == 'F' && b[85] == '3' && !b[11] && b[12] == 2 && b[13] ? 2 : 0; }
static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int ex_skip;
const char *ex_want;
static int same(const char *nm, int n, const char *w, int wn) // letters that are not ASCII come differently from each file system: they pass
{
	int i;
	if (n != wn) return 0;
	for (i = 0; i < n; i++) if (up(nm[i]) != up(w[i]) && nm[i] != '?' && !(nm[i] & 0x80) && !(w[i] & 0x80)) return 0;
	return 1;
}
static int wanted(const char *nm, int n, int folder, int want, const ex_file *f, int *skip) // the name in nm[0..n)
{
	int j, d = 0, e = 0;
	if (!folder != !(want & 0x10)) return 0;
	if (ex_want && *ex_want && want < 0x40) {
		while (ex_want[d] && ex_want[d] != '/') d++;
		while (ex_want[e]) e++;
		return want == 0x10 ? same(nm, n, ex_want, d) : same(nm, n, ex_want + d + 1, e - d - 1);
	}
	if (want == 0x10) return n == 3 && up(nm[0]) == 'P' && up(nm[1]) == 'S' && nm[2] == '1';
	if (n < 5 || n > 127 || nm[0] == '.' || nm[n - 4] != '.' || up(nm[n - 3]) != "BMC"[want >> 6] || up(nm[n - 2]) != "ICU"[want >> 6] || up(nm[n - 1]) != "NDE"[want >> 6]) return 0;
	if (want >= 0x40) for (j = 0; j < n - 3; j++) if (nm[j] != f->name[j]) return 0;
	return want != 0x20 || (*skip)++ >= ex_skip;
}
static u32 dir(u32 c, int want, ex_file *f, int *contig) // want: 0x10 a folder called PS1, 0x20 the first *.BIN, 0x40 f->name with .MCD. Returns its first cluster
{
	u32 s, i, k, first = 0, size = 0, left = 0;
	int nl = 0, n = 0, attr = 0, nofat = 0, skip = 0;
	char nm[128];
	for (k = 0; c >= 2 && c < 0xFFFFFFF7 && k < 1024; k++, c = next(c)) // ponytail: a folder marked contiguous still has to follow the FAT; see below
		for (s = 0; s < spc; s++) {
			if (!RD(heap + (c - 2) * spc + s, b)) return 0;
			for (i = 0; i < 512; i += 32) {
				const u8 *e = b + i;
				int j;
				if (!e[0]) return 0;
				if (f32) { // up to 20 entries with 13 letters each, the last part first, and then the short name with the rest
					if (e[0] == 0xE5) { n = 0; continue; }
					if (e[11] == 0x0F) {
						int at = ((e[0] & 0x1F) - 1) * 13, m;
						if (e[0] & 0x40) n = 0;
						for (j = m = 0; j < 13; j++) {
							int o = j < 5 ? 1 + j * 2 : j < 11 ? 4 + j * 2 : 6 + j * 2;
							if (!e[o] && !e[o + 1]) break;
							if (at + j >= 0 && at + j < 127) nm[at + j] = e[o + 1] ? '?' : e[o];
							m = j + 1;
						}
						if (e[0] & 0x40) n = at + m;
						continue;
					}
					if (e[11] & 8) { n = 0; continue; } // the volume's label
					if (!n) { // only a short name; bits 3 and 4 of byte 12: small letters
						for (j = 0; j < 11; j++) if (e[j] != ' ') { if (j >= 8 && nm[n - 1] != '.' && !attr) nm[n++] = '.', attr = 1; nm[n++] = e[j] >= 'A' && e[j] <= 'Z' && e[12] & (j < 8 ? 8 : 16) ? e[j] + 32 : e[j]; }
						attr = 0;
					}
					j = n, n = 0;
					if (!wanted(nm, j > 127 ? 128 : j, e[11] & 0x10, want, f, &skip)) continue;
					for (nm[j] = 0; j >= 0; j--) f->name[j] = nm[j];
					f->bytes = le(e + 28), *contig = 0;
					return e[26] | e[27] << 8 | e[20] << 16 | (u32)e[21] << 24;
				}
				if (e[0] == 0x85) left = e[1], attr = e[4], n = 0;
				else if (e[0] == 0xC0 && left) left--, nl = e[3], nofat = e[1] >> 1 & 1, first = le(e + 20), size = le(e + 28) ? 0xFFFFFFFF : le(e + 24);
				else if (e[0] == 0xC1 && left) {
					for (j = 2; j < 32 && n < nl && n < 127; j += 2) nm[n++] = e[j + 1] ? '?' : e[j];
					if (--left) continue;
					nm[n] = 0;
					if (!wanted(nm, nl > 127 ? 128 : n, attr & 0x10, want, f, &skip)) continue;
					for (j = 0; j <= n; j++) f->name[j] = nm[j];
					f->bytes = size, *contig = nofat;
					return first;
				} else if (e[0] < 0x80) left = 0; // deleted
			}
			if (s == spc - 1 && *contig) return 0; // a contiguous folder has no chain. ponytail: only its first cluster is searched
		}
	return 0;
}
static int pieces(u32 c, int con, ex_file *f)
{
	u32 at, nx, i = (f->bytes + 511) / 512;
	if (f->first != c) f->first = f->cur = c, f->done = 0, f->n = 0; // else it goes on from the last read that failed: a whole disc has hundreds of FAT sectors
	for (at = f->done, c = f->cur; at < i; at += spc, f->done = at, f->cur = c = nx) {
		ex_piece *p = f->p + f->n - 1;
		u32 s = heap + (c - 2) * spc;
		if (c < 2 || c >= 0xFFFFFFF7) return 7;
		nx = !con && at + spc < i ? next(c) : 2;
		if (nx < 2 || nx >= 0xFFFFFFF7) return 7;
		if (con) { f->p[0].at = 0, f->p[0].sector = s, f->p[0].count = i, f->n = 1; return 0; }
		if (f->n && p->sector + p->count == s) p->count += spc;
		else { if (f->n == 64) return 8; p = f->p + f->n++, p->at = at, p->sector = s, p->count = spc; }
	}
	return 0;
}
static u32 folder; static int fcon;
int ex_cue(ex_file *f, ex_file *cue)
{
	int i, con = fcon; u32 c;
	for (i = 0; i < 128; i++) cue->name[i] = f->name[i];
	cue->n = 0, cue->first = 0, cue->base = 0;
	return !(c = dir(folder, 0x80, cue, &con)) || pieces(c, con, cue);
}
int ex_find(int (*rd)(u32, u8 *), ex_file *f, ex_file *save)
{
	u32 v = 0, c, i;
	int con = 0;
	RD = rd, fbat = 0, f->bytes = 0, save->n = 0, save->first = 0, save->base = 0;
	if (!rd(0, b)) return 1;
	if (!kind(b)) {
		if (b[510] != 0x55) return 2;
		v = le(b + 454);
		if (b[450] == 0xEE) { // GPT: the first partition that holds exFAT or FAT32
			u32 t, k = 0;
			if (!rd(1, b) || b[0] != 'E' || b[1] != 'F') return 2;
			for (t = le(b + 72), v = 0; k < 16 && !v; k++) {
				if (!rd(t + k / 4, b)) return 1;
				c = le(b + k % 4 * 128 + 32);
				if (!c) continue;
				if (!rd(c, b)) return 1;
				if (kind(b)) v = c;
			}
		}
		if (!v || !rd(v, b)) return 2;
	}
	if (!(i = kind(b))) return 3;
	f32 = i == 2;
	if (f32) fat = v + (b[14] | b[15] << 8), heap = fat + b[16] * le(b + 36), spc = b[13], c = le(b + 44);
	else fat = v + le(b + 80), heap = v + le(b + 88), spc = 1u << b[109], c = le(b + 96);
	if (!(c = dir(c, 0x10, f, &con))) return 4;
	folder = c, fcon = con;
	if (!(c = dir(c, 0x20, f, &con))) return 5;
	for (i = 0; f->name[i]; i++) {}
	f->base = i > 4 && up(f->name[i - 1]) == 'D' && up(f->name[i - 3]) == 'V' ? 2048 : 0;
	if (f->bytes <= f->base * 512 || f->bytes == 0xFFFFFFFF || (!f->base && f->bytes % 2352)) return 6;
	if ((i = pieces(c, con, f))) return i;
	f->bytes -= f->base * 512;
	for (i = 0; i < 128; i++) save->name[i] = f->name[i];
	con = fcon;
	if ((c = dir(folder, 0x40, save, &con)) && (save->bytes != 131072 || pieces(c, con, save))) save->n = 0;
	return 0;
}
u32 ex_map(const ex_file *f, u32 s, u32 *run)
{
	int i;
	s += f->base;
	for (i = 0; i < f->n; i++) if (s - f->p[i].at < f->p[i].count) { s -= f->p[i].at; *run = f->p[i].count - s; return f->p[i].sector + s; }
	return 0;
}
