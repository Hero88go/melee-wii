/* slippi_online/so_yg.c
 * YouGame matchmaking on the network thread (see so_yg.h).
 */
#define SO_FILE_ID "yg"
#include "so_yg.h"
#include "so_alloc.h"
#include "so_diag.h"
#include "so_entropy.h"
#include "so_platform.h"
#include "so_socket.h"
#include "so_util.h"
#include "so_yg_msg.h"
#include "so_ygws.h"
#include "string.h"

#define STUN_TRIES 3
#define STUN_WAIT_MS 500
#define STUN_KEEPALIVE_MS 15000
#define PROBE_EVERY_MS 100
#define PUNCH_MS 8000	/* yougame_link.cpp punch(): two machines */
#define PUNCH_TAIL_MS 600	/* answering after success */

enum { PH_STUN, PH_SESSION, PH_PUNCH, PH_RELAY };

typedef struct {
	SoMmState state;
	int phase;
	u16 port;
	char error[128];
	SoMatchResult result;
	SoConfig config;
	SoSearch search;
	SoMmServers servers;
	SoYgwsParams params;
	/* STUN */
	int stun_server, stun_try, stun_answered, keepalive_server;
	u32 stun_sent_ms, keepalive_ms;
	u8 txid[12];
	/* the punch */
	SoYgwsPeer peer;
	/* each other seat (1v1: one; Doubles: three): its addresses, then the one that answered */
	struct {
		u32 cand_addr[2];
		u16 cand_port[2];
		const char *cand_kind[2];
		int cand_count;
		int found, acked;
		u32 chosen_addr;
		u16 chosen_port;
	} o[SO_YGWS_PEERS];
	u32 punch_start, probe_at, done_at, relay_at;
	int signin_shown;
	int kept;	/* stopped while signing in: the session carries on */
} Yg;

static Yg *ygp;
#define yg (*ygp)
static int s_asked_pass;	/* the last search ended asking for the room's password */
static int s_pick_ch = 2, s_pick_color;	/* Doubles: the fighter this player picked (so_yg_doubles_pick) */

void so_yg_doubles_pick(int ch, int color)
{
	if (ch >= 0 && ch <= 25 && color >= 0 && color <= 5) {
		s_pick_ch = ch;
		s_pick_color = color;
	}
}

const SoYgdPlan *so_yg_doubles_plan(void)
{
	return ygp && yg.state == SO_MM_MATCHED && yg.peer.doubles && yg.peer.plan.ok ? &yg.peer.plan : NULL;
}

static void fail(const char *text)
{
	strlcpy(yg.error, text, sizeof(yg.error));
	so_log("yg: %s", text);
	yg.state = SO_MM_ERROR;
}

void so_yg_code_ascii(const u8 *code, int len, char *out, int size)
{
	int i, n = 0;
	if (!out || size <= 0)
		return;
	out[0] = '\0';
	if (!code || len <= 0 || len > SO_CONNECT_CODE_MAX || (len & 1))
		return;
	for (i = 0; i + 1 < len && code[i]; i += 2) {
		u16 c = (u16)((code[i] << 8) | code[i + 1]);
		char a;
		/* Shift-JIS full-width: A-Z 0x8260-0x8279, 0-9 0x824F-0x8258, # 0x8194 */
		if (c >= 0x8260 && c <= 0x8279)
			a = (char)('A' + (c - 0x8260));
		else if (c >= 0x824F && c <= 0x8258)
			a = (char)('0' + (c - 0x824F));
		else if (c == 0x8194)
			a = '#';
		else {
			n = 0;
			break;
		}
		if (n + 1 >= size) {
			n = 0;
			break;
		}
		out[n++] = a;
	}
	out[n] = '\0';
}

static void stun_send(int server)
{
	u8 req[SO_STUN_REQUEST_LEN];
	so_entropy_bytes(yg.txid, sizeof(yg.txid));
	so_stun_request(req, yg.txid);
	so_socket_send(yg.servers.stun_addr[server], yg.servers.stun_port[server], req, sizeof(req));
	yg.stun_sent_ms = so_time_ms();
}

static int s_room_next;	/* so_yg_room_go: the address first, then the session that is still in the room */

