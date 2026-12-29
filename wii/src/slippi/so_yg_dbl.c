/* slippi_online/so_yg_dbl.c
 * YouGame Doubles' messages (see so_yg_dbl.h). Every frame this writes lists
 * its keys sorted, as Melee Unlocked's nlohmann dump does, so the bytes are
 * the same as its game's (tests/host/yg_dbl_mu_check.cpp compares them).
 */
#include "so_yg_dbl.h"
#include "so_util.h"
#include "string.h"
#ifndef SO_YGD_NO_LOG	/* (the frozen setup in the log; the pure host checks build without one) */
#include "so_platform.h"
#define SO_YGD_LOG so_log
#endif

#define FNV_OFFSET 0xCBF29CE484222325ull
#define FNV_PRIME 0x00000100000001B3ull

/* lobby::kDoublesStages */
static const int DOUBLES_STAGES[5] = { 3, 8, 28, 31, 32 };
/* mu_lobby_costumes_melee: Melee's own costume counts by fighter */
static const u8 COSTUMES[26] = { 6, 5, 4, 4, 6, 4, 5, 4, 5, 5, 4, 4, 5, 4, 4, 5, 5, 6, 5, 5, 4, 5, 5, 5, 4, 5 };

void so_ygd_settings_digest(const char *key, char out[24])
{
	static const char hex[] = "0123456789abcdef";
	u64 h = FNV_OFFSET;
	u32 n = (u32)strlen(key);
	int i;
	/* mu_fnv64_bytes: the length first, as 4 big-endian bytes */
	for (i = 3; i >= 0; i--) {
		h ^= (u8)(n >> (8 * i));
		h *= FNV_PRIME;
	}
	for (; *key; key++) {
		h ^= (u8)*key;
		h *= FNV_PRIME;
	}
	memcpy(out, "mu-s1-", 6);
	for (i = 0; i < 16; i++)
		out[6 + i] = hex[(h >> (4 * (15 - i))) & 0xF];
	out[22] = '\0';
}

void so_ygd_room_code(const u8 rnd[12], char out[13])
{
	static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
	int i;
	for (i = 0; i < 12; i++)
		out[i] = alphabet[rnd[i] % (sizeof(alphabet) - 1)];
	out[12] = '\0';
}

/* ---- the declaration (lobby_wire.h native_friends_declaration) ---- */

/* friends_mode_json(m): its options with id, min, max and teams, keys sorted */
static void mode_json(SoJsonWriter *w, int which)
{
	so_jw_object_begin(w);
	switch (which) {
	case 0:	/* {"ffa", 2, 6, true, false, {{"cpus", true}}} */
		so_jw_key(w, "cpus"); so_jw_bool(w, 1);
		so_jw_key(w, "id"); so_jw_string(w, "ffa");
		so_jw_key(w, "max"); so_jw_long(w, 6);
		so_jw_key(w, "min"); so_jw_long(w, 2);
		so_jw_key(w, "teams"); so_jw_bool(w, 1);
		break;
	case 1:	/* squad */
		so_jw_key(w, "cpus"); so_jw_bool(w, 0);
		so_jw_key(w, "id"); so_jw_string(w, "squad");
		so_jw_key(w, "max"); so_jw_long(w, 2);
		so_jw_key(w, "min"); so_jw_long(w, 2);
		so_jw_key(w, "ranked"); so_jw_bool(w, 0);
		so_jw_key(w, "squad"); so_jw_bool(w, 1);
		so_jw_key(w, "teams"); so_jw_bool(w, 1);
		break;
	case 2:	/* doubles */
		so_jw_key(w, "cpus"); so_jw_bool(w, 1);
		so_jw_key(w, "gameSeats"); so_jw_long(w, 1);
		so_jw_key(w, "id"); so_jw_string(w, "doubles");
		so_jw_key(w, "max"); so_jw_long(w, 4);
		so_jw_key(w, "min"); so_jw_long(w, 2);
		so_jw_key(w, "queueTeams"); so_jw_long(w, 2);
		so_jw_key(w, "ranked"); so_jw_bool(w, 0);
		so_jw_key(w, "rated"); so_jw_bool(w, 1);
		so_jw_key(w, "startAfter"); so_jw_long(w, 30);
		so_jw_key(w, "teams"); so_jw_bool(w, 1);
		break;
	case 3:	/* teams */
		so_jw_key(w, "cpus"); so_jw_bool(w, 1);
		so_jw_key(w, "gameSeats"); so_jw_long(w, 1);
		so_jw_key(w, "id"); so_jw_string(w, "teams");
		so_jw_key(w, "max"); so_jw_long(w, 6);
		so_jw_key(w, "min"); so_jw_long(w, 2);
		so_jw_key(w, "queueTeams"); so_jw_long(w, 2);
		so_jw_key(w, "teams"); so_jw_bool(w, 1);
		break;
	case 4:	/* singles */
		so_jw_key(w, "bestOf"); so_jw_long(w, 3);
		so_jw_key(w, "cpus"); so_jw_bool(w, 0);
		so_jw_key(w, "id"); so_jw_string(w, "singles");
		so_jw_key(w, "max"); so_jw_long(w, 2);
		so_jw_key(w, "min"); so_jw_long(w, 2);
		so_jw_key(w, "teams"); so_jw_bool(w, 0);
		so_jw_key(w, "winsRequired"); so_jw_long(w, 2);
		break;
	default:	/* meleevs */
		so_jw_key(w, "cpus"); so_jw_bool(w, 1);
		so_jw_key(w, "id"); so_jw_string(w, "meleevs");
		so_jw_key(w, "max"); so_jw_long(w, 6);	/* (Melee Unlocked since 12-14) */
		so_jw_key(w, "min"); so_jw_long(w, 4);
		so_jw_key(w, "ranked"); so_jw_bool(w, 0);
		so_jw_key(w, "teams"); so_jw_bool(w, 1);
		break;
	}
	so_jw_object_end(w);
}

static void declaration(SoJsonWriter *w)
{
	int i;
	so_jw_object_begin(w);
	so_jw_key(w, "chars"); so_jw_long(w, 26);
	so_jw_key(w, "colors"); so_jw_long(w, 6);
	so_jw_key(w, "fighters"); so_jw_long(w, 4);
	so_jw_key(w, "modes");
	so_jw_array_begin(w);
	for (i = 0; i < 6; i++)
		mode_json(w, i);
	so_jw_array_end(w);
	so_jw_key(w, "teams"); so_jw_long(w, 3);
	so_jw_object_end(w);
}

int so_ygd_declaration(char *out, int size)
{
	SoJsonWriter w;
	so_jw_init(&w, out, size);
	declaration(&w);
	return so_jw_finish(&w);
}

/* ---- tickets ---- */

/* The fields every Wii ticket carries (so_yg_ticket_body's), sorted with the rest by the caller */
static void ticket_common_a(SoJsonWriter *w, const SoYgdTicket *t)
{
	so_jw_key(w, "anonymous");
	so_jw_bool(w, t->guest);
}

static int hold_body(char *out, int size, const SoYgdTicket *t, const char *room, const char *mode)
{
	SoJsonWriter w;
	so_jw_init(&w, out, size);
	so_jw_object_begin(&w);
	ticket_common_a(&w, t);
	if (t->stand_in) {
		so_jw_key(&w, "copy_by");
		so_jw_string(&w, "listing");
	}
	if (t->version && t->version[0]) {
		so_jw_key(&w, "copy_version");
		so_jw_string(&w, t->version);
	}
	so_jw_key(&w, "links");
	so_jw_bool(&w, 0);
	so_jw_key(&w, "links_flag");
	so_jw_long(&w, 1);
	/* the launcher's hold (launcher_yougame.cpp mpFriend hold): one seat a computer, the declaration */
	so_jw_key(&w, "lobby");
	so_jw_object_begin(&w);
	so_jw_key(&w, "compatibility"); so_jw_string(&w, SO_YGD_KEY);
	so_jw_key(&w, "friends"); declaration(&w);
	so_jw_key(&w, "maxLocalPlayers"); so_jw_long(&w, 1);
	so_jw_key(&w, "minPlayers"); so_jw_long(&w, 2);
	so_jw_key(&w, "version"); so_jw_long(&w, 1);
	so_jw_object_end(&w);
	so_jw_key(&w, "mode"); so_jw_string(&w, mode);
	so_jw_key(&w, "name"); so_jw_string(&w, t->name && t->name[0] ? t->name : "Player");
	so_jw_key(&w, "native_build"); so_jw_string(&w, t->build);
	so_jw_key(&w, "player_id"); so_jw_string(&w, t->player_id);
	so_jw_key(&w, "players"); so_jw_long(&w, 6);
	so_jw_key(&w, "queue"); so_jw_string(&w, "private");
	so_jw_key(&w, "room"); so_jw_string(&w, room);
	so_jw_key(&w, "slug"); so_jw_string(&w, t->slug);
	so_jw_object_end(&w);
	return so_jw_finish(&w);
}

int so_ygd_hold_body(char *out, int size, const SoYgdTicket *t, const char *room)
{
	return hold_body(out, size, t, room, "doubles");
}

int so_ygf_ticket_body(char *out, int size, const SoYgdTicket *t, const char *room)
{
	return hold_body(out, size, t, room, "ffa");
}

