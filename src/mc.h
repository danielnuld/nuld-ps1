// a PS1 memory card in memory, one byte of its conversation at a time. The game sees it in slot 1.
extern unsigned char mc_data[131072];
extern unsigned int mc_dirty[8]; // a bit for each 512 bytes the game has written and the storage has not
void mc_select(void); // the game let go of the slot, or took it: a new conversation
int mc_byte(unsigned char in, unsigned char *out); // 1 = the card asks for another byte. The first one in is 81h
void mc_format(void);
unsigned int mc_where(void); // command << 24 | bytes so far << 16 | frame
