/* The player's copy of the game, checked as it is read (game_check.c) */
#ifndef MELEE_WII_GAME_CHECK_H
#define MELEE_WII_GAME_CHECK_H

#include <dolphin/types.h>

void melee_wii_game_check_reset(int mod);
void melee_wii_game_check(u32 offset, void* dst, u32 len, int (*again)(u32 offset, void* dst, u32 len));
void melee_wii_game_check_aram(u32 main, u32 aram, u32 length);
void melee_wii_game_check_look(int why);
int melee_wii_game_check_due(void);
void melee_wii_game_check_run(void);
int melee_wii_game_check_bad(char* out, int size, int looks);
void melee_wii_game_check_all(int on);

/* dvd.c, ar.c */
int melee_wii_disc_has_files(void);
int melee_wii_disc_stamp(u32 stamp[3]); /* the image: its size, time and creation time */
int melee_wii_disc_file(const char* name, u32* offset, u32* size);
int melee_wii_disc_read(u32 offset, void* buf, u32 len);
void melee_wii_dvd_wake(void);
int melee_wii_dvd_waiting(void);
u8* melee_wii_aram(void);

#endif