int so_ygd_search_body(char *out, int size, const SoYgdTicket *t, const char *room)
{
	SoJsonWriter w;
	so_jw_init(&w, out, size);
	so_jw_object_begin(&w);
	ticket_common_a(&w, t);
	if (t->stand_in) {
		so_jw_key(&w, "copy_by");
		so_jw_string(&w, "listing");
	}
	if (t->version && t->version[0]) {
		so_jw_key(&w, "copy_version");
		so_jw_string(&w, t->version);
	}
	/* friends::search_ticket: the declared mode's own words */
	so_jw_key(&w, "friends_mode");
	mode_json(&w, 2);
	so_jw_key(&w, "links");
	so_jw_bool(&w, 0);
	so_jw_key(&w, "links_flag");
	so_jw_long(&w, 1);
	so_jw_key(&w, "lobby");
	so_jw_object_begin(&w);
	so_jw_key(&w, "compatibility"); so_jw_string(&w, SO_YGD_KEY);
	so_jw_key(&w, "maxLocalPlayers"); so_jw_long(&w, 2);
	so_jw_key(&w, "minPlayers"); so_jw_long(&w, 2);
	so_jw_key(&w, "version"); so_jw_long(&w, 1);
	so_jw_object_end(&w);
	so_jw_key(&w, "mode"); so_jw_string(&w, "doubles");
	so_jw_key(&w, "name"); so_jw_string(&w, t->name && t->name[0] ? t->name : "Player");
	so_jw_key(&w, "native_build"); so_jw_string(&w, t->build);
	so_jw_key(&w, "player_id"); so_jw_string(&w, t->player_id);
	so_jw_key(&w, "players"); so_jw_long(&w, 4);
	so_jw_key(&w, "queue"); so_jw_string(&w, "casual");
	so_jw_key(&w, "ranked"); so_jw_bool(&w, 0);
	if (room && room[0]) {
		so_jw_key(&w, "room");
		so_jw_string(&w, room);
	}
	so_jw_key(&w, "slug"); so_jw_string(&w, t->slug);
	so_jw_object_end(&w);
	return so_jw_finish(&w);
}

/* ---- frames ---- */

int so_ygd_hello(char *out, int size, const char *settings)
{
	return so_snprintf(out, size,
		"{\"cardDigest\":\"" SO_YGD_CARD "\",\"op\":\"hello\",\"settingsDigest\":\"%s\",\"t\":\"yg.mu.lobby\",\"v\":1}",
		settings);
}

int so_ygd_pick(char *out, int size, int seat, int ch, int color, int team)
{
	return so_snprintf(out, size,
		"{\"char\":%d,\"color\":%d,\"op\":\"pick\",\"seat\":%d,\"t\":\"yg.mu.lobby\",\"team\":%d,\"v\":1}", ch, color,
		seat, team);
}

int so_ygd_rules(char *out, int size, long rev)
{
	return so_snprintf(out, size,
		"{\"mode\":\"doubles\",\"op\":\"rules\",\"rev\":%ld,\"rules\":{\"friendlyFire\":true,\"minutes\":8,"
		"\"mode\":\"stock\",\"pause\":false,\"stocks\":4,\"teams\":true},\"t\":\"yg.mu.lobby\",\"v\":1}", rev);
}

int so_ygd_close_seat(char *out, int size, int seat, long rev)
{
	return so_snprintf(out, size,
		"{\"kind\":\"closed\",\"op\":\"seat\",\"rev\":%ld,\"seat\":%d,\"t\":\"yg.mu.lobby\",\"v\":1}", rev, seat);
}

int so_ygd_search(char *out, int size, long rev)
{
	return so_snprintf(out, size, "{\"op\":\"start\",\"queue\":\"casual\",\"rev\":%ld,\"t\":\"yg.mu.lobby\",\"v\":1}",
		rev);
}

int so_ygd_cancel(char *out, int size)
{
	return so_snprintf(out, size, "{\"op\":\"cancel\",\"t\":\"yg.mu.lobby\",\"v\":1}");
}

int so_ygd_party_matched(char *out, int size, const char *generation)
{
	return so_snprintf(out, size, "{\"id\":\"%s\",\"t\":\"party-matched\"}", generation);
}

int so_ygd_begin(char *out, int size, long revision)
{
	return so_snprintf(out, size, "{\"revision\":%ld,\"t\":\"begin\"}", revision);
}

int so_ygd_selection(char *out, int size, int ch, int color, int team, const char *settings)
{
	return so_snprintf(out, size,
		"{\"d\":{\"cardDigest\":\"" SO_YGD_CARD "\",\"kind\":\"mu-selection\",\"mode\":\"doubles\",\"picks\":"
		"[{\"char\":%d,\"color\":%d,\"level\":0,\"local\":0,\"team\":%d}],\"settingsDigest\":\"%s\",\"squadBudget\":\"\","
		"\"v\":1},\"t\":\"msg\"}", ch, color, team, settings);
}

/* ---- reading ---- */

/* An integer value in [lo, hi] (whole numbers only, as integer_at) */
static int int_in(const SoJson *v, long lo, long hi, long *out)
{
	const char *p;
	long n = 0;
	int neg = 0, digits = 0;
	if (so_json_type(v) != SO_JSON_NUMBER)
		return 0;
	p = v->start;
	if (p < v->end && *p == '-') {
		neg = 1;
		p++;
	}
	for (; p < v->end; p++) {
		if (*p < '0' || *p > '9')
			return 0;	/* (a fraction or exponent: not an integer) */
		if (n > 100000000L)
			return 0;
		n = n * 10 + (*p - '0');
		digits++;
	}
	if (!digits)
		return 0;
	if (neg)
		n = -n;
	if (n < lo || n > hi)
		return 0;
	*out = n;
	return 1;
}

static int int_at(const SoJson *o, const char *key, long lo, long hi, long *out)
{
	SoJson v;
	return so_json_get(o, key, &v) == 0 && int_in(&v, lo, hi, out);
}

/* a u32 (the seed: 0 to 0xFFFFFFFF) */
static int u32_at(const SoJson *o, const char *key, u32 *out)
{
	SoJson v;
	const char *p;
	u64 n = 0;
	int digits = 0;
	if (so_json_get(o, key, &v) < 0 || so_json_type(&v) != SO_JSON_NUMBER)
		return 0;
	for (p = v.start; p < v.end; p++) {
		if (*p < '0' || *p > '9')
			return 0;
		n = n * 10 + (u64)(*p - '0');
		if (n > 0xFFFFFFFFull)
			return 0;
		digits++;
	}
	if (!digits)
		return 0;
	*out = (u32)n;
	return 1;
}

static int bool_at(const SoJson *o, const char *key, int *out)
{
	SoJson v;
	return so_json_get(o, key, &v) == 0 && so_json_bool(&v, out) == 0;
}

static int str_at(const SoJson *o, const char *key, char *out, int size)
{
	SoJson v;
	out[0] = '\0';
	if (so_json_get(o, key, &v) < 0 || so_json_type(&v) != SO_JSON_STRING)
		return 0;
	return so_json_string(&v, out, size) >= 0;
}

static int digest_ok(const char *s)
{
	int n = 0;
	for (; *s; s++, n++)
		if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-'))
			return 0;
	return n > 0 && n <= 64;
}

/* read_rules: 1 when they are Doubles' own (doubles_rules) */
static int rules_doubles(const SoJson *r)
{
	char mode[8];
	int teams, ff, pause;
	long stocks, minutes;
	if (so_json_type(r) != SO_JSON_OBJECT || !bool_at(r, "teams", &teams) || !bool_at(r, "friendlyFire", &ff) ||
	    !bool_at(r, "pause", &pause) || !str_at(r, "mode", mode, sizeof(mode)) || !int_at(r, "stocks", 1, 99, &stocks) ||
	    !int_at(r, "minutes", 0, 99, &minutes))
		return -1;
	return teams && ff && !pause && strcmp(mode, "stock") == 0 && stocks == 4 && minutes == 8;
}

typedef struct {
	int teams, ff, pause, time;
	long stocks, minutes;
	int squad;
} RoomRules;

/* read_rules: 1 when usable */
static int read_rules(const SoJson *r, RoomRules *o)
{
	char mode[8];
	memset(o, 0, sizeof(*o));
	if (so_json_type(r) != SO_JSON_OBJECT || !bool_at(r, "teams", &o->teams) || !bool_at(r, "friendlyFire", &o->ff) ||
	    !bool_at(r, "pause", &o->pause) || !str_at(r, "mode", mode, sizeof(mode)) ||
	    (strcmp(mode, "stock") != 0 && strcmp(mode, "time") != 0))
		return 0;
	o->time = mode[0] == 't';
	bool_at(r, "squad", &o->squad);
	return int_at(r, "stocks", 1, 99, &o->stocks) && int_at(r, "minutes", o->time ? 1 : 0, 99, &o->minutes);
}

static int read_pick(const SoJson *v, int *ch, int *color, int *team)
{
	long a, b, c = 0;
	SoJson t;
	if (so_json_type(v) != SO_JSON_OBJECT || !int_at(v, "char", 0, 25, &a) || !int_at(v, "color", 0, 5, &b))
		return 0;
	if (so_json_get(v, "team", &t) == 0 && !int_in(&t, 0, 2, &c))
		return 0;
	*ch = (int)a;
	*color = (int)b;
	*team = (int)c;
	return 1;
}

