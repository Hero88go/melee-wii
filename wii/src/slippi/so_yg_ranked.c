/* slippi_online/so_yg_ranked.c
 * YouGame Ranked's set (see so_yg_ranked.h): Melee Unlocked's
 * yougame_ranked.h Set, line for line where it can be. No networking.
 */
#include "so_yg_ranked.h"
#include "so_platform.h"
#include "so_util.h"
#include "string.h"

/* ---- one game ------------------------------------------------------------ */

int so_ygr_game_winner(int end_method, int lras, int reported)
{
	/* Ranked has no LRA-Start: a No Contest is the online code ending the game
	 * for a disconnect, naming the other player as lras. */
	if (end_method == SO_YGR_END_NO_CONTEST)
		return lras == 0 || lras == 1 ? 1 - lras : -1;
	return reported == 0 || reported == 1 ? reported : -1;
}

void so_ygr_game_outcome(SoYgrGame *g, int end_method, int lras, int reported)
{
	memset(g, 0, sizeof(*g));
	g->winner = -1;
	g->end = end_method;
	g->lras = lras;
	g->stage = -1;
	g->chars[0] = g->chars[1] = -1;
	g->frames = -1;
	if (reported == -2)	/* a connected desync: void this game and replay */
		return;
	g->winner = so_ygr_game_winner(end_method, lras, reported);
	g->forfeit = end_method == SO_YGR_END_NO_CONTEST && g->winner >= 0;
}

int so_ygr_game_key(long long rng, int stage, char *out, int size)
{
	if (rng < 0 || rng > 0xFFFFFFFFll || stage < 0 || stage > 0xFFFF) {
		if (size > 0)
			out[0] = '\0';
		return 0;
	}
	return so_snprintf(out, size, "r%lx-s%d", (unsigned long)rng, stage);
}

/* ---- the set: helpers ------------------------------------------------------ */

static int find_game(const SoYgrSet *s, const char *id)
{
	int i;
	for (i = 0; i < s->ngames; i++)
		if (strcmp(s->games[i].id, id) == 0)
			return i;
	return -1;
}

static int find_result(const SoYgrSet *s, const char *id)
{
	int i;
	for (i = 0; i < s->nresults; i++)
		if (strcmp(s->results[i].id, id) == 0)
			return i;
	return -1;
}

static int valid_port(const SoYgrSet *s, int port)
{
	return port >= 0 && port < 2 && s->part[0][0] && s->part[1][0] && s->part[port][0];
}

static int port_of(const SoYgrSet *s, const char *participant)
{
	int port;
	if (!participant[0])
		return -1;
	for (port = 0; port < 2; port++)
		if (strcmp(s->part[port], participant) == 0)
			return port;
	return -1;
}

static int settled_winner(const SoYgrSet *s, const SoJson *m)
{
	SoJson ranking, first;
	char who[64];
	if (so_json_get_bool(m, "void", 0) || so_json_get_bool(m, "draw", 0))
		return -1;
	if (so_json_get(m, "ranking", &ranking) < 0 || so_json_type(&ranking) != SO_JSON_ARRAY ||
		so_json_count(&ranking) < 1 || so_json_at(&ranking, 0, &first) < 0 ||
		so_json_type(&first) != SO_JSON_STRING || so_json_string(&first, who, sizeof(who)) < 0)
		return -1;
	return port_of(s, who);
}

void so_ygr_wins(const SoYgrSet *s, int out[2])
{
	int i;
	out[0] = out[1] = 0;
	for (i = 0; i < s->nresults; i++)
		if (s->results[i].winner == 0 || s->results[i].winner == 1)
			out[s->results[i].winner]++;
}

static int fence_clear(const SoYgrSet *s)
{
	int i;
	for (i = 0; i < s->ngames; i++) {
		const SoYgrPending *p = &s->games[i];
		if ((p->has_report || p->refused) && !p->received)
			return 0;
	}
	return 1;
}

static void finish(SoYgrSet *s, int port)
{
	s->final_requested = 1;
	s->final_winner = valid_port(s, port) ? port : -1;
}

