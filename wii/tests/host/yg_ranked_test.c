/* YouGame Ranked set tests (so_yg_ranked.c): Melee Unlocked's own cases
 * (port/tests/yougame_ranked_test.cpp: first_to_two, winner_who_leaves,
 * forfeits_and_leaving, refusals), translated to C. Run natively and
 * big-endian (qemu-ppc). */
#include <stdio.h>
#include <string.h>
#include "so_yg_ranked.h"
#include "so_util.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

void so_log(const char *fmt, ...)
{
	(void)fmt;
}

typedef struct {
	SoYgrSet set;
	u32 now;
	int host;
	int begins;
	char last_finish[SO_YGR_MSG];
} Room;

static void room_init(Room *r, int local)
{
	memset(r, 0, sizeof(*r));
	so_ygr_init(&r->set);
	so_ygr_configure(&r->set, local, "participant-a", "participant-b");
	r->now = 1;
	r->host = 1;
}

/* One pump turn: what is due, sent successfully. A first-frame start is
 * followed by another turn, as Melee Unlocked's FakeRoom does. */
static int tick(Room *r, SoYgrMsg *out)
{
	SoYgrMsg m;
	if (!so_ygr_due(&r->set, r->now, r->host, 7, &m))
		return 0;
	so_ygr_sent(&r->set, &m);
	if (m.type == SO_YGR_BEGIN)
		r->begins++;
	if (m.type == SO_YGR_FINISH) {
		if (r->last_finish[0])
			CHECK(strcmp(r->last_finish, m.text) == 0);	/* one final per set */
		strlcpy(r->last_finish, m.text, sizeof(r->last_finish));
	}
	if (m.type == SO_YGR_START)
		return tick(r, out);
	if (out)
		*out = m;
	return 1;
}

static int field(const char *text, const char *key, char *out, int size)
{
	SoJson doc;
	if (so_json_parse(&doc, text, (u32)strlen(text)) < 0)
		return -1;
	so_json_get_string(&doc, key, out, size, "");
	return 0;
}

static int is(const SoYgrMsg *m, const char *t, const char *key, const char *value)
{
	char v[96];
	if (field(m->text, "t", v, sizeof(v)) < 0 || strcmp(v, t) != 0)
		return 0;
	if (!key)
		return 1;
	field(m->text, key, v, sizeof(v));
	return strcmp(v, value) == 0;
}

static int is_void_finish(const SoYgrMsg *m)
{
	SoJson doc;
	if (!is(m, "finish", "matchId", "set-1") || so_json_parse(&doc, m->text, (u32)strlen(m->text)) < 0)
		return 0;
	return so_json_get_bool(&doc, "void", 0);
}

static void feed(Room *r, const char *text)
{
	SoJson doc;
	CHECK(so_json_parse(&doc, text, (u32)strlen(text)) == 0);
	so_ygr_receive(&r->set, &doc);
}

static int feed_ret(Room *r, const char *text)
{
	SoJson doc;
	if (so_json_parse(&doc, text, (u32)strlen(text)) < 0)
		return -1;
	return so_ygr_receive(&r->set, &doc);
}

static void start(Room *r)
{
	SoYgrMsg m;
	so_ygr_start_game(&r->set, "");
	if (r->host) {
		CHECK(tick(r, &m) == 1 && strcmp(m.text, "{\"t\":\"begin\",\"revision\":7}") == 0);
	} else {
		CHECK(tick(r, &m) == 0);	/* only the room's host asks for the match */
	}
	feed(r, "{\"t\":\"start\",\"matchId\":\"set-1\"}");
	tick(r, NULL);
}

static void game(Room *r, int winner, int forfeit)
{
	SoYgrGame g;
	so_ygr_start_game(&r->set, "");	/* a no-op while start() already began game 1 */
	tick(r, NULL);
	so_ygr_game_outcome(&g, forfeit ? 7 : 2, forfeit ? 1 - winner : -1, winner);
	g.winner = winner;
	g.forfeit = forfeit;
	g.stage = 31;
	g.chars[0] = 2;
	g.chars[1] = 20;
	g.frames = 1800;
	so_ygr_report_game(&r->set, &g);
}

