/* slippi_online/so_provider.h
 * Switching the online matchmaking between Slippi and YouGame while the game
 * runs, as Melee Unlocked's online menu does with Z (its
 * sourceport/game/shim/mu_online_pages.inc: two pages, "Z: Slippi" /
 * "Z: YouGame"). Here both services share the same Online Play screen
 * (Slippi's codeset draws it) and the same netplay (Slippi's); only the
 * search that the next "find a match" starts changes (so_client.c).
 *
 * Plain C with no platform headers: the host tests build it as is.
 */
#ifndef SO_PROVIDER_H
#define SO_PROVIDER_H

/* (Both: Unranked's slider only, so_dual.h) */
enum { SO_PROVIDER_SLIPPI_ID = 0, SO_PROVIDER_YOUGAME_ID = 1, SO_PROVIDER_BOTH_ID = 2 };

/* What a switch would do */
typedef enum {
	SO_SWITCH_OK = 0,	/* switched */
	SO_SWITCH_SAME = 1,	/* already that service: nothing to do */
	SO_SWITCH_NO_ACCOUNT = -1,	/* Slippi needs user.json */
	SO_SWITCH_BUSY = -2,	/* a match is connecting or being played */
	SO_SWITCH_OFF = -3,	/* the online client is not running */
} SoSwitchResult;

/* off: the online client is not running; in_match: connecting to or
 * playing against an opponent; have_account: user.json loaded (Slippi's
 * account). from, to: SO_PROVIDER_*_ID. */
SoSwitchResult so_provider_check(int off, int in_match, int have_account, int from, int to);

/* "Slippi", "YouGame" or "Both" */
const char *so_provider_name(int provider);

/* The line the Online Play screen shows: the service in use, its modes and
 * the key that changes it ("YouGame: Unranked, Direct   Z: Slippi").
 * Without a Slippi account, YouGame's line says what Slippi needs. */
void so_provider_hint(int provider, int have_account, char *out, int size);

/* The line after a refused switch (SO_SWITCH_NO_ACCOUNT, SO_SWITCH_BUSY) */
const char *so_provider_refusal(SoSwitchResult res);

#endif