static void new_match_ids(void)
{
	u8 rnd[8];
	char hex[17];
	u64 m = 0;
	int i;
	do
		so_entropy_bytes(&yg.params.token, sizeof(yg.params.token));
	while (!yg.params.token);
	yg.params.token |= 1;
	so_entropy_bytes(rnd, 8);
	for (i = 0; i < 8; i++)
		m = (m << 8) | rnd[i];
	so_yg_hex64(m, hex);
	so_snprintf(yg.params.match, sizeof(yg.params.match), "yg-%s", hex);
}

int so_yg_room_hold(void)
{
	if (!ygp || yg.state != SO_MM_MATCHED || !yg.peer.doubles || !yg.peer.plan.friends || !so_ygws_friends_ended())
		return 0;
	so_ygws_relay_off();
	yg.phase = PH_SESSION;
	yg.state = SO_MM_SEARCHING;
	yg.keepalive_ms = so_time_ms();
	s_room_next = 0;
	so_log("yg: the match is over: staying in the friend's room");
	return 1;
}

void so_yg_room_go(int ch, int color)
{
	so_yg_doubles_pick(ch, color);
	yg.params.pick_ch = s_pick_ch;
	yg.params.pick_color = s_pick_color;
	new_match_ids();
	yg.stun_server = yg.stun_try = yg.stun_answered = 0;
	yg.stun_sent_ms = 0;
	s_room_next = 1;
	yg.phase = PH_STUN;
}

static void start_session(void)
{
	int res;
	if (s_room_next) {
		s_room_next = 0;
		so_ygws_friends_go(&yg.params);
		yg.phase = PH_SESSION;
		yg.keepalive_ms = so_time_ms();
		return;
	}
	if (!yg.params.ext[0])
		so_log("yg: no STUN server answered; only the LAN address goes out");
	SO_PHASE("yg session");
	res = so_ygws_start(&yg.params);
	if (res < 0) {
		fail("Failed to start the YouGame session");
		return;
	}
	yg.phase = PH_SESSION;
	yg.keepalive_ms = so_time_ms();
	yg.state = SO_MM_CONNECTING;
}

/* STUN answers count; anything else is dropped (as so_mm.c does) */
static void drain_stun(void)
{
	u8 buf[SO_DATAGRAM_MAX];
	u32 addr, mapped;
	u16 port, mapped_port;
	int n;
	while ((n = so_socket_receive(&addr, &port, buf, sizeof(buf), NULL)) > 0) {
		char ip[16];
		if (yg.phase != PH_STUN || so_stun_parse(buf, (u32)n, yg.txid, &mapped, &mapped_port) < 0)
			continue;
		so_format_ipv4(mapped, ip, sizeof(ip));
		so_snprintf(yg.params.ext, sizeof(yg.params.ext), "%s:%u", ip, (unsigned)mapped_port);
		yg.keepalive_server = yg.stun_server;
		yg.stun_answered = 1;
		memset(yg.txid, 0, sizeof(yg.txid));
	}
}

static void poll_stun(void)
{
	drain_stun();
	if (yg.stun_answered || yg.stun_server >= yg.servers.stun_count) {
		start_session();
		return;
	}
	if (yg.stun_sent_ms && so_time_ms() - yg.stun_sent_ms < STUN_WAIT_MS)
		return;
	if (yg.stun_try >= STUN_TRIES) {
		yg.stun_server++;
		yg.stun_try = 0;
		yg.stun_sent_ms = 0;
		if (yg.stun_server >= yg.servers.stun_count) {
			start_session();
			return;
		}
	}
	stun_send(yg.stun_server);
	yg.stun_try++;
}

static void add_candidate(int k, u32 addr, u16 port, const char *kind)
{
	int i;
	if (!addr || !port || yg.o[k].cand_count >= 2)
		return;
	for (i = 0; i < yg.o[k].cand_count; i++)
		if (yg.o[k].cand_addr[i] == addr && yg.o[k].cand_port[i] == port)
			return;
	yg.o[k].cand_addr[yg.o[k].cand_count] = addr;
	yg.o[k].cand_port[yg.o[k].cand_count] = port;
	yg.o[k].cand_kind[yg.o[k].cand_count] = kind;
	yg.o[k].cand_count++;
}

