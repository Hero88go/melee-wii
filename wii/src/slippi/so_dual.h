/* slippi_online/so_dual.h
 * "Both Unranked" (Melee Unlocked's Unranked slider, middle value): Slippi's
 * and YouGame's searches at once, the first match taken and the other search
 * cancelled. Plain C, no platform headers: the host tests build it as is.
 *
 * The two searches share the port's one UDP socket (so_socket.h has no
 * handles), and each reads every packet that arrives: so they take turns
 * where UDP matters, and only wait side by side, when their sessions (TLS
 * websockets) carry everything:
 *   1. Slippi's STUN (only so_mm polled);
 *   2. YouGame's STUN (only so_yg polled; so_mm, still connecting, waits);
 *   3. both in their queues, both polled (nothing on UDP but keepalives);
 *   4. a match: Slippi's (its result, the socket then free for netplay) stops
 *      YouGame (ticket cancelled, room left); YouGame's pairing (its punch,
 *      which needs the socket) stops Slippi first, then its result is taken.
 * One search failing leaves the other; both failing is the search's error.
 */
#ifndef SO_DUAL_H
#define SO_DUAL_H

/* so_mm.h's SoMmState values, and so_yg.c's phases */
enum { SO_DUAL_MM_IDLE, SO_DUAL_MM_STUN, SO_DUAL_MM_CONNECTING, SO_DUAL_MM_SEARCHING, SO_DUAL_MM_MATCHED,
       SO_DUAL_MM_ERROR };
enum { SO_DUAL_YG_STUN, SO_DUAL_YG_SESSION, SO_DUAL_YG_PUNCH, SO_DUAL_YG_RELAY };

typedef struct {
	/* in: what each search is doing (a stopped search: its last state) */
	int mm_state;	/* SO_DUAL_MM_*, Slippi's */
	int yg_started;	/* so_yg_start was called */
	int yg_state;	/* SO_DUAL_MM_*, YouGame's (so_yg_state) */
	int yg_phase;	/* SO_DUAL_YG_* */
	/* kept between steps */
	int mm_out;	/* Slippi's search stopped or failed */
	int yg_out;
	/* out: this step's actions */
	int poll_mm, poll_yg, start_yg, stop_mm, stop_yg;
	int winner;	/* -1 none yet, 0 Slippi, 1 YouGame */
	int failed;	/* both searches failed: the search's error */
} SoDual;

void so_dual_init(SoDual *d);
/* Fills the actions from the states set in d; the caller does them (start
 * and stop before polling), then sets the states again for the next step. */
void so_dual_step(SoDual *d);

#endif
