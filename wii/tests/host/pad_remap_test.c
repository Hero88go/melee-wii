/* pad_remap.h: what each button presses */
#include <assert.h>
#include <stdio.h>
#include "../../src/pad_remap.h"

int main(void)
{
    int m[REMAP_BUTTONS], i;
    unsigned char l = 90, r = 80;
    for (i = 0; i < REMAP_BUTTONS; i++) m[i] = i;
    assert(!pad_remap_on(m));
    for (i = 0; i < 0x10000; i++) assert(pad_remap(m, (unsigned short) i, &l, &r) == i);
    assert(l == 90 && r == 80);
    m[REMAP_Z] = REMAP_X; m[REMAP_X] = REMAP_Z; /* Z jump, swapped */
    assert(pad_remap_on(m));
    assert(pad_remap(m, 0x0010, &l, &r) == 0x0400);
    assert(pad_remap(m, 0x0400, &l, &r) == 0x0010);
    assert(pad_remap(m, 0x0410, &l, &r) == 0x0410);
    assert(pad_remap(m, 0x1010 | 0x0004, &l, &r) == (0x1400 | 0x0004)); /* Start and the D-pad's other ways stay */
    assert(l == 90 && r == 80);
    m[REMAP_X] = REMAP_X; /* Z jump and X both */
    assert(pad_remap(m, 0x0410, &l, &r) == 0x0400);
    m[REMAP_L] = REMAP_Y; /* L jumps: no light shield from its travel */
    assert(pad_remap(m, 0x0040, &l, &r) == 0x0800 && l == 0 && r == 80);
    m[REMAP_UP] = REMAP_NONE;
    assert(pad_remap(m, 0x0008, &l, &r) == 0);
    puts("pad_remap_test: ok");
    return 0;
}