static void begin_punch(void)
{
	int k;
	if (so_ygws_take_peer(&yg.peer) < 0) {
		fail("The YouGame room lost the opponent");
		return;
	}
	if (yg.peer.count < 1 || yg.peer.count > SO_YGWS_PEERS) {
		fail("The YouGame room named no opponent");
		return;
	}
	memset(yg.o, 0, sizeof(yg.o));
	for (k = 0; k < yg.peer.count; k++) {
		add_candidate(k, yg.peer.cands[k].lan_addr, yg.peer.cands[k].lan_port, "lan");
		add_candidate(k, yg.peer.cands[k].ext_addr, yg.peer.cands[k].ext_port, "ext");
		so_log("yg: punch: player %d, %d address(es)", yg.peer.others[k].slot + 1, yg.o[k].cand_count);
	}
	yg.punch_start = so_time_ms();
	yg.probe_at = 0;
	yg.done_at = 0;
	yg.phase = PH_PUNCH;
	so_log("yg: punch: we are player %d, %d other player%s", yg.peer.my_slot + 1, yg.peer.count,
		yg.peer.count == 1 ? "" : "s");
	SO_PHASE("yg punch");
}

static void send_probe(u32 addr, u16 port, u8 type)
{
	u8 p[SO_YG_PROBE_LEN];
	so_yg_probe_build(p, type, yg.peer.my_token, (u8)(yg.peer.my_slot + 1));
	so_socket_send(addr, port, p, sizeof(p));
}

static void fill_result(void)
{
	SoMatchResult *r = &yg.result;
	int me = yg.peer.my_slot, k;
	SoMmPlayer *pl;
	memset(r, 0, sizeof(*r));
	strlcpy(r->match_id, yg.peer.match, sizeof(r->match_id));
	r->player_count = (u8)(1 + yg.peer.count);
	r->local_player_index = (u8)me;
	r->is_host = me == 0;	/* seat 0 decides, as in Melee Unlocked */
	pl = &r->players[me];
	pl->port = (u8)(me + 1);
	pl->is_local = 1;
	strlcpy(pl->uid, yg.peer.me.id, sizeof(pl->uid));
	strlcpy(pl->display_name, yg.peer.my_name[0] ? yg.peer.my_name : yg.peer.me.name, sizeof(pl->display_name));
	for (k = 0; k < yg.peer.count; k++) {
		int them = yg.peer.others[k].slot;
		if (them < 0 || them >= SO_MAX_PLAYERS)
			continue;
		pl = &r->players[them];
		pl->port = (u8)(them + 1);
		strlcpy(pl->uid, yg.peer.others[k].id, sizeof(pl->uid));
		strlcpy(pl->display_name, yg.peer.others[k].name, sizeof(pl->display_name));
		strlcpy(pl->connect_code, yg.peer.cands[k].code, sizeof(pl->connect_code));
		pl->addr = yg.o[k].chosen_addr;
		pl->udp_port = yg.o[k].chosen_port;
	}
	/* (stage_count 0: Slippi's default stages, so_exi.c) */
}

static int peer_of(u32 addr, u16 port, int *cand)
{
	int k, i;
	for (k = 0; k < yg.peer.count; k++)
		for (i = 0; i < yg.o[k].cand_count; i++)
			if (yg.o[k].cand_addr[i] == addr && yg.o[k].cand_port[i] == port) {
				*cand = i;
				return k;
			}
	return -1;
}

