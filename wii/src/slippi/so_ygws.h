/* slippi_online/so_ygws.h
 * The YouGame session on a thread of its own (it blocks on DNS, TLS and
 * sockets): sign-in (OAuth device code, shown on the TV; the refresh token
 * kept in /slippi/yougame.json beside user.json), this copy's
 * build, the match ticket, the queue (or a Direct room), the room's
 * candidate exchange, and the room kept open for the match.
 *
 * Everything the site and Rooms answer is theirs: this client never makes
 * up a build, ticket or player. The network thread (so_yg.c) owns the UDP
 * socket: STUN before, the punch after.
 */
#ifndef SO_YGWS_H
#define SO_YGWS_H
#include "global.h"
#include "so_yg_msg.h"
#include "so_yg_ranked.h"
#include "so_yg_dbl.h"

#define SO_YG_SESSION_PATH "/slippi/yougame.json"
#define SO_YG_SITE_DEFAULT "https://yougame.co"
#define SO_YG_SLUG_DEFAULT "melee-unlocked"

typedef struct {
	char site[64];	/* https://host (http://host:port: a test site) */
	char slug[48];
	char version[32];	/* this copy's own version, as the ticket's copy_version */
	char build_path[64];	/* this program (its SHA-256 names the build to the site) */
	char build_sha[65];	/* or the SHA-256 given (tests) */
	char room[24];	/* a room's code; "" for the queue */
	char direct[24];	/* Direct: the opponent's code ("ABCD#123") */
	char lan[32], ext[32];	/* "a.b.c.d:port", "" when unknown */
	/* made on the network thread (so_entropy is not shared) */
	u64 token;	/* our probes carry it: nonzero */
	char match[40];	/* "yg-" + 16 hex: the match's id if we are seat 0 */
	char player_id[33];	/* 32 hex, this run's anonymous id */
	int ranked;	/* YouGame Ranked: the ranked queue, its room key, one best-of-3 set */
	char system[24];	/* the stand-in's system (SoConfig yg_system) */
	int guest;	/* tests: no sign-in */
	char compat[40];	/* tests: the room key instead of Melee Unlocked's */
	int signin_only;	/* the launcher's "YouGame account": sign in, name the account, stop */
	/* Doubles (so_yg_dbl.h): a home held in mode doubles, its search, the match room's setup */
	int doubles;
	char home[13];	/* the home's room code (made on the network thread) */
	int pick_ch, pick_color;	/* this player's fighter, for the home's pick */
	int friends;	/* a Friends room (so_ygf_*): `direct` names the friend whose room it is */
	char pass[12];	/* ...and its password, as typed ("" none given) */
} SoYgwsParams;

typedef enum {
	SO_YGWS_IDLE = 0,
	SO_YGWS_SIGNIN,	/* waiting for the player to approve the code */
	SO_YGWS_CONNECTING,	/* sign-in, build, ticket */
	SO_YGWS_QUEUED,
	SO_YGWS_ROOM,	/* in the match's room, exchanging candidates */
	SO_YGWS_PEER,	/* the opponent's candidate is here (so_ygws_take_peer) */
	SO_YGWS_FAILED,
	SO_YGWS_SIGNED_IN,	/* signin_only: done (so_ygws_saved_account names it) */
} SoYgwsState;

#define SO_YGWS_PEERS 3
typedef struct {
	int my_slot;	/* 0-based; 0 decides */
	SoYgSeat me, them;
	SoYgCand peer;
	u64 my_token;	/* our probes carry it */
	char match[40];	/* seat 0's "yg-..." */
	char my_name[48];
	/* every other seat of the match (1v1: them and peer; Doubles: three), by slot */
	int count;
	SoYgSeat others[SO_YGWS_PEERS];
	SoYgCand cands[SO_YGWS_PEERS];
	int doubles;
	SoYgdPlan plan;	/* Doubles: the setup every machine plays */
} SoYgwsPeer;

int so_ygws_start(const SoYgwsParams *params);
/* Leaves (never waits). */
void so_ygws_cancel(void);
SoYgwsState so_ygws_state(void);
/* SO_YGWS_PEER: copies the opponent once; returns 0, or < 0. */
int so_ygws_take_peer(SoYgwsPeer *out);
void so_ygws_error(char *out, int size);
/* A Friends room's match is over: the winner's port, or -1 (the room settles it as void) */
void so_ygws_friends_end(int winner);
/* That match was ended by the game (not a drop): its room is still ours */
int so_ygws_friends_ended(void);
/* The next match in the same room: this player locked in, with a new address and token */
void so_ygws_friends_go(const SoYgwsParams *params);
/* The search failed for want of the room's password: 1 with the friend's code */
int so_ygws_wants_password(char *code, int size);
/* SO_YGWS_SIGNIN: "Go to <url> and enter <code>" */
void so_ygws_signin_text(char *out, int size);
/* The sign-in's link with the code in it (empty when YouGame gave none) */
void so_ygws_signin_link(char *out, int size);
/* The launcher's thread: writes the sign-in the session kept for it (1 when it did) */
int so_ygws_flush_session(void);
/* The game's main thread, at its start: the saved sign-in read once (the session thread then never reads the card) */
void so_ygws_preload_session(void);
/* The room relay, when the punch found no way (yougame_link.cpp
 * own_udp_relay, yougame_room_relay.h): every seat says mu-relay-ok and
 * waits 5 s for the others; then the match's datagrams ride the room as
 * {t:"msg",d:{k:"mu.relay",s:<port>,p:[[<to port>,"<base64>"],...]}},
 * one message every 16 ms. so_ygws_relay_agree starts the agreement;
 * so_ygws_relay_state: 0 waiting, 1 on (so_socket's relay hook set), -1
 * not agreed. */
void so_ygws_relay_agree(void);
/* The sign-in kept on the card (SO_YG_SESSION_PATH): 1 with the account's
 * YouGame name in `name` ("" when not known yet), 0 when there is none.
 * Needs no session: the launcher's status line. */
int so_ygws_saved_account(char *name, int size);
/* The saved sign-in's account code (ABCD#123); 0 when none was saved */
int so_ygws_saved_code(char *code, int size);
/* Forgets it (the launcher's "sign in with another account"). */
void so_ygws_forget_account(void);
int so_ygws_relay_state(void);
void so_ygws_relay_off(void);
/* The punch's outcome, for the room (linkReport). */
void so_ygws_report(int ok, const char *via, u32 ms);
/* Ranked's set (so_yg_ranked.h), from the game thread: each game's first
 * frame with its key (so_ygr_game_key), its outcome, the local player
 * leaving, the opponent gone. The session thread sends what the set owes
 * and, when the search stops, stays in the room for its result (at most
 * SO_YGR_DRAIN_MS). Nothing happens outside a Ranked session. */
void so_ygws_ranked_game_start(const char *key);
void so_ygws_ranked_game_end(const SoYgrGame *g);
void so_ygws_ranked_quit(void);
/* The codeset's GameSetup ran (a step); its C2 (REPORT_SET_COMPLETE). */
void so_ygws_ranked_game_setup(void);
void so_ygws_ranked_complete(int end_mode);
void so_ygws_ranked_lost(void);
/* 1 in a Ranked session (`score` "Game 2 - 1:0"...), else 0; `over` 1 once
 * the set has its final or the room ended it. */
int so_ygws_ranked_status(char *score, int size, int *over);
#endif
