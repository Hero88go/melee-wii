/* slippi_online/so_suggest.h
 * Mid-frame inputs from the other players (Slippi 3.7.0's input suggestions,
 * which Melee Unlocked sends too): a player's newest controller state between
 * frames, stamped with the pad frame it first applies to. When the game has to
 * predict that player's input, it gets the newest applicable suggestion
 * instead of the last input received. Suggestions only feed predictions: the
 * game records every prediction and rolls back when the real input differs.
 * The rules are Slippi's own (Melee Unlocked's slippi_input_suggestions.h), so
 * both judge and use each other's suggestions the same way. A player whose
 * suggestions keep disagreeing with their real inputs is ignored for the rest
 * of the game. Off unless the launcher's "Early inputs" is on.
 */
#ifndef SO_SUGGEST_H
#define SO_SUGGEST_H

#include "so_platform.h"

#define SO_SUGGEST_PAD 8	/* buttons (big endian), stick x/y, C-stick x/y, L, R */
#define SO_SUGGEST_REPORT 12	/* the game's whole pad report */
#define SO_SUGGEST_FRAMES 7	/* frames after the latest received one the game can ask for */

/* A new game: `enabled` uses the suggestions, `remotes` players (at most 3) */
void so_suggest_start(int enabled, int remotes);
void so_suggest_end(void);
/* From the network thread */
void so_suggest_on_suggestion(int remote, s32 target_frame, u32 seq, const u8 pad[SO_SUGGEST_PAD]);
void so_suggest_on_input(int remote, s32 frame, const u8 pad[SO_SUGGEST_PAD]);
/* The input the game should use for each of the frames after `latest_frame`:
 * `latest` (the latest received report) unless a suggestion applies. */
void so_suggest_fill(int remote, s32 latest_frame, int disconnected, const u8 latest[SO_SUGGEST_REPORT],
	u8 out[SO_SUGGEST_FRAMES][SO_SUGGEST_REPORT]);
/* The launcher's Early inputs for this run (so_wii.c), before any game */
void so_suggest_configure(int on);
int so_suggest_configured(void);
/* Sending this Wii's own (wii/src/pad.c reads the controller at each of
 * the game's polls, twice a frame): */
/* on while an online session with Early inputs runs */
void so_suggest_set_sending(int on);
int so_suggest_sending(void);
/* From the controller poll's interrupt: the local player's 8 pad bytes. A
 * change that can start an action (Slippi's rules) is kept for sending. No
 * locks: safe in an interrupt. */
void so_suggest_poll_pad(const u8 pad[SO_SUGGEST_PAD]);
/* From the network thread: the newest change not sent yet, with its
 * sequence number; 0 when there is none */
int so_suggest_take(u8 pad[SO_SUGGEST_PAD], u32 *seq);
/* Whether these two pads differ in a way that can start an action */
int so_suggest_meaningful(const u8 prev[SO_SUGGEST_PAD], const u8 next[SO_SUGGEST_PAD]);
/* For the end-of-game log line */
void so_suggest_log(void);

#endif