int so_ygd_state(const SoJson *frame, SoYgdState *out)
{
	SoJson m, seats, seat, v;
	char t[16], op[16], kind[8];
	long n, i, x;
	so_json_get_string(frame, "t", t, sizeof(t), "");
	if (strcmp(t, "welcome") == 0) {
		if (so_json_get(frame, "muLobby", &m) < 0 || so_json_type(&m) != SO_JSON_OBJECT)
			return 0;
	} else if (strcmp(t, "yg.mu.lobby") == 0) {
		m = *frame;
	} else {
		return 0;
	}
	so_json_get_string(&m, "t", t, sizeof(t), "");
	if (strcmp(t, "yg.mu.lobby") != 0)
		return 0;
	if (!int_at(&m, "v", 1, 1, &x) || !str_at(&m, "op", op, sizeof(op)))
		return -1;
	if (strcmp(op, "state") != 0)
		return strcmp(op, "setup") == 0 ? 0 : -1;
	memset(out, 0, sizeof(*out));
	out->host = -1;
	if (so_json_get(&m, "rev", &v) == 0 && !int_in(&v, 0, 0x7FFFFFFFL, &out->rev))
		return -1;
	str_at(&m, "error", out->error, sizeof(out->error));
	if (so_json_get(&m, "seats", &seats) < 0)
		return out->error[0] ? 1 : -1;	/* a bare refusal (unsupported) */
	if (so_json_type(&seats) != SO_JSON_ARRAY)
		return -1;
	n = so_json_count(&seats);
	if (n < 2 || n > SO_YGD_SEATS)
		return -1;
	out->size = (int)n;
	if (so_json_get(&m, "host", &v) == 0 && so_json_type(&v) != SO_JSON_NULL) {
		if (!int_in(&v, 0, n - 1, &x))
			return -1;
		out->host = (int)x;
	}
	for (i = 0; i < n; i++) {
		SoYgdSeat *s = &out->seats[i];
		SoJson p;
		if (so_json_at(&seats, (int)i, &seat) < 0 || so_json_type(&seat) != SO_JSON_OBJECT ||
		    !int_at(&seat, "seat", 0, SO_YGD_SEATS - 1, &x) || x != i || !str_at(&seat, "kind", kind, sizeof(kind)))
			return -1;
		if (strcmp(kind, "open") == 0)
			s->kind = SO_YGD_OPEN;
		else if (strcmp(kind, "closed") == 0)
			s->kind = SO_YGD_CLOSED;
		else if (strcmp(kind, "human") == 0) {
			s->kind = SO_YGD_HUMAN;
			if (!str_at(&seat, "id", s->id, sizeof(s->id)) || !s->id[0])
				return -1;
		} else if (strcmp(kind, "local") == 0)
			s->kind = SO_YGD_LOCAL;
		else if (strcmp(kind, "cpu") == 0)
			s->kind = SO_YGD_CPU;
		else
			return -1;
		if (s->kind != SO_YGD_OPEN && s->kind != SO_YGD_CLOSED && so_json_get(&seat, "pick", &p) == 0) {
			if (!read_pick(&p, &s->ch, &s->color, &s->team))
				return -1;
			s->picked = 1;
		}
		if (so_json_get(&seat, "ready", &v) == 0) {
			if (so_json_bool(&v, &s->ready) < 0)
				return -1;
			s->ready_shown = 1;
		}
	}
	for (i = n; i < SO_YGD_SEATS; i++)
		out->seats[i].kind = SO_YGD_OPEN;
	if (so_json_get(&m, "rules", &v) < 0 || (x = rules_doubles(&v)) < 0)
		return -1;
	out->doubles_rules = (int)x;
	{
		RoomRules rr;
		out->friends_rules = read_rules(&v, &rr) && !rr.teams && !rr.ff && !rr.pause && !rr.time && !rr.squad && rr.stocks == 4 &&
			rr.minutes == 8;
	}
	str_at(&m, "mode", out->mode, sizeof(out->mode));
	if (so_json_get(&m, "searching", &v) == 0 && so_json_bool(&v, &out->searching) < 0)
		return -1;
	out->has_setup = so_json_get(&m, "setup", &v) == 0 && so_json_type(&v) != SO_JSON_NULL;
	return 1;
}

int so_ygd_my_seat(const SoYgdState *s, const char *me)
{
	int i;
	for (i = 0; i < s->size; i++)
		if (s->seats[i].kind == SO_YGD_HUMAN && strcmp(s->seats[i].id, me) == 0)
			return i;
	return -1;
}

int so_ygd_party(const SoJson *frame, SoYgdParty *out)
{
	SoJson p, q;
	char mode[16], queue[8];
	long n, x;
	int playing = 0;
	memset(out, 0, sizeof(*out));
	if (so_json_get(frame, "party", &p) < 0 || so_json_type(&p) != SO_JSON_OBJECT)
		return 0;
	if (bool_at(&p, "playing", &playing))
		out->playing = playing;
	if (so_json_get(&p, "queueing", &q) < 0 || so_json_type(&q) != SO_JSON_OBJECT)
		return 1;
	if (!str_at(&q, "id", out->gen, sizeof(out->gen)) || !digest_ok(out->gen) || !int_at(&q, "n", 1, 6, &n) ||
	    !str_at(&q, "mode", mode, sizeof(mode)) || !str_at(&q, "queue", queue, sizeof(queue)) ||
	    strcmp(mode, "doubles") != 0 || strcmp(queue, "casual") != 0 ||	/* (doubles is declared unranked) */
	    !int_at(&q, "players", 4, 4, &x) || !int_at(&q, "minPlayers", 2, 2, &x)) {
		out->gen[0] = '\0';
		return 1;
	}
	out->n = (int)n;
	out->casual = 1;
	return 1;
}

int so_ygd_queue_news(const SoJson *frame, char *room, int room_size, char *ticket, int ticket_size, char *code,
	int code_size)
{
	char t[24];
	so_json_get_string(frame, "t", t, sizeof(t), "");
	room[0] = ticket[0] = code[0] = '\0';
	if (strcmp(t, "matched") == 0) {
		if (!str_at(frame, "room", room, room_size) || !room[0])
			return 0;
		str_at(frame, "ticket", ticket, ticket_size);
		return 1;
	}
	if (strcmp(t, "search-error") == 0 || strcmp(t, "error") == 0) {
		if (!str_at(frame, "code", code, code_size))
			strlcpy(code, "error", code_size);
		return -1;
	}
	return strcmp(t, "searching") == 0 ? 2 : 0;
}

/* ---- the match room ---- */

void so_ygd_agree_init(SoYgdAgree *a)
{
	memset(a, 0, sizeof(*a));
	a->revision = -1;
}

static int seated(const SoYgdAgree *a, const char *conn)
{
	int i;
	if (strcmp(conn, a->me) == 0)
		return 1;
	for (i = 0; i < a->nparts; i++)
		if (strcmp(a->parts[i].conn, conn) == 0)
			return 1;
	return 0;
}

/* SelectionAgreement::accept */
static void accept(SoYgdAgree *a, const char *from, const SoJson *d)
{
	char kind[16], mode[16], settings[72], card[72];
	SoJson picks, p;
	long v, n, i;
	int slot = -1, ch, color, team;
	if (!from[0] || !str_at(d, "kind", kind, sizeof(kind)) || strcmp(kind, "mu-selection") != 0 ||
	    !int_at(d, "v", 1, 1, &v) || !str_at(d, "mode", mode, sizeof(mode)) || strcmp(mode, "doubles") != 0 ||
	    so_json_get(d, "picks", &picks) < 0 || so_json_type(&picks) != SO_JSON_ARRAY || (n = so_json_count(&picks)) > 6 ||
	    !str_at(d, "settingsDigest", settings, sizeof(settings)) || !digest_ok(settings) ||
	    !str_at(d, "cardDigest", card, sizeof(card)) || !digest_ok(card) || strlen(settings) >= 24)
		return;
	for (i = 0; i < n; i++) {
		long local;
		if (so_json_at(&picks, (int)i, &p) < 0 || !int_at(&p, "local", 0, 7, &local) || !read_pick(&p, &ch, &color, &team))
			return;
	}
	if (!seated(a, from))
		return;
	for (i = 0; i < a->npicks; i++)
		if (strcmp(a->picks[i].from, from) == 0)
			slot = (int)i;
	if (slot < 0) {
		if (a->npicks >= SO_YGD_PARTS)
			return;
		slot = a->npicks++;
	}
	strlcpy(a->picks[slot].from, from, sizeof(a->picks[slot].from));
	if (so_ygd_canon(d, a->picks[slot].d, sizeof(a->picks[slot].d)) < 0)
		a->picks[slot].d[0] = '\0';
	strlcpy(a->picks[slot].settings, settings, sizeof(a->picks[slot].settings));
	a->picks[slot].n = 0;
	for (i = 0; i < n && i < 4; i++) {
		long local, level = 0;
		so_json_at(&picks, (int)i, &p);
		int_at(&p, "local", 0, 7, &local);
		read_pick(&p, &ch, &color, &team);
		int_at(&p, "level", 0, 9, &level);
		a->picks[slot].p[i].local = (int)local;
		a->picks[slot].p[i].ch = ch;
		a->picks[slot].p[i].color = color;
		a->picks[slot].p[i].level = (int)level;
		a->picks[slot].n++;
	}
}