static void decide(SoYgrSet *s)
{
	int w[2], port;
	if (s->final_requested || !s->started)
		return;
	if (s->forfeit >= 0) {
		finish(s, s->forfeit);
		return;
	}
	so_ygr_wins(s, w);
	for (port = 0; port < 2; port++)
		if (w[port] >= SO_YGR_SET_WINS) {
			finish(s, port);
			return;
		}
	if (s->nresults >= SO_YGR_MAX_GAMES) {
		finish(s, -1);
		return;
	}
	if (!fence_clear(s))
		return;
	/* A normal C2 cannot award an early 1-0 set; an abnormal one voids it. */
	if (s->c2 > 0) {
		finish(s, -1);
		return;
	}
	if (s->quit) {
		s->conceded = 1;
		finish(s, valid_port(s, s->local) ? 1 - s->local : -1);
		return;
	}
	if (s->lost && s->lost_at && s->now >= s->lost_at + SO_YGR_LOST_CALLOFF_MS)
		finish(s, -1);
}

/* ---- the messages ---------------------------------------------------------- */

static int build(SoYgrSet *s, SoYgrMsg *out, int type, const SoYgrPending *p, int revision)
{
	SoJsonWriter w;
	memset(out, 0, sizeof(*out));
	out->type = type;
	if (p)
		strlcpy(out->id, p->id, sizeof(out->id));
	so_jw_init(&w, out->text, sizeof(out->text));
	so_jw_object_begin(&w);
	so_jw_key(&w, "t");
	switch (type) {
	case SO_YGR_BEGIN:
		so_jw_string(&w, "begin");
		so_jw_key(&w, "revision");
		so_jw_long(&w, revision);
		break;
	case SO_YGR_START:
		so_jw_string(&w, "game-start");
		so_jw_key(&w, "id");
		so_jw_string(&w, p->id);
		break;
	case SO_YGR_REPORT:
		so_jw_string(&w, "game-report");
		so_jw_key(&w, "id");
		so_jw_string(&w, p->id);
		if (valid_port(s, p->report_winner)) {
			so_jw_key(&w, "winner");
			so_jw_string(&w, s->part[p->report_winner]);
		} else {
			so_jw_key(&w, "void");
			so_jw_bool(&w, 1);
		}
		/* ranked::game_detail */
		so_jw_key(&w, "detail");
		so_jw_object_begin(&w);
		so_jw_key(&w, "end");
		so_jw_long(&w, p->game.end);
		so_jw_key(&w, "lras");
		so_jw_long(&w, p->game.lras);
		if (p->game.stage >= 0) {
			so_jw_key(&w, "stg");
			so_jw_long(&w, p->game.stage);
		}
		if (p->game.chars[0] >= 0 || p->game.chars[1] >= 0) {
			so_jw_key(&w, "char");
			so_jw_array_begin(&w);
			so_jw_long(&w, p->game.chars[0]);
			so_jw_long(&w, p->game.chars[1]);
			so_jw_array_end(&w);
		}
		if (p->game.frames >= 0) {
			so_jw_key(&w, "frm");
			so_jw_long(&w, p->game.frames);
		}
		so_jw_object_end(&w);
		break;
	case SO_YGR_FINISH:
		so_jw_string(&w, "finish");
		if (valid_port(s, s->final_winner)) {
			so_jw_key(&w, "winner");
			so_jw_string(&w, s->part[s->final_winner]);
		} else {
			so_jw_key(&w, "void");
			so_jw_bool(&w, 1);
		}
		break;
	}
	if (type != SO_YGR_BEGIN) {
		so_jw_key(&w, "matchId");
		so_jw_string(&w, s->match_id);
	}
	so_jw_object_end(&w);
	if (so_jw_finish(&w) < 0) {
		so_log("ranked: a message did not fit");
		return 0;
	}
	return 1;
}

/* 0: no game holds the receipt fence; -1: one holds it, nothing due; 1: `out`. */
static int next_game_message(SoYgrSet *s, SoYgrMsg *out, u32 now, int flush)
{
	int i;
	for (i = 0; i < s->ngames; i++) {
		SoYgrPending *p = &s->games[i];
		if (p->received)
			continue;
		if (p->refused)
			return -1;
		if (p->start_sent && !p->has_report && s->final_requested)
			continue;
		if (!p->start_sent) {
			if (flush || now >= p->start_at) {
				p->start_at = now + SO_YGR_RETRY_MS;
				return build(s, out, SO_YGR_START, p, 0) ? 1 : -1;
			}
		} else if (p->has_report && !p->sent && (flush || now >= p->report_at)) {
			p->report_at = now + SO_YGR_RETRY_MS;
			return build(s, out, SO_YGR_REPORT, p, 0) ? 1 : -1;
		}
		return -1;
	}
	return 0;
}