static void poll_punch(void)
{
	u8 buf[SO_DATAGRAM_MAX];
	u32 addr, now;
	u16 port;
	int n, i, k, done;
	while ((n = so_socket_receive(&addr, &port, buf, sizeof(buf), NULL)) > 0) {
		u8 type, player;
		u64 token;
		/* only from an address a seat published, before any read */
		if ((k = peer_of(addr, port, &i)) < 0 || so_yg_probe_parse(buf, (u32)n, &type, &token, &player) < 0)
			continue;
		if (player != yg.peer.others[k].slot + 1 || token != yg.peer.cands[k].token)
			continue;
		if (!yg.o[k].found) {
			yg.o[k].found = 1;
			yg.o[k].chosen_addr = addr;
			yg.o[k].chosen_port = port;
			so_log("yg: player %d answered after %u ms via %s", yg.peer.others[k].slot + 1,
				(unsigned)(so_time_ms() - yg.punch_start), yg.o[k].cand_kind[i]);
		}
		if (type == SO_YG_PROBE)
			send_probe(addr, port, SO_YG_ACK);
		else
			yg.o[k].acked = 1;
	}
	now = so_time_ms();
	done = 1;
	for (k = 0; k < yg.peer.count; k++)
		if (!yg.o[k].found || !yg.o[k].acked)
			done = 0;
	if (done && !yg.done_at)
		yg.done_at = now;
	if (yg.done_at && now - yg.done_at > PUNCH_TAIL_MS) {
		const char *via = "other";
		for (i = 0; i < yg.o[0].cand_count; i++)
			if (yg.o[0].cand_addr[i] == yg.o[0].chosen_addr && yg.o[0].cand_port[i] == yg.o[0].chosen_port)
				via = yg.o[0].cand_kind[i];
		so_ygws_report(1, via, now - yg.punch_start);
		fill_result();
		/* the probes' tail must not reach netplay */
		so_socket_flush();
		so_log("yg: matched (%s): we are port %d%s", yg.result.match_id, yg.peer.my_slot + 1,
			yg.result.is_host ? ", decider" : "");
		SO_PHASE("yg matched");
		yg.state = SO_MM_MATCHED;
		return;
	}
	if (!yg.done_at && now - yg.punch_start > PUNCH_MS) {
		for (k = 0; k < yg.peer.count; k++)
			so_log("yg: connect failed after %u ms: player %d heard %s, acked %s", (unsigned)(now - yg.punch_start),
				yg.peer.others[k].slot + 1, yg.o[k].found ? "yes" : "no", yg.o[k].acked ? "yes" : "no");
		so_ygws_report(0, "none", now - yg.punch_start);
		/* as Melee Unlocked: every seat agrees, then the room relays */
		so_ygws_relay_agree();
		yg.relay_at = now;
		yg.phase = PH_RELAY;
		SO_PHASE("yg relay");
		return;
	}
	if (now - yg.probe_at >= PROBE_EVERY_MS) {
		for (k = 0; k < yg.peer.count; k++) {
			if (yg.o[k].found)
				send_probe(yg.o[k].chosen_addr, yg.o[k].chosen_port, SO_YG_PROBE);
			else
				for (i = 0; i < yg.o[k].cand_count; i++)
					send_probe(yg.o[k].cand_addr[i], yg.o[k].cand_port[i], SO_YG_PROBE);
		}
		yg.probe_at = now;
	}
}

static void poll_relay(void)
{
	int st = so_ygws_relay_state(), k;
	if (st == 1) {
		for (k = 0; k < yg.peer.count; k++) {
			yg.o[k].chosen_addr = SO_RELAY_NET | (u32)(yg.peer.others[k].slot + 1);
			yg.o[k].chosen_port = SO_RELAY_PORT;
		}
		fill_result();
		so_socket_flush();	/* the punch's leftovers */
		so_log("yg: matched over the room relay (%s): we are port %d", yg.result.match_id, yg.peer.my_slot + 1);
		yg.state = SO_MM_MATCHED;
	} else if (st < 0 || so_time_ms() - yg.relay_at > 8000 || so_ygws_state() == SO_YGWS_FAILED) {
		fail("Could not connect to the opponent (no direct path, no room relay)");
	}
}

static void poll_session(void)
{
	SoYgwsState st = so_ygws_state();
	/* the NAT's mapping held open while queued, as so_mm.c does */
	if (yg.keepalive_server >= 0 && so_time_ms() - yg.keepalive_ms >= STUN_KEEPALIVE_MS) {
		u8 req[SO_STUN_REQUEST_LEN], txid[12];
		so_entropy_bytes(txid, sizeof(txid));
		so_stun_request(req, txid);
		so_socket_send(yg.servers.stun_addr[yg.keepalive_server], yg.servers.stun_port[yg.keepalive_server], req,
			sizeof(req));
		yg.keepalive_ms = so_time_ms();
	}
	{
		/* nothing for netplay yet: an early probe waits for the punch */
		if (st != SO_YGWS_PEER) {
			u8 buf[SO_DATAGRAM_MAX];
			u32 a;
			u16 p;
			while (so_socket_receive(&a, &p, buf, sizeof(buf), NULL) > 0)
				;
		}
	}
	switch (st) {
	case SO_YGWS_SIGNIN:
		if (!yg.signin_shown) {
			char text[160];
			so_ygws_signin_text(text, sizeof(text));
			/* the CSS shows it in the error box; the session keeps waiting
			 * for the approval, and the next search carries on from it */
			yg.signin_shown = 1;
			yg.kept = 1;
			strlcpy(yg.error, text, sizeof(yg.error));
			yg.state = SO_MM_ERROR;
		}
		break;
	case SO_YGWS_QUEUED:
	case SO_YGWS_ROOM:
		yg.state = SO_MM_SEARCHING;
		break;
	case SO_YGWS_PEER:
		begin_punch();
		break;
	case SO_YGWS_FAILED: {
		char text[128];
		if (yg.params.friends)
			s_asked_pass = so_ygws_wants_password(text, sizeof(text));
		so_ygws_error(text, sizeof(text));
		fail(text);
		break;
	}
	case SO_YGWS_IDLE:
		fail("YouGame search was cancelled");
		break;
	default:
		break;
	}
}

