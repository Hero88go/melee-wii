/* slippi_online/so_client.h
 * Slippi Online for the Nintendont kernel: the public entry points.
 *
 * so_client ties the pieces together: it loads the account, runs the
 * network thread that drives matchmaking and netplay, retries the way Slippi
 * Dolphin does, and forwards log lines to a PC when configured.
 *
 * Threads:
 *   network thread   waits on one wake event (a datagram arrived, a request
 *                    came in, or a timer), then services ENet under the lock
 *   callers          (the EXI device for the game, the self-test) take the
 *                    lock around netplay calls with so_client_lock(); pads
 *                    are sent from the caller's thread, so they leave at once
 *
 * No network traffic happens until the game asks for a match (or the
 * self-test starts), because traffic during Melee's boot crashed it.
 */
#ifndef SO_CLIENT_H
#define SO_CLIENT_H

#include "global.h"
#include "so_config.h"
#include "so_mm.h"
#include "so_netplay.h"

typedef enum {
	SO_CLIENT_OFF,	/* not initialised, or no usable account */
	SO_CLIENT_IDLE,
	SO_CLIENT_SEARCHING,	/* matchmaking */
	SO_CLIENT_CONNECTING,	/* reaching the opponents */
	SO_CLIENT_CONNECTED,
	SO_CLIENT_DISCONNECTED,	/* an opponent left, or we did */
	SO_CLIENT_ERROR,	/* see so_client_error() */
	SO_CLIENT_ROOM,	/* between two matches of a YouGame Friends room: still with the friend, no netplay */
} SoClientState;

/* Once, after the kernel's network is up. Returns 0 when online play is
 * available (user.json loaded). */
/* Before so_client_init: the matchmaking provider (so_yg.h's
 * SO_PROVIDER_*) and, for YouGame, this program's path (its build). */
void so_client_set_provider(int provider, const char *build_path);
int so_client_init(void);

/* The matchmaking in use (SO_PROVIDER_*): the launcher's choice, then the
 * Online Play screen's Z (so_wii_switch_provider). */
int so_client_provider(void);
/* True when Slippi's account (user.json) was loaded. */
int so_client_have_account(void);
/* Switches the matchmaking for the next search (so_provider.h's
 * SoSwitchResult): refused during a match, and to Slippi without an
 * account. A search in progress is cancelled. */
int so_client_switch_provider(int provider);
/* Unranked's slider (left / right on its row, as Melee Unlocked's): the
 * service Unranked searches, whatever the page; reset by a page turn. Same
 * results as so_client_switch_provider. */
int so_client_unranked_provider(void);
int so_client_set_unranked(int provider);
/* The Online menu's Doubles rows (YouGame's page): 1 makes the codeset's Unranked select search YouGame
 * Doubles (a Teams search); 0 for every other row. so_client_doubles: the flag. */
int so_client_set_doubles(int on);
int so_client_doubles(void);
/* 1 while in a Friends room with no match running yet after an earlier one (also while the next one connects) */
int so_client_in_room(void);
/* The player locked in there. The client lock is not held. */
void so_client_room_pick(int ch, int color);
/* the search the game asked for last (after so_client_find_match), -1 none */
int so_client_search_mode(void);

/* True when Melee should run Slippi's online codeset (through Slippi's
 * bootloader, served by the EXI device) instead of the console codeset: an
 * account and /slippi/netplay.gct are present, and the self-test is
 * off. Decided once, before the game is patched. */
int so_client_online_game(void);

const SoConfig *so_client_config(void);
/* The online input delay for the next game (the client lock held): the
 * manual one (config.ini's input_delay=manual), else by the connection and
 * the round trip to the opponent since connecting. */
u8 so_client_match_delay(void);
/* How it was chosen: 1 automatic (and the ping, of how many readings), 0
 * manual */
int so_client_delay_info(u32 *ping_ms, int *samples);
/* The character select screen's - (step < 0) and + (step > 0): with the
 * manual delay, moves it a frame (1-9), saving a change on the SD card
 * (/slippi/delay.txt). Returns the delay; automatic, it changes nothing. */
u8 so_client_step_delay(int step);
const SoUser *so_client_user(void);

/* Starts matchmaking; any previous search or match ends first. */
void so_client_find_match(const SoSearch *search);
/* Leaves the queue or the match. */
void so_client_cancel(void);

SoClientState so_client_state(void);
const char *so_client_state_name(SoClientState state);
/* The message for SO_CLIENT_ERROR (empty otherwise). */
void so_client_error(char *out, int size);
/* An error of the game's (the lock held): the character select shows it */
void so_client_fail(const char *text);
/* The match found by matchmaking (valid from SO_CLIENT_CONNECTING on). */
const SoMatchResult *so_client_match(void);

/* False during Melee's boot: until the game asks for a match, or
 * boot_quiet_s seconds after start-up. Nothing is sent before then. */
int so_client_traffic_allowed(void);

/* The status for Slippi's LAN broadcast (32 bytes, as the nickname), or NULL
 * unless status_beacon=1. */
const char *so_client_beacon(void);
/* True with status_beacon=1: the broadcast then goes out every second. */
int so_client_diagnostics(void);

/* Applies config.ini-style lines on top of the current settings (the test
 * plan the PC sends to the self-test). */
void so_client_apply_settings(const char *text, u32 len);

/* Opens the session's UDP socket (matchmaking does this itself); `port`
 * receives its port. Returns 0 or < 0. */
int so_client_open_socket(u16 *port);

/* The kernel main loop's sleep per pass (main.c): 20 us, or online_loop_us
 * while online. */
extern volatile u32 so_main_loop_sleep_us;

/* Queues a pad for the network thread to send (pad NULL: resend what is not
 * acked), so the EXI device, on the kernel's main thread, never does
 * network I/O. Never blocks. */
void so_client_queue_pad(const SoLocalPad *pad);
/* The longest a queued pad waited to be sent since the last call, in us. */
u32 so_client_take_pad_latency_us(void);
/* The network thread's longest hold of the lock since the last call, and its parts */
void so_client_take_hold_us(u32 *total, u32 *send, u32 *step_us);

/* Guards every so_np_* call made outside the network thread. */
void so_client_lock(void);
void so_client_unlock(void);
int so_client_in_match(void);

#endif