void so_ygd_agree_observe(SoYgdAgree *a, const SoJson *frame)
{
	char t[16], from[64];
	SoJson list, item, room, seats, d;
	long x;
	int i, n;
	if (so_json_type(frame) != SO_JSON_OBJECT)
		return;
	so_json_get_string(frame, "t", t, sizeof(t), "");
	if (strcmp(t, "welcome") == 0) {
		str_at(frame, "me", a->me, sizeof(a->me));
		if (so_json_get(frame, "room", &room) == 0 && so_json_type(&room) == SO_JSON_OBJECT &&
		    so_json_get(&room, "seats", &seats) == 0 && so_json_type(&seats) == SO_JSON_ARRAY) {
			n = so_json_count(&seats);
			a->nseats = 0;
			if (so_ygd_canon(&seats, a->seats_json, sizeof(a->seats_json)) < 0)
				a->seats_json[0] = '\0';
			for (i = 0; i < n && a->nseats < SO_YGD_SEATS; i++) {
				char kind[8];
				SoJson tv;
				if (so_json_at(&seats, i, &item) < 0 || so_json_type(&item) != SO_JSON_OBJECT)
					continue;
				str_at(&item, "kind", kind, sizeof(kind));
				a->seats[a->nseats].kind = strcmp(kind, "player") == 0 ? 0 : strcmp(kind, "game") == 0 ? 1
							   : strcmp(kind, "open") == 0 ? 2 : 3;
				a->seats[a->nseats].team = -1;
				if (so_json_get(&item, "team", &tv) == 0 && int_in(&tv, 0, 2, &x))
					a->seats[a->nseats].team = (int)x;
				else if (so_json_get(&item, "team", &tv) == 0)
					a->seats[a->nseats].team = -2;	/* there, not 0-2: unusable */
				str_at(&item, "of", a->seats[a->nseats].of, sizeof(a->seats[a->nseats].of));
				a->seats[a->nseats].local = int_at(&item, "local", 0, 7, &x) ? (int)x : -1;
				a->nseats++;
			}
		}
	}
	if (so_json_get(frame, "participants", &list) == 0 && so_json_type(&list) == SO_JSON_ARRAY) {
		n = so_json_count(&list);
		a->nparts = 0;
		for (i = 0; i < n && a->nparts < SO_YGD_PARTS; i++) {
			if (so_json_at(&list, i, &item) < 0 || so_json_type(&item) != SO_JSON_OBJECT)
				continue;
			str_at(&item, "id", a->parts[a->nparts].id, sizeof(a->parts[a->nparts].id));
			str_at(&item, "connectionId", a->parts[a->nparts].conn, sizeof(a->parts[a->nparts].conn));
			if (!str_at(&item, "name", a->parts[a->nparts].name, sizeof(a->parts[a->nparts].name)))
				strlcpy(a->parts[a->nparts].name, "Player", sizeof(a->parts[a->nparts].name));
			a->parts[a->nparts].local = int_at(&item, "localIndex", 0, 7, &x) ? (int)x : 0;
			a->nparts++;
		}
		/* picks of connections no longer present go */
		for (i = 0; i < a->npicks;) {
			int present = 0, j;
			for (j = 0; j < a->nparts; j++)
				if (strcmp(a->parts[j].conn, a->picks[i].from) == 0)
					present = 1;
			if (!present) {
				a->picks[i] = a->picks[a->npicks - 1];
				a->npicks--;
			} else {
				i++;
			}
		}
	}
	{
		SoJson h;
		if (so_json_get(frame, "host", &h) == 0 && so_json_type(&h) == SO_JSON_STRING)
			so_json_string(&h, a->host, sizeof(a->host));
	}
	if (int_at(frame, "revision", 0, 0x7FFFFFFFL, &x))
		a->revision = x;
	if (strcmp(t, "msg") == 0 && so_json_get(frame, "d", &d) == 0 && so_json_type(&d) == SO_JSON_OBJECT &&
	    str_at(frame, "from", from, sizeof(from)))
		accept(a, from, &d);
	if ((strcmp(t, "start") == 0 || strcmp(t, "ready") == 0)) {
		char id[96];
		u32 seed;
		if (str_at(frame, "matchId", id, sizeof(id)) && id[0] && u32_at(frame, "seed", &seed)) {
			strlcpy(a->match_id, id, sizeof(a->match_id));
			a->seed = seed;
			a->started = 1;
		}
	}
}

void so_ygd_agree_own(SoYgdAgree *a, int ch, int color, int team, const char *settings)
{
	/* SelectionAgreement::announcement(): this connection's own picks count as soon as it sends them (the room
	 * never echoes a message to its sender) */
	char frame[640];
	SoJson doc, d;
	int n = so_ygd_selection(frame, sizeof(frame), ch, color, team, settings);
	if (!a->me[0] || n <= 0 || n >= (int)sizeof(frame) || so_json_parse(&doc, frame, (u32)n) < 0 ||
	    so_json_get(&doc, "d", &d) < 0)
		return;
	accept(a, a->me, &d);
}

/* ---- the setup hash (mu_setup_hash.h, yougame_lobby_setup.h) ---- */

static u64 fnv(u64 h, const void *data, u32 n)
{
	const u8 *p = (const u8 *)data;
	u32 i;
	for (i = 0; i < n; i++) {
		h ^= p[i];
		h *= FNV_PRIME;
	}
	return h;
}

static u64 fnv_u8(u64 h, unsigned v)
{
	u8 b = (u8)v;
	return fnv(h, &b, 1);
}

static u64 fnv_u16(u64 h, unsigned v)
{
	u8 b[2] = { (u8)(v >> 8), (u8)v };
	return fnv(h, b, 2);
}

static u64 fnv_u32(u64 h, u32 v)
{
	u8 b[4] = { (u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v };
	return fnv(h, b, 4);
}

/* mu_fnv64_bytes: the length first */
static u64 fnv_bytes(u64 h, const void *data, u32 n)
{
	return fnv(fnv_u32(h, n), data, n);
}

static int put(char *out, int size, int at, const char *s, int n)
{
	if (at < 0 || at + n >= size)
		return -1;
	memcpy(out + at, s, (size_t)n);
	out[at + n] = '\0';
	return at + n;
}

/* nlohmann's dump of a string: ", \\, \b \f \n \r \t, other controls \u00xx, the rest as it is */
static int put_string(char *out, int size, int at, const char *s)
{
	static const char hex[] = "0123456789abcdef";
	at = put(out, size, at, "\"", 1);
	for (; *s && at >= 0; s++) {
		u8 c = (u8)*s;
		char e[7];
		if (c == '"' || c == '\\') {
			e[0] = '\\';
			e[1] = (char)c;
			at = put(out, size, at, e, 2);
		} else if (c == '\b' || c == '\f' || c == '\n' || c == '\r' || c == '\t') {
			e[0] = '\\';
			e[1] = c == '\b' ? 'b' : c == '\f' ? 'f' : c == '\n' ? 'n' : c == '\r' ? 'r' : 't';
			at = put(out, size, at, e, 2);
		} else if (c < 0x20) {
			e[0] = '\\';
			e[1] = 'u';
			e[2] = '0';
			e[3] = '0';
			e[4] = hex[c >> 4];
			e[5] = hex[c & 15];
			at = put(out, size, at, e, 6);
		} else {
			at = put(out, size, at, (const char *)&c, 1);
		}
	}
	return put(out, size, at, "\"", 1);
}

/* a setup frame's own keys (read_setup_object: s.frozen.erase), left out at the top when s_unwrap is set */
static int s_unwrap;
static int envelope_key(const char *k)
{
	return strcmp(k, "t") == 0 || strcmp(k, "v") == 0 || strcmp(k, "op") == 0 || strcmp(k, "rev") == 0 ||
	       strcmp(k, "matchId") == 0;
}

static int canon_at(const SoJson *v, char *out, int size, int at, int depth)
{
	int i, n, t = so_json_type(v);
	SoJson item;
	if (depth > 6 || at < 0)
		return -1;
	switch (t) {
	case SO_JSON_NULL:
		return put(out, size, at, "null", 4);
	case SO_JSON_BOOL: {
		int b = 0;
		so_json_bool(v, &b);
		return b ? put(out, size, at, "true", 4) : put(out, size, at, "false", 5);
	}
	case SO_JSON_NUMBER: {
		/* whole numbers only, as written (no exponent or fraction: those would print another way) */
		const char *p;
		for (p = v->start; p < v->end; p++)
			if (!((*p >= '0' && *p <= '9') || (*p == '-' && p == v->start)))
				return -1;
		return put(out, size, at, v->start, (int)(v->end - v->start));
	}
	case SO_JSON_STRING: {
		char s[256];
		if (so_json_string(v, s, sizeof(s)) < 0)
			return -1;
		return put_string(out, size, at, s);
	}
	case SO_JSON_ARRAY:
		at = put(out, size, at, "[", 1);
		n = so_json_count(v);
		for (i = 0; i < n && at >= 0; i++) {
			if (i)
				at = put(out, size, at, ",", 1);
			if (so_json_at(v, i, &item) < 0)
				return -1;
			at = canon_at(&item, out, size, at, depth + 1);
		}
		return put(out, size, at, "]", 1);
	case SO_JSON_OBJECT: {
		/* the keys in byte order (std::map), each once */
		char keys[24][48];
		int nk = 0, j;
		const char *p = v->start + 1;
		/* walk the members: a key string, then its value */
		while (p < v->end) {
			SoJson k, val;
			while (p < v->end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ','))
				p++;
			if (p >= v->end || *p == '}')
				break;
			if (*p != '"' || nk >= 24)
				return -1;
			{
				const char *q = p + 1;
				while (q < v->end && *q != '"') {
					if (*q == '\\')
						q++;
					q++;
				}
				k.start = p;
				k.end = q + 1;
				if (so_json_string(&k, keys[nk], sizeof(keys[nk])) < 0)
					return -1;
				p = q + 1;
			}
			while (p < v->end && (*p == ' ' || *p == ':' || *p == '\t' || *p == '\n' || *p == '\r'))
				p++;
			if (so_json_get(v, keys[nk], &val) < 0)
				return -1;
			p = val.end;
			for (j = 0; j < nk; j++)
				if (strcmp(keys[j], keys[nk]) == 0)
					return -1;	/* (a repeated key: nlohmann keeps the last; never in these messages) */
			if (!(depth == 0 && s_unwrap && envelope_key(keys[nk])))
				nk++;
		}
		/* insertion sort, byte order */
		for (i = 1; i < nk; i++) {
			char tmp[48];
			strlcpy(tmp, keys[i], sizeof(tmp));
			for (j = i; j > 0 && strcmp(tmp, keys[j - 1]) < 0; j--)
				strlcpy(keys[j], keys[j - 1], sizeof(keys[j]));
			strlcpy(keys[j], tmp, sizeof(keys[j]));
		}
		at = put(out, size, at, "{", 1);
		for (i = 0; i < nk && at >= 0; i++) {
			SoJson val;
			if (i)
				at = put(out, size, at, ",", 1);
			at = put_string(out, size, at, keys[i]);
			at = put(out, size, at, ":", 1);
			if (so_json_get(v, keys[i], &val) < 0)
				return -1;
			at = canon_at(&val, out, size, at, depth + 1);
		}
		return put(out, size, at, "}", 1);
	}
	default:
		return -1;
	}
}