/* Approval can finish while the player changes queues or enters a different
 * friend's code. The retained session already has its ticket parameters. */
static int same_search(const SoSearch *a, const SoSearch *b)
{
	if (a->mode != b->mode)
		return 0;
	if (a->mode != SO_MODE_DIRECT)
		return 1;
	return a->connect_code_len == b->connect_code_len &&
	       a->connect_code_len <= sizeof(a->connect_code) &&
	       !memcmp(a->connect_code, b->connect_code, a->connect_code_len);
}

int so_yg_start(const SoConfig *config, const SoSearch *search, const SoMmServers *servers, u16 port)
{
	u32 local;
	char ip[16];
	u8 rnd[16];
	int i;
	if (!ygp) {
		ygp = (Yg *)so_malloc(sizeof(Yg));
		if (!ygp)
			return -1;
		memset(ygp, 0, sizeof(Yg));
	}
	if (yg.phase == PH_SESSION && (yg.port != port || !same_search(&yg.search, search))) {
		/* so_yg_stop normally preserves pending approval. A changed search
		 * must never inherit the old opponent, queue or bound UDP port. */
		so_ygws_relay_off();
		so_ygws_cancel();
		yg.phase = PH_STUN;
		yg.state = SO_MM_IDLE;
		yg.kept = 0;
	}
	/* a sign-in waiting for approval carries on: the player searched again */
	if (yg.phase == PH_SESSION && (so_ygws_state() == SO_YGWS_SIGNIN ||
		(yg.kept && so_ygws_state() != SO_YGWS_FAILED && so_ygws_state() != SO_YGWS_IDLE))) {
		/* (signed in meanwhile: the same session found the match) */
		yg.state = SO_MM_CONNECTING;
		yg.signin_shown = 0;
		yg.kept = 0;
		yg.error[0] = '\0';
		so_log("yg: still waiting for the sign-in's approval");
		return 0;
	}
	yg.kept = 0;
	so_yg_stop();
	memset(&yg.result, 0, sizeof(yg.result));
	memset(&yg.params, 0, sizeof(yg.params));
	yg.error[0] = '\0';
	yg.port = port;
	yg.config = *config;
	yg.search = *search;
	yg.servers = *servers;
	yg.stun_server = yg.stun_try = yg.stun_answered = 0;
	yg.stun_sent_ms = 0;
	yg.keepalive_server = servers->stun_count > 0 ? 0 : -1;
	yg.signin_shown = 0;
	so_entropy_init();

	strlcpy(yg.params.site, config->yg_site, sizeof(yg.params.site));
	strlcpy(yg.params.slug, config->yg_slug, sizeof(yg.params.slug));
	strlcpy(yg.params.version, config->yg_version, sizeof(yg.params.version));
	strlcpy(yg.params.build_path, config->yg_build_path, sizeof(yg.params.build_path));
	strlcpy(yg.params.build_sha, config->yg_build_sha, sizeof(yg.params.build_sha));
	strlcpy(yg.params.system, config->yg_system, sizeof(yg.params.system));
	yg.params.guest = config->yg_guest;
	strlcpy(yg.params.compat, config->yg_compat, sizeof(yg.params.compat));
	/* Ranked: the codeset's own Ranked (its GameSetup between games), one
	 * best-of-3 set per room, as Melee Unlocked plays it */
	yg.params.ranked = search->mode == SO_MODE_RANKED;
	if (search->mode == SO_MODE_DIRECT) {
		char code[24];
		so_yg_code_ascii(search->connect_code, search->connect_code_len, yg.params.direct, sizeof(yg.params.direct));
		if (!yg.params.direct[0]) {
			fail("YouGame Direct needs a code of letters, numbers and #");
			return 0;
		}
		if (!strchr(yg.params.direct, '#') && s_asked_pass) {
			/* the last search said the room has a password: this is it */
			s_asked_pass = 0;
			if (strlen(yg.params.direct) < sizeof(yg.params.pass) && so_ygws_wants_password(code, sizeof(code))) {
				strlcpy(yg.params.pass, yg.params.direct, sizeof(yg.params.pass));
				strlcpy(yg.params.direct, code, sizeof(yg.params.direct));
			}
		}
		s_asked_pass = 0;
		if (!strchr(yg.params.direct, '#')) {
			fail("Type your friend's full YouGame code, like ABCD#123");
			return 0;
		}
		/* the friend's room, as Melee Unlocked's Friends row (so_ygws.c frd_session) */
		yg.params.friends = 1;
		yg.params.pick_ch = s_pick_ch;
		yg.params.pick_color = s_pick_color;
	} else if (search->mode == SO_MODE_TEAMS) {
		/* Doubles (so_yg_dbl.h): a home of this player's own, held in mode doubles, then its search */
		u8 code[12];
		yg.params.doubles = 1;
		so_entropy_bytes(code, sizeof(code));
		so_ygd_room_code(code, yg.params.home);
		yg.params.pick_ch = s_pick_ch;
		yg.params.pick_color = s_pick_color;
	} else if (search->mode != SO_MODE_UNRANKED && search->mode != SO_MODE_RANKED) {
		fail("YouGame plays Ranked, Unranked, Doubles and Direct for now");
		return 0;
	}
	do
		so_entropy_bytes(&yg.params.token, sizeof(yg.params.token));
	while (!yg.params.token);
	yg.params.token |= 1;	/* as random64() | 1 */
	so_entropy_bytes(rnd, 8);
	{
		u64 m = 0;
		char hex[17];
		for (i = 0; i < 8; i++)
			m = (m << 8) | rnd[i];
		so_yg_hex64(m, hex);
		so_snprintf(yg.params.match, sizeof(yg.params.match), "yg-%s", hex);
	}
	so_entropy_bytes(rnd, sizeof(rnd));
	for (i = 0; i < 16; i++)
		so_snprintf(yg.params.player_id + 2 * i, 3, "%02x", rnd[i]);

	local = config->lan_ip ? config->lan_ip : so_local_ip();
	if (local) {
		so_format_ipv4(local, ip, sizeof(ip));
		so_snprintf(yg.params.lan, sizeof(yg.params.lan), "%s:%u", ip, (unsigned)port);
	}
	so_log("yg: searching (%s) from port %u", yg.params.ranked ? "ranked" : yg.params.doubles ? "doubles" : search->mode == SO_MODE_DIRECT ? "direct" : "unranked",
		(unsigned)port);
	SO_PHASE("yg stun");
	yg.phase = PH_STUN;
	yg.state = SO_MM_STUN;
	return 0;
}