/* ---- the set ----------------------------------------------------------------- */

void so_ygr_init(SoYgrSet *s)
{
	memset(s, 0, sizeof(*s));
	s->local = -1;
	s->forfeit = -1;
	s->c2 = -1;
	s->final_winner = -1;
	s->result_winner = -1;
}

void so_ygr_configure(SoYgrSet *s, int local, const char *port1, const char *port2)
{
	s->local = local;
	strlcpy(s->part[0], port1 ? port1 : "", sizeof(s->part[0]));
	strlcpy(s->part[1], port2 ? port2 : "", sizeof(s->part[1]));
}

void so_ygr_start_game(SoYgrSet *s, const char *key)
{
	char base[SO_YGR_ID];
	unsigned attempt;
	if (!key)
		key = "";
	if (s->final_requested || s->closed)
		return;
	if (s->in_game && (!key[0] || strcmp(key, s->active_key) == 0))
		return;
	s->started = s->in_game = 1;
	s->games_started++;
	strlcpy(s->active_key, key, sizeof(s->active_key));
	if (key[0])
		strlcpy(base, key, sizeof(base));
	else
		so_snprintf(base, sizeof(base), "g%d-t0", s->games_started);
	strlcpy(s->active_id, base, sizeof(s->active_id));
	/* negotiated rng/stage pairs can repeat: both clients know the game's number */
	for (attempt = 0; find_game(s, s->active_id) >= 0; attempt++) {
		char suffix[24];
		int keep;
		if (attempt)
			so_snprintf(suffix, sizeof(suffix), "-g%d-%u", s->games_started, attempt);
		else
			so_snprintf(suffix, sizeof(suffix), "-g%d", s->games_started);
		keep = 64 - (int)strlen(suffix);
		if (keep > (int)strlen(base))
			keep = (int)strlen(base);
		memcpy(s->active_id, base, (u32)keep);
		strlcpy(s->active_id + keep, suffix, sizeof(s->active_id) - (u32)keep);
	}
	if (s->ngames >= SO_YGR_MAX_PENDING) {
		so_log("ranked: too many games in one set");
		return;
	}
	memset(&s->games[s->ngames], 0, sizeof(s->games[0]));
	strlcpy(s->games[s->ngames].id, s->active_id, SO_YGR_ID);
	s->ngames++;
}

void so_ygr_report_game(SoYgrSet *s, const SoYgrGame *g)
{
	SoYgrPending *p;
	int i;
	s->in_game = 0;
	if (s->final_requested || !s->started || s->closed)
		return;
	i = find_game(s, s->active_id);
	if (i < 0)
		return;
	p = &s->games[i];
	if (p->has_report || p->refused)
		return;
	p->has_report = 1;
	p->report_winner = valid_port(s, g->winner) ? g->winner : -1;
	p->game = *g;
	if (find_result(s, s->active_id) >= 0)
		p->received = 1;
	if (g->forfeit && valid_port(s, g->winner) && s->forfeit < 0)
		s->forfeit = g->winner;
	decide(s);
}

void so_ygr_complete(SoYgrSet *s, int end_mode)
{
	if (!s->started || s->c2 >= 0)
		return;
	s->c2 = end_mode;
	decide(s);
}

void so_ygr_quit(SoYgrSet *s)
{
	if (!s->started || s->quit || s->lost)
		return;
	s->quit = 1;
	decide(s);
}

void so_ygr_lost(SoYgrSet *s, u32 now)
{
	if (!s->started || s->quit || s->lost)
		return;
	s->lost = 1;
	s->lost_at = now;
	decide(s);
}

void so_ygr_set_game_setup(SoYgrSet *s)
{
	s->game_setup = 1;
}