int so_ygd_canon(const SoJson *v, char *out, int size)
{
	if (size <= 0)
		return -1;
	out[0] = '\0';
	return canon_at(v, out, size, 0, 0);
}

/* lobby::inputs_hash and setup_digest: frozen = {mode, seats, seed, selections (by connection), stage} */
static int frozen_digest(const SoYgdAgree *a, SoYgdPlan *out)
{
	static char text[4096];
	int at, i, j, order[SO_YGD_PARTS], n = a->npicks;
	u64 h;
	if (!a->seats_json[0])
		return -1;
	for (i = 0; i < n; i++)
		order[i] = i;
	for (i = 1; i < n; i++) {
		int x = order[i];
		for (j = i; j > 0 && strcmp(a->picks[x].from, a->picks[order[j - 1]].from) < 0; j--)
			order[j] = order[j - 1];
		order[j] = x;
	}
	at = so_snprintf(text, sizeof(text), "{\"mode\":\"doubles\",\"seats\":%s,\"seed\":%u,\"selections\":{", a->seats_json,
		(unsigned)a->seed);
	if (at <= 0 || at >= (int)sizeof(text))
		return -1;
	for (i = 0; i < n && at >= 0; i++) {
		if (!a->picks[order[i]].d[0])
			return -1;
		if (i)
			at = put(text, sizeof(text), at, ",", 1);
		at = put_string(text, sizeof(text), at, a->picks[order[i]].from);
		at = put(text, sizeof(text), at, ":", 1);
		if (at >= 0)
			at = put(text, sizeof(text), at, a->picks[order[i]].d, (int)strlen(a->picks[order[i]].d));
	}
	if (at < 0)
		return -1;
	j = so_snprintf(text + at, (int)sizeof(text) - at, "},\"stage\":%d}", out->stage);
	if (j <= 0 || at + j >= (int)sizeof(text))
		return -1;
	at += j;
	h = fnv_bytes(FNV_OFFSET, "mu-lobby-setup-1", 16);
	h = fnv_bytes(h, text, (u32)at);
#ifdef SO_YGD_LOG
	for (i = 0; i < at; i += 150)
		SO_YGD_LOG("ygd: frozen %.150s", text + i);
#endif
	out->digest = fnv_u8(h, (unsigned)out->ports);
	h = fnv_bytes(FNV_OFFSET, "mu-lobby-inputs-1", 17);
	out->inputs = fnv_bytes(h, a->match_id, (u32)strlen(a->match_id));
	return 0;
}

/* ---- Friends rooms ---- */

static void room_digits(char out[13], u64 h, char kind)
{
	static const char digits[] = "abcdefghijklmnopqrstuvwxyz0123456789";
	int i;
	out[0] = 'm';
	out[1] = kind;
	for (i = 2; i < 12; i++) {
		out[i] = digits[h % 36];
		h /= 36;
	}
	out[12] = '\0';
}

static u64 fnv_text(u64 h, const char *s)
{
	return fnv(h, s, (u32)strlen(s));
}

/* the contract's own start value, not FNV's (friends_room_contract: 1469598103934665603) */
#define ROOM_OFFSET 1469598103934665603ull

int so_ygf_rooms(char out[SO_YGF_ROOMS][13], const char *code, const char *version)
{
	static char decl[1024];
	char print[9];
	u64 h = fnv_text(ROOM_OFFSET, "mu-friends-home:"), d;
	int any = 0, i, n = so_ygd_declaration(decl, sizeof(decl));
	for (; code && *code; code++) {
		if (*code == ' ')
			continue;
		h = fnv_u8(h, (unsigned)(*code >= 'a' && *code <= 'z' ? *code - 32 : (u8)*code));
		any = 1;
	}
	if (!any || n <= 0)
		return 0;
	room_digits(out[0], h, 'f');
	d = fnv(ROOM_OFFSET, decl, (u32)n);
	for (i = 0; i < 8; i++) {
		print[i] = "0123456789abcdef"[d & 15];
		d >>= 4;
	}
	print[8] = '\0';
	for (i = 1; i < SO_YGF_ROOMS; i++) {
		char suffix[48];
		so_snprintf(suffix, sizeof(suffix), "%s%s:lp1:%s", i == 1 ? "" : i == 2 ? ":2" : i == 3 ? ":3" : ":v",
			i == 4 && version ? version : "", print);
		h = fnv_text(ROOM_OFFSET, "mu-friends-home-keyed:");
		h = fnv_text(h, out[0]);
		h = fnv_u8(h, ':');
		h = fnv_text(h, SO_YGD_KEY);
		h = fnv_text(h, suffix);
		room_digits(out[i], h, 'k');
	}
	return SO_YGF_ROOMS;
}

int so_ygf_rules(char *out, int size, long rev)
{
	return so_snprintf(out, size,
		"{\"mode\":\"ffa\",\"op\":\"rules\",\"rev\":%ld,\"rules\":{\"friendlyFire\":false,\"minutes\":8,"
		"\"mode\":\"stock\",\"pause\":false,\"stocks\":4,\"teams\":false},\"t\":\"yg.mu.lobby\",\"v\":1}", rev);
}

int so_ygf_open_seat(char *out, int size, int seat, long rev)
{
	return so_snprintf(out, size,
		"{\"kind\":\"open\",\"op\":\"seat\",\"rev\":%ld,\"seat\":%d,\"t\":\"yg.mu.lobby\",\"v\":1}", rev, seat);
}

int so_ygf_start(char *out, int size, long rev)
{
	return so_snprintf(out, size, "{\"op\":\"start\",\"rev\":%ld,\"stage\":\"random\",\"t\":\"yg.mu.lobby\",\"v\":1}", rev);
}

int so_ygf_leave(char *out, int size)
{
	return so_snprintf(out, size, "{\"op\":\"leave\",\"t\":\"yg.mu.lobby\",\"v\":1}");
}

int so_ygf_unpick(char *out, int size, int seat)
{
	return so_snprintf(out, size, "{\"op\":\"unpick\",\"seat\":%d,\"t\":\"yg.mu.lobby\",\"v\":1}", seat);
}

int so_ygf_world_body(char *out, int size, const SoYgdTicket *t)
{
	SoJsonWriter w;
	so_jw_init(&w, out, size);
	so_jw_object_begin(&w);
	ticket_common_a(&w, t);
	if (t->stand_in) {
		so_jw_key(&w, "copy_by");
		so_jw_string(&w, "listing");
	}
	if (t->version && t->version[0]) {
		so_jw_key(&w, "copy_version");
		so_jw_string(&w, t->version);
	}
	so_jw_key(&w, "links"); so_jw_bool(&w, 0);
	so_jw_key(&w, "mode"); so_jw_string(&w, "world");
	so_jw_key(&w, "name"); so_jw_string(&w, t->name && t->name[0] ? t->name : "Player");
	so_jw_key(&w, "native_build"); so_jw_string(&w, t->build);
	so_jw_key(&w, "player_id"); so_jw_string(&w, t->player_id);
	so_jw_key(&w, "players"); so_jw_long(&w, 2);
	so_jw_key(&w, "queue"); so_jw_string(&w, "casual");
	so_jw_key(&w, "slug"); so_jw_string(&w, t->slug);
	so_jw_key(&w, "world"); so_jw_string(&w, "player-mains");
	so_jw_object_end(&w);
	return so_jw_finish(&w);
}

void so_ygf_world_init(SoYgfWorld *w, const char *code, const char *home)
{
	memset(w, 0, sizeof(*w));
	strlcpy(w->code, code, sizeof(w->code));
	strlcpy(w->home, home, sizeof(w->home));
}

/* friends_room_contract::valid_code */
static int room_code_ok(const char *s)
{
	int n = 0;
	for (; *s; s++, n++)
		if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9')))
			return 0;
	return n >= 6 && n <= 12;
}

/* the i-th value of an array that is a string / a whole number */
static int item_text(const SoJson *a, int i, char *out, int size)
{
	SoJson v;
	out[0] = '\0';
	return so_json_at(a, i, &v) == 0 && so_json_type(&v) == SO_JSON_STRING && so_json_string(&v, out, size) >= 0;
}

static long item_time(const SoJson *a, int i)
{
	SoJson v;
	const char *p;
	long n = 0;
	if (so_json_at(a, i, &v) < 0 || so_json_type(&v) != SO_JSON_NUMBER)
		return 0;
	for (p = v.start; p < v.end && *p >= '0' && *p <= '9'; p++) {
		if (n > 210000000L)
			return 0;
		n = n * 10 + (*p - '0');
	}
	return p == v.end ? n : 0;
}

