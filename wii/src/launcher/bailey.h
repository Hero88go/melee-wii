/* Bailey (Melee Unlocked's): the launcher's intro, her picture made small
 * and drawn blocky, bouncing around the screen; and the character select
 * egg's code in the launcher (Up Up Down Down Left Right Left Right, then
 * B A for Bailey or A B for Walter), each one more face bouncing around the
 * main menu. */
#ifndef LAUNCHER_BAILEY_H
#define LAUNCHER_BAILEY_H

/* About 3 s of Bailey bouncing; A, B or Start ends it sooner */
void bailey_intro(void);
/* Each frame of the main menu: the presses (input_poll); returns the ones
 * the code took (the last A or B of it), for the menu to ignore */
unsigned int bailey_egg_feed(unsigned int in);
/* Each frame of the main menu, after drawing it: the faces sent so far */
void bailey_egg_draw(void);
/* 64x64 0xAARRGGBB: Bailey's face, or Walter's */
const unsigned int* bailey_face_art(int walter);
/* her head, BAILEY_INTRO_SIZE a side (the launcher's rail) */
#define BAILEY_INTRO_SIZE 48
const unsigned int* bailey_intro_art(void);

#endif