void so_yg_poll(void)
{
	if (!ygp || yg.state == SO_MM_ERROR || yg.state == SO_MM_MATCHED || yg.state == SO_MM_IDLE)
		return;
	switch (yg.phase) {
	case PH_STUN:
		poll_stun();
		break;
	case PH_SESSION:
		poll_session();
		break;
	case PH_PUNCH:
		poll_punch();
		break;
	case PH_RELAY:
		poll_relay();
		break;
	}
}

void so_yg_stop(void)
{
	if (!ygp)
		return;
	if (yg.phase == PH_SESSION && so_ygws_state() == SO_YGWS_SIGNIN) {
		/* the code is on the player's phone: keep waiting for it */
		yg.state = SO_MM_IDLE;
		yg.kept = 1;
		return;
	}
	if (yg.phase != PH_STUN || yg.state != SO_MM_IDLE) {
		so_ygws_relay_off();
		so_ygws_cancel();
	}
	yg.phase = PH_STUN;
	yg.state = SO_MM_IDLE;
}

SoMmState so_yg_state(void)
{
	return ygp ? yg.state : SO_MM_IDLE;
}

const char *so_yg_error(void)
{
	return ygp ? yg.error : "Failed to start the YouGame session";
}

const SoMatchResult *so_yg_result(void)
{
	return ygp ? &yg.result : NULL;
}

int so_yg_phase(void)
{
	return yg.phase;
}