/* one "kind:user":value of the world, whole in [key, end) */
static void world_entry(SoYgfWorld *w, int kind, const char *user, u32 user_len, const char *value, const char *end)
{
	SoJson v;
	char room[24], home[24];
	long at;
	int i;
	if (user_len >= sizeof(w->user) || so_json_parse(&v, value, (u32)(end - value)) < 0)
		return;
	if (kind == 0) {	/* code:<user> = "ABCD#123" */
		if (so_json_type(&v) == SO_JSON_STRING && so_json_string(&v, room, sizeof(room)) >= 0) {
			for (i = 0; room[i]; i++)
				if (room[i] >= 'a' && room[i] <= 'z')
					room[i] -= 32;
			if (strcmp(room, w->code) == 0) {
				memcpy(w->user, user, user_len);
				w->user[user_len] = '\0';
			}
		}
		return;
	}
	if (so_json_type(&v) != SO_JSON_ARRAY || so_json_count(&v) < 2 || !item_text(&v, 0, room, sizeof(room)) || !room_code_ok(room) ||
	    !(at = item_time(&v, 1)))
		return;
	if (at > w->newest)
		w->newest = at;
	if (kind == 1) {	/* lobby:<user> = [room, at, seats, mode, true, ...] */
		SoJson yes;
		int on = 0;
		if (so_json_count(&v) >= 5 && so_json_at(&v, 4, &yes) == 0 && so_json_bool(&yes, &on) == 0 && on && w->npub < 48) {
			memcpy(w->pub[w->npub].user, user, user_len);
			w->pub[w->npub].user[user_len] = '\0';
			strlcpy(w->pub[w->npub].room, room, sizeof(w->pub[0].room));
			w->pub[w->npub++].at = at;
		}
	} else {	/* open:<user> = [room, at, mode, seats, taken, home]; lock:<user> = [room, at, home] */
		if (!item_text(&v, kind == 2 ? 5 : 2, home, sizeof(home)) || strcmp(home, w->home) != 0)
			return;
		strlcpy(kind == 2 ? w->open_room : w->lock_room, room, 13);
		if (kind == 2)
			w->open_at = at;
		else
			w->lock_at = at;
	}
}

void so_ygf_world_feed(void *ctx, const char *data, u32 n)
{
	static const char *const KINDS[4] = { "\"code:", "\"lobby:", "\"open:", "\"lock:" };
	SoYgfWorld *w = (SoYgfWorld *)ctx;
	while (n) {
		u32 take = (u32)sizeof(w->buf) - w->len, at = 0;
		if (take > n)
			take = n;
		memcpy(w->buf + w->len, data, take);
		w->len += take;
		data += take;
		n -= take;
		for (; at < w->len; at++) {
			const char *p = w->buf + at, *end = w->buf + w->len, *q, *u, *val;
			int k;
			if (*p != '"')
				continue;
			if (end - p < 7)
				break;	/* (the rest of a key may still come) */
			for (k = 0; k < 4; k++)
				if (memcmp(p, KINDS[k], strlen(KINDS[k])) == 0)
					break;
			if (k == 4)
				continue;
			u = p + strlen(KINDS[k]);
			for (q = u; q < end && *q != '"'; q++)
				;
			val = q + 1;
			while (val < end && (*val == ':' || *val == ' '))
				val++;
			if (val >= end)
				break;
			if (*val == '"') {
				for (q = val + 1; q < end && *q != '"'; q++)
					;
			} else if (*val == '[') {
				for (q = val + 1; q < end && *q != ']'; q++)
					;
			} else {
				continue;
			}
			if (q >= end)
				break;
			world_entry(w, k, u, (u32)(strchr(u, '"') - u), val, q + 1);
			at = (u32)(q - w->buf);
		}
		if (at == 0 && w->len == sizeof(w->buf))
			at = 1;	/* an entry longer than any of ours: past its first quote */
		if (at > w->len)
			at = w->len;
		memmove(w->buf, w->buf + at, w->len - at);
		w->len -= at;
	}
}

int so_ygf_world_room(const SoYgfWorld *w, char room[13], int *locked)
{
	int i;
	/* (the newest mark is the clock: the Wii's own may be years off; open launchers renew theirs each minute) */
	*locked = 0;
	if (w->lock_room[0] && w->newest - w->lock_at < 600) {
		strlcpy(room, w->lock_room, 13);
		*locked = 1;
		return 1;
	}
	for (i = w->npub - 1; w->user[0] && i >= 0; i--)
		if (strcmp(w->pub[i].user, w->user) == 0 && w->newest - w->pub[i].at < 180) {
			strlcpy(room, w->pub[i].room, 13);
			return 1;
		}
	if (w->open_room[0] && w->newest - w->open_at < 150) {
		strlcpy(room, w->open_room, 13);
		return 1;
	}
	return 0;
}

