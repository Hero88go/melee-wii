/* slippi_online/so_yg_ranked.h
 * YouGame Ranked on the Wii: one best-of-3 set per room, as Melee Unlocked
 * plays it (port/runtime/hle/yougame_ranked.h, GPL-2.0-or-later, its Set
 * class translated to C). No networking: so_ygws.c feeds it the room's
 * messages and sends what it says is due; the game thread tells it when a
 * game starts and ends. Unit-tested on the host and big-endian.
 *
 * The rooms Worker settles a game only when both players report the same
 * outcome, and the set's final only when both send the same `finish` (or by
 * its leave rule). So the set's winner is the first to two games the room
 * settled, which both clients see alike. Nothing here is decided by this
 * client alone.
 */
#ifndef SO_YG_RANKED_H
#define SO_YG_RANKED_H
#include "global.h"
#include "so_json.h"

#define SO_YGR_SET_WINS 2
#define SO_YGR_MAX_GAMES 9	/* settled games before an undecided set is void */
#define SO_YGR_BEGIN_TRIES 15
#define SO_YGR_RETRY_MS 2000
#define SO_YGR_GRACE_MS 15000	/* rooms/game-lobby.ts MATCH_RECONNECT_MS */
#define SO_YGR_RECOVERY_MS 30000
#define SO_YGR_CLEANUP_MS 30000
#define SO_YGR_LOST_CALLOFF_MS (SO_YGR_GRACE_MS + 10000)
#define SO_YGR_START_WAIT_MS (SO_YGR_BEGIN_TRIES * SO_YGR_RETRY_MS + 5000)
#define SO_YGR_DRAIN_MS 30000	/* a ranked room stays open this long at most for its result */

/* The ticket's set contract (ranked::set_contract) */
#define SO_YGR_BEST_OF 3
#define SO_YGR_RULES_VERSION "mu-ranked-1"

#define SO_YGR_MAX_PENDING 16
#define SO_YGR_MAX_RESULTS 32
#define SO_YGR_ID 65
#define SO_YGR_MSG 512

/* Slippi's Game End methods */
#define SO_YGR_END_TIME 1
#define SO_YGR_END_GAME 2
#define SO_YGR_END_NO_CONTEST 7

typedef struct {
	int winner;	/* 0-based port; -1 a draw or no winner (reported void) */
	int forfeit;	/* the loser quit (a No Contest naming them) */
	int end, lras, stage, chars[2];
	long frames;	/* -1 unknown */
} SoYgrGame;

/* ranked::game_winner without placements (the Wii has the report only). */
int so_ygr_game_winner(int end_method, int lras, int reported);
/* ranked::game_outcome: `reported` -2 (a connected desync) voids the game. */
void so_ygr_game_outcome(SoYgrGame *g, int end_method, int lras, int reported);
/* ranked::game_key: "r<rng hex>-s<stage>", the id both players' games share;
 * "" when out of range. Returns the length. */
int so_ygr_game_key(long long rng, int stage, char *out, int size);

enum { SO_YGR_BEGIN = 1, SO_YGR_START, SO_YGR_REPORT, SO_YGR_FINISH };

typedef struct {
	int type;
	char id[SO_YGR_ID];
	char text[SO_YGR_MSG];
} SoYgrMsg;

typedef struct {
	char id[SO_YGR_ID];
	int has_report, report_winner;
	SoYgrGame game;
	u8 start_sent, start_answered, sent, received, refused, start_retried, report_retried;
	u32 start_at, report_at, recovery_until;
} SoYgrPending;

typedef struct {
	int local;
	char part[2][64];	/* the room's participant id of port 1 and 2 */
	SoYgrPending games[SO_YGR_MAX_PENDING];	/* in order */
	int ngames;
	struct {
		char id[SO_YGR_ID];
		int winner;
	} results[SO_YGR_MAX_RESULTS];
	int nresults;
	char match_id[64], active_id[SO_YGR_ID], active_key[48];
	int games_started, forfeit, c2, begin_tries, final_winner;
	/* the room's result: its winner's port (-1 none or void), and this
	 * player's rating before and after when the room gives them (myRating) */
	int result_winner, result_void, rating_before, rating_after, has_rating;
	u8 started, in_game, game_setup, quit, lost, conceded, begin_dead;
	u8 final_requested, final_sent, final_dead, settled, closed, orphaned, cleanup, recovery_failed;
	/* ms (so_time_ms, since boot); 0 is "not yet", as in Melee Unlocked */
	u32 begin_at, final_at, waiting_since, now, cleanup_at, lost_at;
} SoYgrSet;

void so_ygr_init(SoYgrSet *s);
void so_ygr_configure(SoYgrSet *s, int local, const char *port1, const char *port2);
/* A game's first frame (repeated while waiting for the opponent: counted once). */
void so_ygr_start_game(SoYgrSet *s, const char *key);
void so_ygr_report_game(SoYgrSet *s, const SoYgrGame *g);
/* C2 (REPORT_SET_COMPLETE), Slippi's status 40 (quit), the opponent gone. */
void so_ygr_complete(SoYgrSet *s, int end_mode);
void so_ygr_quit(SoYgrSet *s);
void so_ygr_lost(SoYgrSet *s, u32 now);
void so_ygr_set_game_setup(SoYgrSet *s);

/* What is due now (at most one message): 1 with `out` filled, else 0. */
int so_ygr_due(SoYgrSet *s, u32 now, int host, int revision, SoYgrMsg *out);
/* A quitter's last words before it closes. */
int so_ygr_flush(SoYgrSet *s, SoYgrMsg *out);
/* After a successful send of `m`. */
void so_ygr_sent(SoYgrSet *s, const SoYgrMsg *m);
void so_ygr_rejoined(SoYgrSet *s);
/* A room frame: 1 only for this set's first final result. */
int so_ygr_receive(SoYgrSet *s, const SoJson *frame);
/* A {t:"refused",action,id,code} frame. */
void so_ygr_refused(SoYgrSet *s, const SoJson *frame, u32 now);
void so_ygr_room_closed(SoYgrSet *s);

void so_ygr_wins(const SoYgrSet *s, int out[2]);
int so_ygr_over(const SoYgrSet *s);
int so_ygr_leaves_at_once(const SoYgrSet *s);
int so_ygr_needs_drain(const SoYgrSet *s);
int so_ygr_awaiting_receipt(const SoYgrSet *s);
int so_ygr_release_pair(const SoYgrSet *s);
/* "Game 2 - 1:0", "Final score - 2:1", "Set ended"; once the room has its
 * result "Set won - 2:1, rating 1000 -> 1016", "Set lost - 1:2", "Set void" */
void so_ygr_score_text(const SoYgrSet *s, char *out, int size);
#endif
