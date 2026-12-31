// plays a disc's XA audio on two voices of the PS1's own SPU, next to the game's: it shares the chip, and leaves it as it was
typedef struct { unsigned probe, level, vol, played, dry, dropped, stuck, busy, lost, slow, rate, unseen, spoiled, forced, dma[3], log[6][3], checked, bad, misread, unfixed, blind, first[2], pace, hushed, kept; } snd_info; // checked: blocks read back. bad: came damaged, sent again. misread: the reading was wrong. unfixed: bad four times. blind: 1 the channel hung, 2 it never matches. first: place, got and wanted. pace: the chip's timing as the game left it.
extern snd_info snd;
void snd_reset(void);
void snd_xa(const unsigned char *s);  // a whole 2352-byte sector
void snd_cdda(const unsigned char *s); // a sector of an audio track
int snd_on(void); // our two voices are sounding: the game must not see them, nor touch them
void snd_tick(unsigned clock, int muted); // the PowerPC's clock; often