static void receipt(Room *r, const char *id, int winner)
{
	char text[256];
	if (winner < 0)
		so_snprintf(text, sizeof(text),
			"{\"t\":\"game-result\",\"matchId\":\"set-1\",\"id\":\"%s\",\"void\":true,\"ranking\":[\"participant-a\",\"participant-b\"]}", id);
	else
		so_snprintf(text, sizeof(text), "{\"t\":\"game-result\",\"matchId\":\"set-1\",\"id\":\"%s\",\"ranking\":[\"%s\",\"%s\"]}",
			id, winner == 0 ? "participant-a" : "participant-b", winner == 0 ? "participant-b" : "participant-a");
	feed(r, text);
}

static void units(void)
{
	SoYgrGame g;
	char key[48];
	CHECK(so_ygr_game_winner(7, 1, -1) == 0);	/* a No Contest naming port 2: port 1 wins */
	CHECK(so_ygr_game_winner(7, 0, 0) == 1);
	CHECK(so_ygr_game_winner(7, -1, 0) == -1);
	CHECK(so_ygr_game_winner(2, -1, 1) == 1);	/* the report's winnerIdx */
	CHECK(so_ygr_game_winner(0, -1, 5) == -1);
	CHECK(so_ygr_game_winner(1, -1, -1) == -1);	/* a tied time-out */
	CHECK(so_ygr_game_winner(1, -1, 1) == 1);
	so_ygr_game_outcome(&g, 1, -1, -2);
	CHECK(g.winner == -1 && !g.forfeit);	/* a desync */
	so_ygr_game_outcome(&g, 7, 1, -3);
	CHECK(g.winner == 0 && g.forfeit);	/* a disconnect naming port 2 */
	CHECK(so_ygr_game_key(0x1a2b, 32, key, sizeof(key)) > 0 && strcmp(key, "r1a2b-s32") == 0);
	CHECK(so_ygr_game_key(-1, 32, key, sizeof(key)) == 0 && !key[0]);
	CHECK(so_ygr_game_key(5, -1, key, sizeof(key)) == 0 && !key[0]);
	CHECK(so_ygr_game_key(0xFFFFFFFFll, 3, key, sizeof(key)) > 0 && strcmp(key, "rffffffff-s3") == 0);
}

