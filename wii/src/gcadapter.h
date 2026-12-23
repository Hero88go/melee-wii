/* GameCube controllers on the Wii U's USB adapter (gcadapter.c) */
#ifndef MELEE_WII_GCADAPTER_H
#define MELEE_WII_GCADAPTER_H

void melee_wii_gca_start(void);
void melee_wii_gca_stop(void);
/* After gca_stop: an adapter was in use (main.c lets go of USB before another program starts in this one's place) */
int melee_wii_gca_used(void);
/* Port `chan`'s controller: 1, or 0 when it has none. buttons: PAD_BUTTON_* / PAD_TRIGGER_*; sticks: main x, y, C x,
 * y; triggers: L, R (0-255), from where they rest, as PADRead gives them */
int melee_wii_gca_read(int chan, unsigned short* buttons, signed char sticks[4], unsigned char triggers[2]);
void melee_wii_gca_rumble(int chan, int on);
void melee_wii_gca_listen(void (*fn)(const unsigned char pad[8]));

#endif
