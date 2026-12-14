/* slippi_online/so_yg_dbl.h
 * YouGame Doubles (2v2) as Melee Unlocked plays it, the messages only (no
 * networking; unit-tested on the host and checked against Melee Unlocked's
 * own code by tests/host/yg_dbl_mu_check.cpp).
 *
 * Melee Unlocked's Doubles row (port/runtime/hle/yougame_link.cpp, yougame_lobby.h,
 * yougame_lobby_wire.h, yougame_lobby_search.h, yougame_lobby_setup.h, yougame_friends.h):
 *  1. the home: a private Friends v2 room held in mode "doubles" (the launcher's
 *     mpFriend hold: players 6, queue private, lobby key "friends-lobby-2:" + the
 *     game's key, the friends declaration); its yg.mu.lobby state names the seats;
 *     this player's game says hello (settings and card digests) and picks;
 *  2. the search: the home's host sends the lobby "start" with queue "casual"
 *     (Doubles stays casual in Melee Unlocked: Session::ranked() is false for
 *     Doubles, and the declaration's doubles mode says ranked false); Rooms puts
 *     party.queueing {id, n, mode, queue} on the home; every member opens the queue
 *     with friends::search_ticket; "matched" names the match room;
 *  3. the match room: each connection announces its picks (mu-selection), the
 *     room's host sends "begin", the room answers start/ready with matchId and seed,
 *     and every machine builds the same setup (SelectionAgreement::build): ports in
 *     team order, Doubles' fixed rules, the stage drawn from the seed;
 *  4. then the match's candidates and punch as in 1v1, one per other seat.
 */
#ifndef SO_YG_DBL_H
#define SO_YG_DBL_H
#include "global.h"
#include "so_json.h"

/* lobby::compatibility(room_version(), compatibility_key(...)) for a release:
 * the Friends v2 tag and the game's key "mu-any-p2" (no engine, mod, rules or
 * tag). Checked against Melee Unlocked's own code. */
#define SO_YGD_KEY "friends-lobby-2:mu-any-p2"
/* lobby::kCardDigestNative */
#define SO_YGD_CARD "mu-native-card-0"
#define SO_YGD_SEATS 6
#define SO_YGD_PORTS 4
#define SO_YGD_PARTS 8

enum { SO_YGD_OPEN = 0, SO_YGD_CLOSED, SO_YGD_HUMAN, SO_YGD_CPU, SO_YGD_LOCAL };

/* lobby::settings_digest: "mu-s1-" and the key's FNV-1a 64 in 16 hex digits */
void so_ygd_settings_digest(const char *key, char out[24]);
/* A home room code as the launcher makes one (new_room_code: 12 of
 * "abcdefghjkmnpqrstuvwxyz23456789"), from 12 random bytes */
void so_ygd_room_code(const u8 rnd[12], char out[13]);

typedef struct {
	const char *slug, *build, *player_id, *name, *version;
	int stand_in, guest;
} SoYgdTicket;

/* POST /api/multiplayer/ticket for the home (the launcher's mpFriend hold with
 * lobby_v2_hold's fields) and for the search (friends::search_ticket: alone,
 * no party; `room` the matched room when renewing, else ""). */
int so_ygd_hold_body(char *out, int size, const SoYgdTicket *t, const char *room);
int so_ygd_search_body(char *out, int size, const SoYgdTicket *t, const char *room);
/* the friends declaration (lobby::friends_declaration_json) alone, for tests */
int so_ygd_declaration(char *out, int size);

/* yg.mu.lobby frames (lobby_wire.h), keys sorted as nlohmann's dump */
int so_ygd_hello(char *out, int size, const char *settings);
int so_ygd_pick(char *out, int size, int seat, int ch, int color, int team);
int so_ygd_rules(char *out, int size, long rev);	/* rules_frame(doubles_rules(), rev, "doubles") */
int so_ygd_close_seat(char *out, int size, int seat, long rev);
int so_ygd_search(char *out, int size, long rev);	/* search_frame(rev, false) */
int so_ygd_cancel(char *out, int size);
/* room frames */
int so_ygd_party_matched(char *out, int size, const char *generation);
int so_ygd_begin(char *out, int size, long revision);
/* SelectionAgreement::announcement(): {"d":{mu-selection},"t":"msg"} */
int so_ygd_selection(char *out, int size, int ch, int color, int team, const char *settings);