static void first_to_two(void)
{
	static const int sets[3][3] = { { 0, 0, -9 }, { 0, 1, 0 }, { 1, 0, 1 } };
	int s, i, n;
	Room r;
	SoYgrMsg m, fin, again;
	for (s = 0; s < 3; s++) {
		room_init(&r, 0);
		start(&r);
		n = sets[s][2] == -9 ? 2 : 3;
		for (i = 0; i < n; i++) {
			char id[16];
			int w = sets[s][i];
			so_snprintf(id, sizeof(id), "g%d-t0", i + 1);
			game(&r, w, 0);
			CHECK(tick(&r, &m) == 1 && is(&m, "game-report", "id", id));
			CHECK(is(&m, "game-report", "winner", w == 0 ? "participant-a" : "participant-b"));
			CHECK(is(&m, "game-report", "matchId", "set-1"));
			CHECK(so_ygr_awaiting_receipt(&r.set) && !r.set.final_requested);
			r.now += 2000;
			CHECK(tick(&r, NULL) == 0);	/* subgames are sent once, never replayed */
			receipt(&r, id, w);
			receipt(&r, id, w);	/* re-broadcast: counts once */
			CHECK(!so_ygr_awaiting_receipt(&r.set));
			CHECK(r.set.final_requested == (i + 1 == n));
		}
		CHECK(tick(&r, &fin) == 1 && is(&fin, "finish", "winner", sets[s][n - 1] == 0 ? "participant-a" : "participant-b"));
		CHECK(is(&fin, "finish", "matchId", "set-1"));
		so_ygr_complete(&r.set, 0);	/* a C2 after first-to-2 adds nothing */
		so_ygr_quit(&r.set);	/* nor does leaving after it */
		so_ygr_lost(&r.set, 0);
		r.now += 2000;
		CHECK(tick(&r, &again) == 1 && strcmp(again.text, fin.text) == 0);
		CHECK(so_ygr_needs_drain(&r.set) && !so_ygr_leaves_at_once(&r.set));
		CHECK(feed_ret(&r, "{\"t\":\"result\",\"matchId\":\"stale-set\"}") == 0);
		CHECK(feed_ret(&r, "{\"t\":\"result\",\"matchId\":\"set-1\"}") == 1);
		CHECK(feed_ret(&r, "{\"t\":\"result\",\"matchId\":\"set-1\"}") == 0);
		CHECK(tick(&r, NULL) == 0 && !so_ygr_needs_drain(&r.set));
		CHECK(r.begins == 1);
	}
	/* frame 1 repeats while waiting for the opponent: one game */
	room_init(&r, 0);
	start(&r);
	so_ygr_start_game(&r.set, "");
	so_ygr_start_game(&r.set, "");
	CHECK(r.set.games_started == 1);
	{
		SoYgrGame g;
		so_ygr_game_outcome(&g, 2, -1, 0);
		so_ygr_report_game(&r.set, &g);
	}
	so_ygr_start_game(&r.set, "");
	so_ygr_start_game(&r.set, "");
	so_ygr_start_game(&r.set, "");
	CHECK(r.set.games_started == 2);
	/* voids and draws do not count; nine settled games without a winner: void */
	room_init(&r, 0);
	start(&r);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g1-t0", -1);
	game(&r, 1, 0); tick(&r, NULL); receipt(&r, "g2-t0", 1);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g3-t0", 0);
	CHECK(!r.set.final_requested);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g4-t0", 0);
	CHECK(r.set.final_requested && tick(&r, &m) == 1 && is(&m, "finish", "winner", "participant-a"));
	room_init(&r, 0);
	start(&r);
	for (i = 1; i <= SO_YGR_MAX_GAMES; i++) {
		char id[16];
		so_snprintf(id, sizeof(id), "g%d-t0", i);
		game(&r, -1, 0);
		tick(&r, NULL);
		receipt(&r, id, -1);
	}
	CHECK(r.set.final_requested && tick(&r, &m) == 1 && is_void_finish(&m));
	/* the negotiated key names the games, as Melee Unlocked's game_key does */
	room_init(&r, 0);
	start(&r);
	so_ygr_start_game(&r.set, "r1a2b-s32");
	CHECK(tick(&r, NULL) == 0 && strcmp(r.set.games[r.set.ngames - 1].id, "r1a2b-s32") == 0);
	printf("yg_ranked: first to two (2-0, 2-1), receipts once, voids and the game cap: %s\n", failures ? "FAIL" : "ok");
}

static void winner_who_leaves(void)
{
	Room r;
	SoYgrMsg m;
	room_init(&r, 0);
	start(&r);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g1-t0", 0);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g2-t0", 0);
	so_ygr_quit(&r.set);
	CHECK(tick(&r, &m) == 1 && is(&m, "finish", "winner", "participant-a") && !so_ygr_leaves_at_once(&r.set));
	room_init(&r, 0);
	start(&r);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g1-t0", 0);
	game(&r, 0, 0); tick(&r, NULL);
	so_ygr_quit(&r.set);
	CHECK(!r.set.final_requested && !so_ygr_leaves_at_once(&r.set));
	receipt(&r, "g2-t0", 0);
	CHECK(tick(&r, &m) == 1 && is(&m, "finish", "winner", "participant-a"));
	printf("yg_ranked: a winner who leaves keeps the set: %s\n", failures ? "FAIL" : "ok");
}

