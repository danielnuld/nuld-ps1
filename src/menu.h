#pragma once
void menu_hook(void); // from PS1DRV's idle loop: draws the in-game menu the PowerPC keeps (rep.h, menu[])
void menu_over(void); // after PS1DRV shows a frame, which writes PMODE again
extern int menu_lang, menu_240; extern char menu_title[];
