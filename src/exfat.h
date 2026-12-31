// finds PS1/*.BIN, or the file asked for, on an exFAT or FAT32 card (GPT, MBR or no partition table) and where its pieces are. Reads only; byte order does not matter.
typedef struct { unsigned int at, sector, count; } ex_piece; // file offset, card sector and length, all in 512-byte sectors
typedef struct { int n; unsigned int bytes; char name[128]; ex_piece p[64]; unsigned int first, cur, done, base; } ex_file; // first, cur, done: how far its chain was followed. base: sectors before the disc (the header of a POPS .VCD)
extern int ex_skip; // games to pass over: 0 = the first of the folder
extern const char *ex_want; // "PS1/Game.bin" or "POPS/Game.VCD": that one and no other. NULL or "": see ex_skip
int ex_cue(ex_file *f, ex_file *cue); // after ex_find: the .CUE with the same name. 0 = found
int ex_find(int (*rd)(unsigned int lba, unsigned char *buf), ex_file *f, ex_file *save); // save: the .MCD with the same name, n = 0 if there is none. // 0 = found, or the step that failed
unsigned int ex_map(const ex_file *f, unsigned int s, unsigned int *run); // card sector of file sector s, and how many follow it; 0 = past the end