static void forfeits_and_leaving(void)
{
	Room r;
	SoYgrMsg m;
	int local;
	for (local = 0; local < 2; local++) {
		room_init(&r, local);
		r.host = local == 0;
		start(&r);
		game(&r, 1, 0); tick(&r, NULL); receipt(&r, "g1-t0", 1);
		game(&r, 0, 1);
		CHECK(r.set.final_requested && so_ygr_over(&r.set));
		CHECK(tick(&r, &m) == 1 && is(&m, "game-report", NULL, NULL));	/* the final waits for the receipt */
		receipt(&r, "g2-t0", 0);
		CHECK(tick(&r, &m) == 1 && is(&m, "finish", "winner", "participant-a"));
	}
	/* quit between games: concedes, and leaves at once */
	room_init(&r, 1);
	r.host = 0;
	start(&r);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g1-t0", 0);
	so_ygr_quit(&r.set);
	CHECK(so_ygr_leaves_at_once(&r.set));
	CHECK(so_ygr_flush(&r.set, &m) == 1 && is(&m, "finish", "winner", "participant-a"));
	/* the connection broke: neither side claims; the room decides */
	room_init(&r, 0);
	start(&r);
	game(&r, 1, 0); tick(&r, NULL); receipt(&r, "g1-t0", 1);
	so_ygr_lost(&r.set, 0);
	CHECK(tick(&r, NULL) == 0 && !r.set.final_requested && !so_ygr_leaves_at_once(&r.set));
	CHECK(so_ygr_needs_drain(&r.set));
	r.now += SO_YGR_LOST_CALLOFF_MS - 1;
	CHECK(tick(&r, NULL) == 0 && !r.set.final_requested);
	CHECK(feed_ret(&r, "{\"t\":\"result\",\"matchId\":\"set-1\"}") == 1);
	CHECK(tick(&r, NULL) == 0 && !so_ygr_needs_drain(&r.set));
	/* still in the room at the call-off: void */
	room_init(&r, 1);
	r.host = 0;
	start(&r);
	game(&r, 1, 0); tick(&r, NULL); receipt(&r, "g1-t0", 1);
	so_ygr_lost(&r.set, 0);
	tick(&r, NULL);
	r.now += SO_YGR_LOST_CALLOFF_MS;
	CHECK(tick(&r, &m) == 1 && is_void_finish(&m));
	/* stamped when lost */
	room_init(&r, 0);
	start(&r);
	game(&r, 1, 0); tick(&r, NULL); receipt(&r, "g1-t0", 1);
	so_ygr_lost(&r.set, r.now);
	r.now += SO_YGR_LOST_CALLOFF_MS;
	CHECK(tick(&r, &m) == 1 && is_void_finish(&m));
	/* lost with its own report waiting: the receipt may still decide */
	room_init(&r, 1);
	r.host = 0;
	start(&r);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g1-t0", 0);
	game(&r, 0, 0); tick(&r, NULL);
	so_ygr_lost(&r.set, 0);
	CHECK(!r.set.final_requested);
	receipt(&r, "g2-t0", 0);
	CHECK(tick(&r, &m) == 1 && is(&m, "finish", "winner", "participant-a"));
	/* status 40 before any game: nothing to concede, nothing to drain */
	room_init(&r, 0);
	so_ygr_quit(&r.set);
	CHECK(tick(&r, NULL) == 0 && !so_ygr_needs_drain(&r.set));
	room_init(&r, 0);
	r.host = 0;
	so_ygr_start_game(&r.set, "");
	so_ygr_quit(&r.set);
	CHECK(!so_ygr_needs_drain(&r.set) && so_ygr_flush(&r.set, &m) == 0);
	printf("yg_ranked: No Contest forfeits, quit concedes, lost waits for the room: %s\n", failures ? "FAIL" : "ok");
}