void so_ygf_rules_default(SoYgfRules *r)
{
	static const u8 mask[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	memset(r, 0, sizeof(*r));
	r->have = 1;
	r->rev = 1;
	r->x[0] = 0xFF;	/* no items */
	memcpy(r->x + 1, mask, 8);
	r->x[9] = 10;	/* 1.0 damage, a single game */
	r->x[10] = 0;
}

int so_ygf_rules_x(char *out, int size, const SoYgfRules *r, const char *me)
{
	const u8 *x = r->x;
	return so_snprintf(out, size,
		"{\"d\":{\"id\":\"%s\",\"kind\":\"mu-rules-x\",\"rev\":%ld,\"v\":2,\"x\":[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]},\"t\":\"msg\"}",
		me, r->rev, x[0], x[1], x[2], x[3], x[4], x[5], x[6], x[7], x[8], x[9], x[10]);
}

int so_ygf_rules_ack(char *out, int size, const SoYgfRules *r, const char *me)
{
	return so_snprintf(out, size, "{\"d\":{\"id\":\"%s\",\"kind\":\"mu-rules-x-ack\",\"rev\":%ld,\"v\":1},\"t\":\"msg\"}", me,
		r->rev);
}

static int msg_of(const SoJson *frame, const char *kind, char *from, int from_size, SoJson *d)
{
	char t[8], k[24];
	return str_at(frame, "t", t, sizeof(t)) && strcmp(t, "msg") == 0 && so_json_get(frame, "d", d) == 0 &&
	       so_json_type(d) == SO_JSON_OBJECT && str_at(d, "kind", k, sizeof(k)) && strcmp(k, kind) == 0 &&
	       str_at(frame, "from", from, from_size);
}

int so_ygf_take_rules_x(const SoJson *frame, const char *host_conn, const char *host_id, SoYgfRules *r)
{
	char from[64], id[64];
	SoJson d, x, v;
	SoYgfRules in;
	long n;
	int i;
	memset(&in, 0, sizeof(in));
	if (!msg_of(frame, "mu-rules-x", from, sizeof(from), &d) || !host_conn[0] || strcmp(from, host_conn) != 0 ||
	    !str_at(&d, "id", id, sizeof(id)) || strcmp(id, host_id) != 0 || !int_at(&d, "v", 2, 2, &n) ||
	    !int_at(&d, "rev", 1, 0x7FFFFFFFL, &in.rev) || so_json_get(&d, "x", &x) < 0 || so_json_type(&x) != SO_JSON_ARRAY ||
	    so_json_count(&x) != 11)
		return 0;
	for (i = 0; i < 11; i++) {
		if (so_json_at(&x, i, &v) < 0 || !int_in(&v, 0, 255, &n))
			return 0;
		in.x[i] = (u8)n;
	}
	/* mu_lobby_rules_x_ok */
	if ((in.x[0] != 0xFF && in.x[0] > 4) || (in.x[9] & 0x3F) < 5 || (in.x[9] & 0x3F) > 20 || (in.x[9] >> 6) > 2 ||
	    !(in.x[10] <= 7 || ((in.x[10] & 0x40) && !(in.x[10] & 0x80))))
		return 0;
	if (so_json_get(&d, "pros", &x) == 0 && so_json_type(&x) == SO_JSON_ARRAY)
		for (i = 0; i < so_json_count(&x); i++)
			if (so_json_at(&x, i, &v) == 0 && int_in(&v, 0, 254, &n))
				in.pros = 1;
	if (r->have && in.rev < r->rev)
		return 0;
	in.have = 1;
	*r = in;
	return 1;
}

int so_ygf_take_ack(const SoJson *frame, long rev, char *from, int from_size, char *id, int id_size)
{
	SoJson d;
	long n;
	return msg_of(frame, "mu-rules-x-ack", from, from_size, &d) && int_at(&d, "v", 1, 1, &n) && int_at(&d, "rev", rev, rev, &n) &&
	       str_at(&d, "id", id, id_size);
}

const char *so_ygf_rules_refused(const SoYgfRules *r)
{
	if (r->x[9] >> 6)
		return "The Wii can't play a best of 3 or 5 room yet. Ask the host to set Set to single games.";
	if (r->x[10] & 0x07)
		return "The Wii can't play a room with movement assists. Ask the host to turn them off.";
	if (r->x[10] & 0x10)
		return "The Wii can't play a room that turns tap jump off. Ask the host to allow it.";
	if (r->pros)
		return "The Wii can't play a room with a Pro AI. Ask the host to remove it.";
	return NULL;
}

static int refuse(SoYgdPlan *p, const char *why);
static char s_frozen[4096];

int so_ygf_setup(const SoJson *frame, const SoYgdAgree *a, const char *me, const char *settings, const SoYgfRules *r,
	SoYgdPlan *out)
{
	SoJson v, seats, s;
	RoomRules rr;
	char mode[16], kind[8], digest[72];
	long n, i, x;
	int j, at, seen = 0, cpus = 0, two = 0;
	u64 h;
	memset(out, 0, sizeof(*out));
	out->local_port = -1;
	if (!str_at(frame, "matchId", out->match_id, sizeof(out->match_id)) || !out->match_id[0])
		return refuse(out, "matchId");
	if (!u32_at(frame, "seed", &out->seed) || so_json_get(frame, "rules", &v) < 0 || !read_rules(&v, &rr))
		return refuse(out, "seed or rules");
	if (!str_at(frame, "mode", mode, sizeof(mode)) || rr.squad ||
	    (strcmp(mode, "ffa") != 0 && strcmp(mode, "teams") != 0 && strcmp(mode, "singles") != 0))
		return refuse(out, "mode");
	if (!int_at(frame, "stage", 2, 32, &x) || x == 21 || x == 26)
		return refuse(out, "stage");
	out->stage = (int)x;
	if (so_json_get(frame, "seats", &seats) < 0 || so_json_type(&seats) != SO_JSON_ARRAY)
		return refuse(out, "seats");
	n = so_json_count(&seats);
	if (n < 2 || n > SO_YGD_PORTS)
		return refuse(out, n > SO_YGD_PORTS ? "more than 4 players" : "fewer than 2 players");
	for (i = 0; i < n; i++) {
		int cpu;
		if (so_json_at(&seats, (int)i, &s) < 0 || !int_at(&s, "port", i, i, &x) || !int_at(&s, "seat", 0, SO_YGD_SEATS - 1, &x) ||
		    (seen & (1 << x)) || !str_at(&s, "kind", kind, sizeof(kind)) ||
		    !str_at(&s, "id", out->port[i].id, sizeof(out->port[i].id)) || !out->port[i].id[0] ||
		    !read_pick(&s, &out->port[i].ch, &out->port[i].color, &out->port[i].team))
			return refuse(out, "setup seat");
		seen |= 1 << x;
		cpu = strcmp(kind, "cpu") == 0;
		if (!cpu && strcmp(kind, "human") != 0)
			return refuse(out, "seat kind");
		str_at(&s, "name", out->port[i].name, sizeof(out->port[i].name));
		out->port[i].cpu = cpu;
		if (cpu) {
			if (!int_at(&s, "level", 1, 9, &x))
				return refuse(out, "cpu level");
			out->port[i].level = (int)x;
			cpus = 1;
		} else {
			if (cpus)
				return refuse(out, "a human after a cpu");
			if (int_at(&s, "localIndex", 0, 7, &x) && x != 0)
				return refuse(out, "a second player on one machine");
			if (!str_at(&s, "connectionId", out->port[i].conn, sizeof(out->port[i].conn)) || !out->port[i].conn[0])
				for (j = 0; j < a->nparts; j++)
					if (a->parts[j].local == 0 && strcmp(a->parts[j].id, out->port[i].id) == 0)
						strlcpy(out->port[i].conn, a->parts[j].conn, sizeof(out->port[i].conn));
			if (!out->port[i].conn[0])
				return refuse(out, "a player not in the room");
			if (strcmp(out->port[i].id, me) == 0) {
				out->local_port = (int)i;
				if (str_at(&s, "settingsDigest", digest, sizeof(digest)) && digest[0] && strcmp(digest, settings) != 0)
					return refuse(out, "settings digest");
			}
			out->humans++;
			out->machines++;
		}
		for (j = 0; j < i; j++)
			if (strcmp(out->port[j].id, out->port[i].id) == 0)
				return refuse(out, "id repeated");
		if (!rr.teams && out->port[i].team != 0)
			return refuse(out, "team without teams");
		if (out->port[i].team != out->port[0].team)
			two = 1;
	}
	if (out->machines < 2)
		return refuse(out, "only CPUs");
	if (out->local_port < 0)
		return refuse(out, "this player is not in the setup");
	out->ports = (int)n;
	if (rr.teams && !two) {
		/* lobby::plan: everyone on one team, dealt from the seed */
		int order[SO_YGD_PORTS], t;
		u32 q = out->seed * 2654435761u + 0x9E3779B9u;
		for (i = 0; i < n; i++)
			order[i] = (int)i;
		for (i = n - 1; i > 0; i--) {
			q = q * 1664525u + 1013904223u;
			j = (int)((q >> 8) % (u32)(i + 1));
			t = order[i];
			order[i] = order[j];
			order[j] = t;
		}
		for (i = 0; i < n; i++)
			out->port[order[i]].team = (int)(i % 2);
	}
	out->friends = 1;
	out->teams = rr.teams;
	out->friendly_fire = rr.ff;
	out->time = rr.time;
	out->stocks = (int)rr.stocks;
	out->minutes = (int)rr.minutes;
	out->pause = rr.pause;
	memcpy(out->rules_x, r->x, sizeof(out->rules_x));
	out->controls = (r->x[10] & 0x40) != 0;
	/* setup_digest */
	s_unwrap = 1;
	at = canon_at(frame, s_frozen, sizeof(s_frozen), 0, 0);
	s_unwrap = 0;
	if (at < 0)
		return refuse(out, "setup too long to hash");
	h = fnv_bytes(FNV_OFFSET, "mu-lobby-setup-1", 16);
	h = fnv_bytes(h, s_frozen, (u32)at);
	h = fnv_u8(h, (unsigned)out->ports);
	h = fnv_bytes(h, "mu-rules-x-v2", 13);
	h = fnv_u32(h, 0);
	h = fnv_u32(h, (u32)r->rev);
	out->digest = fnv_bytes(h, r->x, 11);
	h = fnv_bytes(FNV_OFFSET, "mu-lobby-inputs-1", 17);
	h = fnv_bytes(h, out->match_id, (u32)strlen(out->match_id));
	if (out->controls) {
		/* controls::fold_inputs, wire version 3, every option at its default */
		h = fnv_u32(h, 0);
		h = fnv_bytes(h, "mu-room-controls", 16);
		h = fnv_u32(h, 3);
		h = fnv_u32(h, 0);
		h = fnv_u32(h, 0);
	}
	out->inputs = h;
	out->ok = 1;
	return 0;
}

int so_ygf_finish(char *out, int size, const SoYgdPlan *p, int winner)
{
	int n;
	if (!p->ok || !p->friends || p->ports != 2 || !s_frozen[0])
		return -1;
	if (winner == 0 || winner == 1)
		n = so_snprintf(out, size, "{\"matchId\":\"%s\",\"ranking\":[\"%s\",\"%s\"],\"setup\":%s,\"t\":\"finish\"}", p->match_id,
			p->port[winner].id, p->port[1 - winner].id, s_frozen);
	else
		n = so_snprintf(out, size, "{\"matchId\":\"%s\",\"setup\":%s,\"t\":\"finish\",\"void\":true}", p->match_id, s_frozen);
	return n > 0 && n < size ? n : -1;
}

u64 so_ygd_setup_hash(const SoYgdPlan *p, const u8 *in)
{
	static u8 block[0x138];
	static const int fields[5] = { 0x61, 0x60, 0x63, 0x67, 0x69 };
	u64 h;
	int i, f;
	memcpy(block, in, sizeof(block));
	for (i = 0; i < SO_YGD_PORTS; i++) {
		u8 *r = block + 0x60 + i * 0x24, type = r[1];
		if (type == 0 || type == 1)
			continue;	/* (mu_setup_record_hashed: a human's and a CPU's record whole) */
		memset(r, 0, 0x24);
		r[1] = type;
	}
	h = fnv_bytes(FNV_OFFSET, "mu-setup-1", 10);
	h = fnv_u8(h, 2);	/* g_last_search.mode: a lobby search is Direct (lobby::kSearchMode) */
	h = fnv_u8(h, (unsigned)p->humans);
	for (i = 0; i < SO_YGD_PORTS; i++) {
		h = fnv_u8(h, (unsigned)i);
		for (f = 0; f < 5; f++)
			h = fnv_u8(h, block[fields[f] + i * 0x24]);
	}
	h = fnv_u16(h, (unsigned)((block[0xE] << 8) | block[0xF]));
	h = fnv_u32(h, p->seed);
	h = fnv_u16(h, 0);	/* no stage variant */
	h = fnv_bytes(h, block, sizeof(block));
	h = fnv_bytes(h, "", 0);	/* no Squad Strike setup */
	h = fnv_u32(h, (u32)(p->digest >> 32));
	h = fnv_u32(h, (u32)p->digest);
	return h;
}

static int refuse(SoYgdPlan *p, const char *why)
{
	p->ok = 0;
	strlcpy(p->why, why, sizeof(p->why));
	return -1;
}

typedef struct {
	int cpu, team, local, level, ch, color;
	char conn[64], id[64], name[48];
} BuiltSeat;

/* the humans' order: team, then connection, then local index (std::sort's comparison) */
static int before(const BuiltSeat *a, const BuiltSeat *b)
{
	int c;
	if (a->team != b->team)
		return a->team < b->team;
	c = strcmp(a->conn, b->conn);
	if (c)
		return c < 0;
	return a->local < b->local;
}

int so_ygd_agree_plan(const SoYgdAgree *a, const char *me, const char *settings, int match, SoYgdPlan *out)
{
	BuiltSeat humans[SO_YGD_SEATS], cpus[SO_YGD_SEATS], all[SO_YGD_SEATS];
	int nh = 0, nc = 0, i, j, found = 0, two = 0;
	memset(out, 0, sizeof(*out));
	out->local_port = -1;
	if (a->nseats < 1 || a->nseats > SO_YGD_SEATS || a->nparts < 1)
		return refuse(out, "no seats");
	for (i = 0; i < a->nseats; i++) {
		BuiltSeat x;
		const char *conn = a->seats[i].of;
		int k, sel = -1, cpu = a->seats[i].kind == 1 || a->seats[i].kind == 2;
		memset(&x, 0, sizeof(x));
		if (!cpu && a->seats[i].kind != 0)
			return refuse(out, "seat kind");
		if (a->seats[i].team < 0)
			return refuse(out, "seat team");
		x.team = a->seats[i].team;
		if (cpu) {
			x.cpu = 1;
			x.level = 9;
			x.ch = 1;
		}
		if (a->seats[i].kind != 2) {
			int index = a->seats[i].local;
			if (!conn[0] || index < 0)
				return refuse(out, "seat owner");
			for (k = 0; k < a->npicks; k++)
				if (strcmp(a->picks[k].from, conn) == 0)
					break;
			if (k == a->npicks)
				return refuse(out, "picks missing");
			if (strcmp(a->picks[k].settings, settings) != 0)
				return refuse(out, "settings digest");
			for (j = 0; j < a->picks[k].n; j++)
				if (a->picks[k].p[j].local == index || (cpu && a->picks[k].p[j].local == 2))
					sel = j;
			if (sel < 0)
				return refuse(out, "selection missing");
			x.ch = a->picks[k].p[sel].ch;
			x.color = a->picks[k].p[sel].color;
			if (!cpu) {
				int pi = -1;
				for (j = 0; j < a->nparts; j++)
					if (strcmp(a->parts[j].conn, conn) == 0 && a->parts[j].local == index)
						pi = j;
				if (pi < 0)
					return refuse(out, "participant missing");
				for (j = 0; j < nh; j++)
					if (strcmp(humans[j].conn, conn) == 0 && humans[j].local == index)
						return refuse(out, "participant twice");
				strlcpy(x.conn, conn, sizeof(x.conn));
				x.local = index;
				strlcpy(x.id, a->parts[pi].id, sizeof(x.id));
				strlcpy(x.name, a->parts[pi].name, sizeof(x.name));
				found++;
			} else if (a->picks[k].p[sel].level >= 1 && a->picks[k].p[sel].level <= 9) {
				x.level = a->picks[k].p[sel].level;
			}
		}
		if (cpu)
			cpus[nc++] = x;
		else
			humans[nh++] = x;
	}
	if (found != a->nparts)
		return refuse(out, "not everyone seated");
	/* a stable insertion sort (std::sort's order is total here: connection and local differ) */
	for (i = 1; i < nh; i++) {
		BuiltSeat x = humans[i];
		for (j = i; j > 0 && before(&x, &humans[j - 1]); j--)
			humans[j] = humans[j - 1];
		humans[j] = x;
	}
	for (i = 0; i < nh; i++)
		all[i] = humans[i];
	for (i = 0; i < nc; i++)
		all[nh + i] = cpus[i];
	if (nh + nc < 2 || nh + nc > 4)
		return refuse(out, "seat count");
	if (match && !a->match_id[0])
		return refuse(out, "no match yet");
	/* lobby::plan for Doubles */
	if (nh + nc != SO_YGD_PORTS)
		return refuse(out, "doubles rules or seats");
	for (i = 0; i < SO_YGD_PORTS; i++) {
		BuiltSeat *x = &all[i];
		out->port[i].cpu = x->cpu;
		out->port[i].ch = x->ch;
		out->port[i].color = x->color;
		out->port[i].team = x->team;
		out->port[i].level = x->cpu ? x->level : 0;
		if (x->cpu) {
			so_snprintf(out->port[i].id, sizeof(out->port[i].id), "cpu:%d", i);
			strlcpy(out->port[i].name, "CPU", sizeof(out->port[i].name));
		} else {
			if (x->local != 0)
				return refuse(out, "local seat");	/* (a couch partner: not on the Wii) */
			for (j = 0; j < i; j++)
				if (!out->port[j].cpu && strcmp(out->port[j].conn, x->conn) == 0)
					return refuse(out, "connection repeated");
			strlcpy(out->port[i].id, x->id, sizeof(out->port[i].id));
			strlcpy(out->port[i].conn, x->conn, sizeof(out->port[i].conn));
			strlcpy(out->port[i].name, x->name, sizeof(out->port[i].name));
			out->machines++;
			out->humans++;
			if (strcmp(x->id, me) == 0)
				out->local_port = i;
		}
		for (j = 0; j < i; j++)
			if (strcmp(out->port[j].id, out->port[i].id) == 0)
				return refuse(out, "id repeated");
		if (x->team != all[0].team)
			two = 1;
	}
	if (out->machines < 2)
		return refuse(out, "doubles needs 2 machines");
	if (out->local_port < 0)
		return refuse(out, "this player is not in the setup");
	if (!two)
		return refuse(out, "teams with one team");
	strlcpy(out->match_id, a->match_id, sizeof(out->match_id));
	out->seed = a->seed;
	out->stage = DOUBLES_STAGES[a->seed % 5];
	out->ports = SO_YGD_PORTS;
	if (match && frozen_digest(a, out) < 0)
		return refuse(out, "setup too long to hash");
	out->ok = 1;
	return 0;
}

void so_ygd_colors(const SoYgdPlan *p, const int sent[SO_YGD_PORTS], u8 color[2])
{
	int team, port;
	u8 c;
	color[0] = 0;
	color[1] = 1;
	if (!p->ok)
		return;
	for (team = 0; team < 2; team++) {
		int best = SO_YGD_PORTS;
		for (port = 0; port < p->ports && port < SO_YGD_PORTS; port++) {
			/* (x.seat is the port in a Doubles setup: build numbers them so) */
			if (p->port[port].cpu || p->port[port].team != team || port >= best)
				continue;
			if (sent[port] < 0 || sent[port] >= 3)
				continue;
			best = port;
			color[team] = (u8)sent[port];
		}
	}
	if (color[1] == color[0])
		for (c = 0; c < 3; c++)
			if (c != color[0]) {
				color[1] = c;
				break;
			}
}

void so_ygd_apply(const SoYgdPlan *p, u8 *block, const u8 color[2])
{
	u8 kinds[4] = { 3, 3, 3, 3 };
	int i, j;
	const int teams = !p->friends || p->teams;
	const u32 t = p->friends ? (u32)p->minutes * 60 : 8 * 60;
	if (!p->ok)
		return;
	for (i = 0; i < 4 && i < p->ports; i++) {
		u8 *r = block + 0x60 + i * 0x24;
		unsigned n = p->port[i].ch >= 0 && p->port[i].ch <= 25 ? COSTUMES[p->port[i].ch] : 0;
		int c = p->port[i].color;
		kinds[i] = p->port[i].cpu ? 1 : 0;
		r[0x0] = (u8)p->port[i].ch;
		r[0x2] = p->friends ? (u8)(p->time ? 4 : p->stocks) : 4;
		r[0x3] = !n || c < 0 ? 0 : (unsigned)c < n ? (u8)c : (u8)(n - 1);
		r[0x7] = 0;
		r[0x9] = !teams ? 0 : p->friends ? (u8)p->port[i].team : p->port[i].team == 0 || p->port[i].team == 1 ? color[p->port[i].team] : (u8)p->port[i].team;
		r[0xE] = 4;	/* kCpuKindDefault */
		r[0xF] = p->port[i].cpu ? (u8)p->port[i].level : 1;	/* kCpuLevelIdle */
		r[0x10] = 0;
		r[0x11] = 0;
	}
	/* mu_setup_ports_kinds(block, kinds, teams 1) */
	for (i = 0; i < 4; i++)
		block[0x61 + i * 0x24] = kinds[i] == 0 || kinds[i] == 1 ? kinds[i] : 3;
	/* the 0x138-byte block's players 5 and 6: nobody (apply's six-record branch) */
	block[0x61 + 4 * 0x24] = 3;
	block[0x61 + 5 * 0x24] = 3;
	for (i = 0; i < 4; i++) {
		const u8 *a = block + 0x60 + i * 0x24;
		u8 index = 0;
		if (a[1] != 0 && a[1] != 1)
			continue;
		for (j = 0; j < i; j++) {
			const u8 *b = block + 0x60 + j * 0x24;
			if (b[1] != 0 && b[1] != 1)
				continue;
			if ((a[0] == 0x13 ? 0x12 : a[0]) == (b[0] == 0x13 ? 0x12 : b[0]) && (teams ? a[9] == b[9] : a[3] == b[3]))
				index++;
		}
		block[0x67 + i * 0x24] = index;
	}
	if (p->friends) {
		/* lobby::apply's rules, then the host's items and damage (slippi_online.cpp, lobby_rules) */
		static const u32 RATIO[16] = { 0x3F000000, 0x3F19999A, 0x3F333333, 0x3F4CCCCD, 0x3F666667, 0x3F800000, 0x3F8CCCCD,
			0x3F99999A, 0x3FA66667, 0x3FB33333, 0x3FC00000, 0x3FCCCCCD, 0x3FD9999A, 0x3FE66667, 0x3FF33333, 0x40000000 };
		u32 bits = RATIO[(p->rules_x[9] & 0x3F) - 5];
		block[0x0] = (u8)((p->time ? 0x12 : 0x32) & (p->time || p->minutes > 0 ? 0xFF : ~0x02));
		block[0x3] = p->time ? 0xCC : 0x4C;
		block[0x1] = p->friendly_fire ? (u8)(block[0x1] | 0x01) : (u8)(block[0x1] & ~0x01);
		block[0x2] = p->pause ? (u8)(block[0x2] & ~0x08) : (u8)(block[0x2] | 0x08);
		block[0x8] = teams ? 1 : 0;
		block[0xE] = (u8)(p->stage >> 8);
		block[0xF] = (u8)p->stage;
		block[0x10] = (u8)(t >> 24);
		block[0x11] = (u8)(t >> 16);
		block[0x12] = (u8)(t >> 8);
		block[0x13] = (u8)t;
		block[0xB] = p->rules_x[0];
		memcpy(block + 0x20, p->rules_x + 1, 8);
		for (i = 0; i < 4; i++)
			block[0x30 + i] = (u8)(bits >> (24 - 8 * i));
		return;
	}
	/* Doubles' rules: stock, 4 stocks, 8 minutes, friendly fire, no pause, teams */
	block[0x0] = 0x32;
	block[0x3] = 0x4C;
	block[0x1] = (u8)(block[0x1] | 0x01);
	block[0x2] = (u8)(block[0x2] | 0x08);
	block[0x8] = 1;
	block[0xE] = (u8)(p->stage >> 8);
	block[0xF] = (u8)p->stage;
	block[0x10] = (u8)(t >> 24);
	block[0x11] = (u8)(t >> 16);
	block[0x12] = (u8)(t >> 8);
	block[0x13] = (u8)t;
}
