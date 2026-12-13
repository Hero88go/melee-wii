/* The launcher's "YouGame account" (yougame.c). */
#ifndef LAUNCHER_YOUGAME_H
#define LAUNCHER_YOUGAME_H

enum { YG_IDLE, YG_STARTING, YG_WORKING, YG_CODE, YG_DONE, YG_FAILED };

/* 1 signed in (`name`: the YouGame name, "" when not known yet), 0 not. */
int yg_account(char* name, int size);
/* Forgets the sign-in on the card. */
void yg_forget(void);
/* The sign-in by code: start it, then each frame its state (YG_CODE with
 * "YouGame: go to ... and enter ..." in `text`, YG_FAILED with why). */
void yg_signin_start(void);
int yg_signin_poll(char* text, int size);
void yg_signin_cancel(void);

#endif
