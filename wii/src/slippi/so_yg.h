/* slippi_online/so_yg.h
 * YouGame as a second matchmaking provider, beside Slippi's (so_mm.h): the
 * same SoMatchResult, so Slippi's netplay, rollback and delay (so_np_*,
 * so_rollback.c, so_config_auto_delay) play the match unchanged.
 *
 * On the network thread, on the session's UDP socket: STUN for the address
 * the internet sees, then (so_ygws.c, its own thread) sign-in, ticket,
 * queue and room, then the punch Melee Unlocked does (yougame_link.cpp
 * punch(): probes every 100 ms to the opponent's LAN and STUN addresses,
 * 8 s, answered with acks, 600 ms more once done). Non-blocking.
 */
#ifndef SO_YG_H
#define SO_YG_H
#include "global.h"
#include "so_mm.h"
#include "so_yg_dbl.h"

enum { SO_PROVIDER_SLIPPI = 0, SO_PROVIDER_YOUGAME = 1 };

int so_yg_start(const SoConfig *config, const SoSearch *search, const SoMmServers *servers, u16 port);
void so_yg_poll(void);
/* Leaves the search, or the match's room after a match. */
void so_yg_stop(void);
/* so_dual.h's SO_DUAL_YG_*: STUN, session (sign-in, queue, room), punch, relay */
int so_yg_phase(void);
SoMmState so_yg_state(void);
const char *so_yg_error(void);
const SoMatchResult *so_yg_result(void);

/* Doubles: the fighter this player picked on the select (the home's pick), before the search */
void so_yg_doubles_pick(int ch, int color);
/* Doubles: the setup the match room froze, once matched (NULL otherwise): so_exi.c writes it into the game */
const SoYgdPlan *so_yg_doubles_plan(void);
/* A Friends room's match has ended and its room is still open: 1, and the search goes on in it (SO_MM_SEARCHING) */
int so_yg_room_hold(void);
/* The player locked in for the next match there */
void so_yg_room_go(int ch, int color);

/* A Slippi connect code as the game hands it over (full-width Shift-JIS)
 * in ASCII ("ABCD#123"); "" when it has other characters. */
void so_yg_code_ascii(const u8 *code, int len, char *out, int size);
#endif