int so_ygr_due(SoYgrSet *s, u32 now, int host, int revision, SoYgrMsg *out)
{
	int i, r;
	s->now = now;
	if (s->lost && !s->lost_at)
		s->lost_at = now;
	for (i = 0; i < s->ngames; i++) {
		SoYgrPending *p = &s->games[i];
		if (!s->settled && !s->closed && p->refused && !p->received && now >= p->recovery_until) {
			/* no authoritative outcome: end cleanly, never make up a receipt */
			s->recovery_failed = s->cleanup = 1;
			if (!s->final_requested)
				finish(s, -1);
		}
	}
	decide(s);
	if (s->game_setup && (s->final_requested || s->settled)) {
		if (!s->cleanup_at)
			s->cleanup_at = now + SO_YGR_CLEANUP_MS;
		if (now >= s->cleanup_at)
			s->cleanup = 1;
	}
	if (!s->started || s->settled || s->closed || s->conceded)
		return 0;
	if (!s->match_id[0]) {
		if (!s->waiting_since)
			s->waiting_since = now;
		if (now - s->waiting_since >= SO_YGR_START_WAIT_MS) {
			s->orphaned = 1;
			return 0;
		}
		if (host && !s->begin_dead && (s->begin_tries == 0 || now >= s->begin_at)) {
			s->begin_at = now + SO_YGR_RETRY_MS;
			if (++s->begin_tries >= SO_YGR_BEGIN_TRIES)
				s->begin_dead = 1;
			return build(s, out, SO_YGR_BEGIN, NULL, revision);
		}
		return 0;
	}
	if (!s->recovery_failed && (r = next_game_message(s, out, now, 0)) != 0)
		return r > 0;
	if (s->final_requested && !s->final_dead && now >= s->final_at) {
		s->final_at = now + SO_YGR_RETRY_MS;
		return build(s, out, SO_YGR_FINISH, NULL, 0);
	}
	return 0;
}

int so_ygr_flush(SoYgrSet *s, SoYgrMsg *out)
{
	int r;
	if (!s->match_id[0] || s->settled || s->closed)
		return 0;
	if (!s->recovery_failed && (r = next_game_message(s, out, 0, 1)) != 0)
		return r > 0;
	if (s->final_requested && !s->final_dead && !s->final_sent)
		return build(s, out, SO_YGR_FINISH, NULL, 0);
	return 0;
}

void so_ygr_sent(SoYgrSet *s, const SoYgrMsg *m)
{
	int i;
	if (m->type == SO_YGR_FINISH) {
		s->final_sent = 1;
		return;
	}
	i = find_game(s, m->id);
	if (i < 0)
		return;
	if (m->type == SO_YGR_START)
		s->games[i].start_sent = 1;
	if (m->type == SO_YGR_REPORT)
		s->games[i].sent = 1;
}

void so_ygr_rejoined(SoYgrSet *s)
{
	int i;
	for (i = 0; i < s->ngames; i++) {
		SoYgrPending *p = &s->games[i];
		if (p->received || p->refused)
			continue;
		if (p->start_retried || p->report_retried)
			return;
		if (p->start_sent && !p->start_answered) {
			p->start_sent = 0;
			p->start_at = 0;
		}
		if (p->sent) {
			p->sent = 0;
			p->report_at = 0;
		}
		return;
	}
}

int so_ygr_receive(SoYgrSet *s, const SoJson *m)
{
	char t[24], mid[64], id[SO_YGR_ID];
	int i;
	so_json_get_string(m, "t", t, sizeof(t), "");
	if (strcmp(t, "start") == 0 && !s->match_id[0]) {
		so_json_get_string(m, "matchId", s->match_id, sizeof(s->match_id), "");
		if (s->match_id[0])
			s->orphaned = 0;	/* late, but before the pair broke up: play on */
		return 0;
	}
	so_json_get_string(m, "matchId", mid, sizeof(mid), "");
	if (!s->match_id[0] || strcmp(mid, s->match_id) != 0)
		return 0;
	if (strcmp(t, "game-result") == 0) {
		so_json_get_string(m, "id", id, sizeof(id), "");
		if (!id[0])
			return 0;
		if (find_result(s, id) < 0 && s->nresults < SO_YGR_MAX_RESULTS) {	/* a repeated receipt counts once */
			strlcpy(s->results[s->nresults].id, id, SO_YGR_ID);
			s->results[s->nresults].winner = settled_winner(s, m);
			s->nresults++;
		}
		i = find_game(s, id);
		if (i >= 0) {
			s->games[i].start_answered = 1;
			s->games[i].received = 1;
		}
		decide(s);
	} else if (strcmp(t, "result") == 0 && !s->settled) {
		SoJson r;
		s->settled = 1;
		s->result_void = so_json_get_bool(m, "void", 0) || so_json_get_bool(m, "draw", 0);
		s->result_winner = s->result_void ? -1 : settled_winner(s, m);
		/* this device's rating change (the result event's myRating {before, after}) */
		if (so_json_get(m, "myRating", &r) == 0 && so_json_type(&r) == SO_JSON_OBJECT) {
			s->rating_before = (int)so_json_get_long(&r, "before", 0);
			s->rating_after = (int)so_json_get_long(&r, "after", 0);
			s->has_rating = s->rating_after > 0;
		}
		return 1;
	}
	return 0;
}

