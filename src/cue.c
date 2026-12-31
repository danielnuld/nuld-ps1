#include "cue.h"
static int num(const char **p) { int v = 0; while (**p == ' ' || **p == ':') ++*p; if (**p < '0' || **p > '9') return -1; while (**p >= '0' && **p <= '9' && v < 1000) v = v * 10 + *(*p)++ - '0'; return v; }
static int is(const char *l, const char *w) { while (*w) if ((*l++ & ~32) != *w++) return 0; return *l == ' '; }
int cue_tracks(int (*rd)(unsigned, unsigned char *), unsigned bytes, unsigned sectors, unsigned *toc)
{
	unsigned char b[512]; char l[40]; const char *p; unsigned i, at; int k = 0, n = 0, set = 0, files = 0, m, s, f, c;
	toc[0] = 0;
	for (i = 0; i <= bytes && i < 32768; i++) {
		if (i < bytes && i % 512 == 0 && !rd(i / 512, b)) return 0;
		c = i < bytes ? b[i % 512] : '\n';
		if (c != '\n' && c != '\r') { if (c == '\t') c = ' '; if (k < 39 && (k || c != ' ')) l[k++] = c; continue; }
		l[k] = 0, k = 0;
		if (is(l, "FILE") && ++files > 1) return 1; // ponytail: a file per track is not read: they have to be joined first
		if (is(l, "PREGAP")) return 1; // ponytail: silence that is not in the file would move all that follows
		if (is(l, "TRACK")) { p = l + 5; if (n != set || n == 99 || num(&p) != n + 1) return 1; n++; }
		if (is(l, "INDEX")) {
			p = l + 5;
			if (num(&p) != 1) continue;
			m = num(&p), s = num(&p), f = num(&p), at = (m * 60 + s) * 75 + f;
			if (m < 0 || s < 0 || f < 0 || set + 1 != n || at >= sectors || (set ? at <= toc[set - 1] : at)) return 1;
			toc[set++] = at;
		}
	}
	return n && n == set ? n : 1;
}
