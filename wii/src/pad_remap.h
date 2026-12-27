/* Button remapping (the launcher's Settings, Buttons): what each button of the controller presses in the game.
 * Plain C, no platform headers: wii/tests/host/pad_remap_test.c builds it as is. */
#ifndef MELEE_WII_PAD_REMAP_H
#define MELEE_WII_PAD_REMAP_H

enum { REMAP_A, REMAP_B, REMAP_X, REMAP_Y, REMAP_Z, REMAP_L, REMAP_R, REMAP_UP, REMAP_BUTTONS, REMAP_NONE = REMAP_BUTTONS,
       REMAP_VALUES };

/* the PAD_* bits, in the order above; "None" presses nothing */
static const unsigned short REMAP_BITS[REMAP_VALUES] = { 0x0100, 0x0200, 0x0400, 0x0800, 0x0010, 0x0040, 0x0020, 0x0008, 0 };

/* 1 when any button presses something else */
static inline int pad_remap_on(const int map[REMAP_BUTTONS])
{
    int i;
    for (i = 0; i < REMAP_BUTTONS; i++) {
        if (map[i] != i) {
            return 1;
        }
    }
    return 0;
}

/* The buttons and the two triggers' analog values, remapped. As on Melee Unlocked's PC Phob page, a trigger that is part
 * of a swap is digital only: L or R sent elsewhere stops light shielding, and a button sent to L or R is a full press. */
static inline unsigned short pad_remap(const int map[REMAP_BUTTONS], unsigned short in, unsigned char* left,
                                       unsigned char* right)
{
    unsigned short out = in;
    int i;
    for (i = 0; i < REMAP_BUTTONS; i++) {
        out &= (unsigned short) ~REMAP_BITS[i];
    }
    for (i = 0; i < REMAP_BUTTONS; i++) {
        if ((in & REMAP_BITS[i]) != 0) {
            out |= REMAP_BITS[map[i]];
        }
    }
    if (map[REMAP_L] != REMAP_L) {
        *left = 0;
    }
    if (map[REMAP_R] != REMAP_R) {
        *right = 0;
    }
    return out;
}

#endif