typedef struct {
	int kind;
	char id[64];
	int picked, ready, ready_shown;
	int ch, color, team;
} SoYgdSeat;

typedef struct {
	long rev;
	int host;	/* -1 none */
	int size;
	SoYgdSeat seats[SO_YGD_SEATS];
	char mode[16];
	int doubles_rules;	/* rules == lobby::doubles_rules() */
	int searching;
	char error[64];
	int has_setup;
} SoYgdState;

/* welcome.muLobby or a yg.mu.lobby state: 1 with `out` filled, 0 for another
 * frame, < 0 for a lobby frame this cannot use. */
int so_ygd_state(const SoJson *frame, SoYgdState *out);
/* the seat whose human id is `me`, or -1 */
int so_ygd_my_seat(const SoYgdState *s, const char *me);

typedef struct {
	char gen[72];
	int n;
	int casual;
	int playing;
} SoYgdParty;
/* SearchParty::observe on a "lobby" or "welcome" frame: 1 when the frame had a
 * party (gen "" when it is not queueing a declared Doubles search), else 0 */
int so_ygd_party(const SoJson *frame, SoYgdParty *out);

/* lobby::queue_message: 1 matched (room, ticket when given), 2 searching, -1
 * refused (code), 0 other */
int so_ygd_queue_news(const SoJson *frame, char *room, int room_size, char *ticket, int ticket_size, char *code,
	int code_size);

/* ---- the match room (SelectionAgreement) ---- */
typedef struct {
	char me[64], host[64], match_id[96];
	long revision;
	u32 seed;
	int started;
	int nseats;
	struct {
		int kind;	/* 0 player, 1 game (CPU), 2 open */
		int team;	/* -1 none */
		char of[64];
		int local;
	} seats[SO_YGD_SEATS];
	int nparts;
	struct {
		char id[64], conn[64], name[48];
		int local;
	} parts[SO_YGD_PARTS];
	int npicks;
	struct {
		char from[64];
		char settings[24];
		int n;
		struct {
			int local, ch, color, level;
		} p[4];
		char d[640];	/* the announcement as it came (canonical JSON: the setup hash's frozen selections) */
	} picks[SO_YGD_PARTS];
	char seats_json[1024];	/* welcome room.seats as it came (canonical JSON) */
} SoYgdAgree;

void so_ygd_agree_init(SoYgdAgree *a);
void so_ygd_agree_observe(SoYgdAgree *a, const SoJson *frame);
/* this connection's own announcement, counted at once (as announcement() accepts it) */
void so_ygd_agree_own(SoYgdAgree *a, int ch, int color, int team, const char *settings);

typedef struct {
	int ok;
	char why[40];
	char match_id[96];
	u32 seed;
	int stage;
	int ports, humans, machines;
	int local_port;
	struct {
		int cpu;
		char id[64], conn[64], name[48];
		int ch, color, team, level;
	} port[SO_YGD_PORTS];
	u64 digest;	/* lobby::setup_digest: the frozen setup (mode, seats, seed, selections, stage) and the ports */
	u64 inputs;	/* lobby::inputs_hash: the match id */
} SoYgdPlan;

/* SelectionAgreement::build then lobby::plan for Doubles: `me` this player's
 * room id, `settings` this game's settings digest, `match` 1 when the room's
 * start must be there (a setup to play) or 0 (ready: every pick is in). */
int so_ygd_agree_plan(const SoYgdAgree *a, const char *me, const char *settings, int match, SoYgdPlan *out);

/* lobby::doubles_colors: each team's Melee colour from the selections' team_id
 * by port (-1 none) */
void so_ygd_colors(const SoYgdPlan *p, const int sent[SO_YGD_PORTS], u8 color[2]);
/* lobby::apply (Melee's own costume counts) on the 0x138-byte match block */
void so_ygd_apply(const SoYgdPlan *p, u8 *block, const u8 color[2]);
/* slippi_online.cpp setup_block_hash for this match (mode 2, the humans, the seed, no stage variant, no squad,
 * the plan's digest folded in) over the 0x138-byte block */
u64 so_ygd_setup_hash(const SoYgdPlan *p, const u8 *block);
/* nlohmann's dump() of a value (keys sorted, its escapes): the canonical text Melee Unlocked hashes. Returns
 * the length, or < 0 when it does not fit or the value is not plain JSON this reads */
int so_ygd_canon(const SoJson *v, char *out, int size);
#endif