void so_ygr_refused(SoYgrSet *s, const SoJson *m, u32 now)
{
	char action[24], id[SO_YGR_ID], code[32];
	int i, start;
	SoYgrPending *p;
	u8 *retried;
	if (now < s->now)
		now = s->now;
	so_json_get_string(m, "action", action, sizeof(action), "");
	if (strcmp(action, "begin") == 0)
		return;	/* a roster may still be settling; the begin cap bounds retries */
	if (strcmp(action, "finish") == 0) {
		s->final_dead = 1;
		return;
	}
	start = strcmp(action, "game-start") == 0;
	if (!start && strcmp(action, "game-report") != 0)
		return;
	so_json_get_string(m, "id", id, sizeof(id), "");
	i = find_game(s, id);
	if (i < 0 || s->games[i].refused || s->games[i].received)
		return;
	p = &s->games[i];
	so_json_get_string(m, "code", code, sizeof(code), "");
	retried = start ? &p->start_retried : &p->report_retried;
	if (strcmp(code, "not_started") == 0 && !*retried) {
		*retried = 1;
		if (start) {
			p->start_sent = 0;
			p->start_at = now + SO_YGR_RETRY_MS;
		} else {
			p->sent = 0;
			p->report_at = now + SO_YGR_RETRY_MS;
		}
	} else {
		/* already_recorded is not a receipt: wait for the real game-result */
		p->refused = 1;
		p->recovery_until = now + SO_YGR_RECOVERY_MS;
	}
	decide(s);
}

void so_ygr_room_closed(SoYgrSet *s)
{
	s->closed = 1;
}

int so_ygr_over(const SoYgrSet *s)
{
	return s->final_requested || s->settled || s->closed || s->orphaned;
}

int so_ygr_leaves_at_once(const SoYgrSet *s)
{
	return s->conceded;
}

int so_ygr_needs_drain(const SoYgrSet *s)
{
	return s->match_id[0] && !s->settled && !s->closed;
}

int so_ygr_awaiting_receipt(const SoYgrSet *s)
{
	if (s->settled || s->closed || !s->match_id[0])
		return 0;
	return !fence_clear(s);
}

int so_ygr_release_pair(const SoYgrSet *s)
{
	if (s->lost)
		return 1;
	if (s->cleanup || s->closed || s->orphaned || s->quit)
		return so_ygr_over(s);
	return s->game_setup ? s->c2 >= 0 && s->settled : so_ygr_over(s);
}

void so_ygr_score_text(const SoYgrSet *s, char *out, int size)
{
	int w[2], local, game;
	so_ygr_wins(s, w);
	if (s->orphaned || s->closed || s->recovery_failed || (s->conceded && s->nresults == 0)) {
		strlcpy(out, "Set ended", (u32)size);
		return;
	}
	local = s->local == 1 ? 1 : 0;
	game = s->in_game ? s->games_started : s->games_started + 1;
	if (s->settled) {
		char rating[40] = "";
		if (s->has_rating)
			so_snprintf(rating, sizeof(rating), ", rating %d -> %d", s->rating_before, s->rating_after);
		if (s->result_void || s->result_winner < 0)
			so_snprintf(out, size, "Set void%s", rating);
		else
			so_snprintf(out, size, "Set %s - %d:%d%s", s->result_winner == local ? "won" : "lost", w[local], w[1 - local],
				rating);
		return;
	}
	if (so_ygr_over(s))
		so_snprintf(out, size, "Final score - %d:%d", w[local], w[1 - local]);
	else
		so_snprintf(out, size, "Game %d - %d:%d", game < 1 ? 1 : game, w[local], w[1 - local]);
}
