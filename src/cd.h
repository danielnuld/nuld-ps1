// A PS1 CD-ROM controller (1F801800h-1803h) with a disc image behind it. Knows nothing of the console it runs on.
// Behaviour as documented by psx-spx. Single thread: whoever answers the registers also calls cd_tick.
typedef unsigned char cd_u8; typedef unsigned int cd_u32;
typedef struct {
	int (*sector)(cd_u32 lba, cd_u8 *buf); // 2352 raw bytes; 0 = could not read, -1 = not yet
	void (*irq)(int level);                // the CD line to I_STAT bit 2
	void (*xa)(const cd_u8 *sector);       // an XA-ADPCM sector to play, or 0. Called with 0 when the disc stops
	cd_u32 sectors;                        // the image's length
	void (*cdda)(const cd_u8 *sector);     // a sector of an audio track to play; xa(0) when it stops
	const cd_u32 *toc; int tracks;         // where each track starts; the first is the data. 0 or 1: there is no other
} cd_host;
void cd_reset(const cd_host *h);
cd_u8 cd_read(int reg);
void cd_write(int reg, cd_u8 v);
int cd_live(void); // playing sound off the disc: time must be the real one, not the PS1's
int cd_muted(void);
cd_u32 cd_state(void); // for a report: flags, enabled, waiting answers, activity, then how often it had to ring again
void cd_lid(int open); // changing the disc: open, change H->sectors and what sector() reads, close
void cd_tick(cd_u32 now_us);
int cd_dma(cd_u8 *dst, int n);             // DMA3: bytes of the data FIFO, returns how many there were