static void refusals(void)
{
	Room r;
	SoYgrMsg m;
	SoJson doc;
	static const char refused[] = "{\"t\":\"refused\",\"action\":\"game-report\",\"id\":\"g1-t0\",\"error\":\"Invalid result detail\"}";
	static const char not_started[] = "{\"t\":\"refused\",\"action\":\"game-report\",\"id\":\"g1-t0\",\"code\":\"not_started\"}";
	room_init(&r, 0);
	start(&r);
	game(&r, 0, 0);
	tick(&r, NULL);
	CHECK(so_json_parse(&doc, refused, sizeof(refused) - 1) == 0);
	so_ygr_refused(&r.set, &doc, r.now);
	CHECK(so_ygr_awaiting_receipt(&r.set));
	r.now += SO_YGR_GRACE_MS;
	tick(&r, NULL);
	CHECK(so_ygr_awaiting_receipt(&r.set));
	r.now += SO_YGR_RECOVERY_MS;
	tick(&r, NULL);
	CHECK(so_ygr_release_pair(&r.set) && !r.set.settled);
	/* not_started: one delayed retry of the same report */
	room_init(&r, 0);
	start(&r);
	game(&r, 0, 0);
	CHECK(tick(&r, &m) == 1 && is(&m, "game-report", "id", "g1-t0"));
	CHECK(so_json_parse(&doc, not_started, sizeof(not_started) - 1) == 0);
	so_ygr_refused(&r.set, &doc, r.now);
	CHECK(tick(&r, NULL) == 0);
	r.now += SO_YGR_RETRY_MS;
	CHECK(tick(&r, &m) == 1 && is(&m, "game-report", "id", "g1-t0"));
	so_ygr_refused(&r.set, &doc, r.now);	/* the second refusal is final */
	CHECK(r.set.games[0].refused);
	/* the begin repeats every 2 s, at most 15 times; no match after 35 s: orphaned */
	room_init(&r, 0);
	so_ygr_start_game(&r.set, "");
	{
		int i, begins = 0;
		for (i = 0; i < 40; i++) {
			if (tick(&r, &m) == 1 && m.type == SO_YGR_BEGIN)
				begins++;
			r.now += 1000;
		}
		CHECK(begins == SO_YGR_BEGIN_TRIES);
		CHECK(r.set.orphaned && so_ygr_over(&r.set));
	}
	printf("yg_ranked: refusals, retries and an unstarted room: %s\n", failures ? "FAIL" : "ok");
}

static void results(void)
{
	Room r;
	char text[64];
	/* the room's verdict and rating, from this seat: a forfeit win reads as a win */
	room_init(&r, 1);
	r.host = 0;
	start(&r);
	game(&r, 0, 0); tick(&r, NULL); receipt(&r, "g1-t0", 0);
	feed(&r, "{\"t\":\"result\",\"matchId\":\"set-1\",\"ranking\":[\"participant-b\",\"participant-a\"],\"myRating\":{\"before\":1000,\"after\":1016}}");
	so_ygr_score_text(&r.set, text, sizeof(text));
	CHECK(strcmp(text, "Set won - 0:1, rating 1000 -> 1016") == 0);
	room_init(&r, 0);
	start(&r);
	feed(&r, "{\"t\":\"result\",\"matchId\":\"set-1\",\"void\":true,\"ranking\":[]}");
	so_ygr_score_text(&r.set, text, sizeof(text));
	CHECK(strcmp(text, "Set void") == 0);
	printf("yg_ranked: the room's result and rating: %s\n", failures ? "FAIL" : "ok");
}

int main(void)
{
	units();
	first_to_two();
	winner_who_leaves();
	forfeits_and_leaving();
	refusals();
	results();
	printf("yg_ranked_test: %s\n", failures ? "FAILED" : "ok");
	return failures ? 1 : 0;
}
