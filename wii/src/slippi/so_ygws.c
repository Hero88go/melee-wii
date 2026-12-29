/* slippi_online/so_ygws.c
 * The YouGame session thread (see so_ygws.h). The site's routes and their
 * answers are yougame-native's online/src/host.cpp; the queue and room
 * frames its match.cpp and rooms.cpp, and Melee Unlocked's yougame_link.cpp.
 */
#include <malloc.h>
#include <stdlib.h>

#include "so_ygws.h"
#include "so_json.h"
#include "so_config.h"
#include "so_logsend.h"
#include "so_platform.h"
#include "so_client.h"
#include "so_socket.h"
#include "so_tls.h"
#include "so_util.h"
#include "so_ws.h"
#include "string.h"
#include "bearssl.h"

#define HANDSHAKE_MS 15000	/* (1.2.86: 10 s; below the game it takes longer) */
#define HTTP_WAIT_MS 10000
#define POLL_MS 100
#define QUEUE_PING_MS 15000
#define QUEUE_SILENT_MS 50000	/* three pings without an answer */
#define QUEUE_REOPEN_MS 30000
#define TICKET_RENEW_MS 240000
#define RENEW_CONNECT_MS 8000	/* a match may be waiting for it */
#define RENEW_ANSWER_MS 5000
#define QUEUE_QUICK_MS 10000	/* a queue that closes this soon, */
#define QUEUE_QUICK_MAX 5	/* this often in a row, is not taking this search */
#define ROOM_PING_MS 5000
#define CAND_EVERY_MS 1000
#define CAND_WAIT_MS 15000	/* yougame_link.cpp: an opponent who never answers */
#define RESP_MAX 16384
#define TOKEN_MARGIN_MS 60000

static SoMutex s_lock;
static SoEvent s_wake;
static int s_started;
static SoTls *s_http, *s_wstls;
static SoWs *s_ws;
static char *s_resp;

static volatile u32 s_session, s_cancelled;
static SoYgwsParams s_p;
static volatile SoYgwsState s_state = SO_YGWS_IDLE;
static char s_error[128], s_signin[160], s_signin_link[128];
static SoYgwsPeer s_peer;
static int s_peer_ready;
static char s_report[128];
static int s_report_pending;

/* Ranked (so_yg_ranked.h): the set, under s_lock; the room key of this search */
static SoYgrSet s_set;
static int s_ranked;
static char s_compat[48] = SO_YG_COMPAT;

/* the room relay */
#define RELAY_AGREE_MS 5000
#define RELAY_FLUSH_MS 16	/* Melee Unlocked's kFlushMs */
#define RELAY_POLL_MS 2
#define RELAY_SLOTS 48
#define RELAY_FRAME_MAX (8 * 1024)	/* one room msg (Rooms takes 16 KiB; Melee Unlocked 12) */
typedef struct {
	u8 to;
	u16 len;
	u8 data[1200];
} RelaySlot;
static RelaySlot *s_rtx;
static u32 s_rtx_head, s_rtx_tail;
static volatile int s_relay_want, s_relay_state, s_peer_relay_ok;
static volatile int s_my_port;	/* 1-based, for the relay */

/* the thread's own */
static char s_client_id[96], s_refresh[768], s_access[2048], s_name[48], s_code[24], s_build[96];
/* the site stood Melee Unlocked's live build in for this copy: its version (copy_version) */
static char s_copy_version[32];
static int s_stand_in;
static u32 s_access_until;
static char s_ticket_url[96], s_ticket[1536], s_room[32];
static u32 s_ticket_at;	/* a ticket lives 5 minutes at the rooms edge */

static int stopped(u32 id)
{
	return s_session != id || s_cancelled == id;
}

static void set_state(u32 id, SoYgwsState st)
{
	so_mutex_lock(&s_lock);
	if (!stopped(id))
		s_state = st;
	so_mutex_unlock(&s_lock);
}

static int s_quiet;	/* (the session thread's) a ticket's renewal: a refusal is only logged */

static void fail(u32 id, const char *text)
{
	int active;
	if (s_quiet) {
		so_log("yg: the renewal: %s", text);
		return;
	}
	so_mutex_lock(&s_lock);
	/* Slippi may win Both Unranked while YouGame's HTTP request is pending.
	 * A cancelled or replaced request must not revive the search or upload
	 * its interrupted response as a service failure. */
	active = !stopped(id);
	if (active) {
		strlcpy(s_error, text, sizeof(s_error));
		s_state = SO_YGWS_FAILED;
	}
	so_mutex_unlock(&s_lock);
	if (active) {
		so_log("yg: %s", text);
		so_logsend_trigger(text);
	}
}

static void nap(u32 id, u32 ms)
{
	u32 start = so_time_ms();
	while (!stopped(id) && so_time_ms() - start < ms)
		so_sleep_us(50000);
}

/* ---- URLs and HTTP ------------------------------------------------------ */

/* scheme://host[:port][/path]; https and wss are TLS. */
static int split_url(const char *url, char *host, int host_size, u16 *port, int *tls, char *path, int path_size)
{
	const char *p, *slash, *colon;
	int n;
	if (strncmp(url, "https://", 8) == 0 || strncmp(url, "wss://", 6) == 0) {
		*tls = 1;
		*port = 443;
	} else if (strncmp(url, "http://", 7) == 0 || strncmp(url, "ws://", 5) == 0) {
		*tls = 0;
		*port = 80;
	} else {
		return -1;
	}
	p = strstr(url, "://") + 3;
	slash = strchr(p, '/');
	if (!slash)
		slash = p + strlen(p);
	colon = memchr(p, ':', (size_t)(slash - p));
	n = (int)((colon ? colon : slash) - p);
	if (n <= 0 || n >= host_size)
		return -1;
	memcpy(host, p, (size_t)n);
	host[n] = '\0';
	if (colon) {
		long v = so_parse_long(colon + 1, NULL);
		if (v <= 0 || v > 65535)
			return -1;
		*port = (u16)v;
	}
	strlcpy(path, *slash ? slash : "/", path_size);
	return 0;
}

static int header_value(const char *head, const char *name, char *out, int size)
{
	const char *p = head;
	int nl = (int)strlen(name);
	while ((p = strstr(p, "\r\n")) != NULL) {
		int i;
		p += 2;
		for (i = 0; i < nl; i++) {
			char a = p[i], b = name[i];
			if (a >= 'A' && a <= 'Z')
				a += 32;
			if (a != b)
				break;
		}
		if (i == nl && p[nl] == ':') {
			const char *v = p + nl + 1, *e;
			int n;
			while (*v == ' ')
				v++;
			e = strstr(v, "\r\n");
			n = e ? (int)(e - v) : (int)strlen(v);
			if (n >= size)
				n = size - 1;
			memcpy(out, v, (size_t)n);
			out[n] = '\0';
			return 0;
		}
	}
	return -1;
}

/* Chunked transfer coding, in place. Returns the body's length. */
static int dechunk(char *body, int len)
{
	int in = 0, out = 0;
	while (in < len) {
		const char *end;
		long n = 0;
		int i;
		for (i = in; i < len && body[i] != '\r'; i++) {
			char c = body[i];
			int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
			if (d < 0)
				break;
			n = n * 16 + d;
		}
		end = strstr(body + i, "\r\n");
		if (!end || n == 0)
			break;
		in = (int)(end - body) + 2;
		if (in + n > len)
			n = len - in;
		memmove(body + out, body + in, (size_t)n);
		out += (int)n;
		in += (int)n + 2;
	}
	body[out] = '\0';
	return out;
}

/* (1.2.86) Every handshake of this thread's: below the game, or the character select froze for each */
static int tls_open(SoTls *t, const char *host, u32 addr, u16 port, int tls)
{
	int res;
	const int below = !so_client_in_match();	/* (a match's room opened again: at once, as before) */
	if (below)
		so_thread_below_game(1);
	res = so_tls_open(t, host, addr, port, tls, s_quiet ? RENEW_CONNECT_MS : HANDSHAKE_MS);
	if (below)
		so_thread_below_game(0);
	return res;
}

/* (1.2.86) The site's connection stays open between requests: a search made four to seven, a sign-in one every few
 * seconds, each with a handshake of its own. */
#define KEEP_MS 30000
static int s_keep;	/* s_http is open, its last answer read to its end */
static int s_keep_tls;
static u16 s_keep_port;
static u32 s_keep_at;
static char s_keep_host[64];

static void http_drop(void)
{
	if (s_keep)
		so_tls_close(s_http);
	s_keep = 0;
}

/* 1 when the answer in s_resp (len bytes, NUL-terminated) is whole and its connection can take another request */
static int http_whole(int len)
{
	char v[32];
	char *split = strstr(s_resp, "\r\n\r\n");
	int head, whole = 0;
	if (!split)
		return 0;
	head = (int)(split + 4 - s_resp);
	if (strncmp(s_resp + 9, "204", 3) == 0 || strncmp(s_resp + 9, "304", 3) == 0)
		return 1;	/* (never a body) */
	*split = '\0';
	if (header_value(s_resp, "transfer-encoding", v, sizeof(v)) == 0 && strstr(v, "chunked")) {
		/* chunk by chunk to the empty one */
		int at = head;
		while (at < len) {
			char *end = strstr(s_resp + at, "\r\n");
			long n = 0;
			const char *p;
			if (!end)
				break;
			for (p = s_resp + at; p < end; p++) {
				int d = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10
					: *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
				if (d < 0 || n > RESP_MAX)
					break;
				n = n * 16 + d;
			}
			at = (int)(end + 2 - s_resp);
			if (n == 0) {
				whole = len - at >= 2 && s_resp[at] == '\r' && s_resp[at + 1] == '\n';	/* (trailers: not kept) */
				break;
			}
			if (n > len - at)
				break;
			at += (int)n + 2;
		}
	} else if (header_value(s_resp, "content-length", v, sizeof(v)) == 0) {
		long n = so_parse_long(v, NULL);
		whole = n >= 0 && len - head >= n;
	}
	*split = '\r';
	return whole;
}

/* One request, on the connection the last one left or a fresh one. The answer's body,
 * NUL-terminated, is left in s_resp. Returns its length, or < 0 when no
 * answer came (status 0). */
static int http_once(u32 id, const char *method, const char *url, const char *type, const char *body, const char *bearer,
	int *status)
{
	static char req[4096];
	char host[64], path[768], value[32], hosthdr[80];
	u16 port;
	int tls, n, total = 0, blen = body ? (int)strlen(body) : 0;
	u32 addr;
	char *split;
	int whole = 0, reused;
	*status = 0;
	if (split_url(url, host, sizeof(host), &port, &tls, path, sizeof(path)) < 0)
		return -1;
	so_log("yg: %s %s%.40s", method, host, path);
	if (s_keep && (s_keep_port != port || s_keep_tls != tls || strcmp(s_keep_host, host) != 0 ||
		so_time_ms() - s_keep_at > KEEP_MS))
		http_drop();
	reused = s_keep;
again:
	total = 0;
	if (!s_keep) {
		u32 t0;
		if (so_resolve(host, &addr) < 0) {
			so_log("yg: could not resolve %s", host);
			return -2;
		}
		so_log("yg: %s is %u.%u.%u.%u; connecting", host, (unsigned)(addr >> 24), (unsigned)(addr >> 16) & 0xFF,
			(unsigned)(addr >> 8) & 0xFF, (unsigned)addr & 0xFF);
		t0 = so_time_ms();
		if (tls_open(s_http, host, addr, port, tls) < 0) {
			so_log("yg: connecting to %s failed (%s)", host, so_tls_error_text(s_http));
			return -3;
		}
		so_log("yg: connected to %s (%u ms)", host, (unsigned)(so_time_ms() - t0));
	}
	s_keep = 0;	/* until this answer is whole */
	if (port != (tls ? 443 : 80))
		so_snprintf(hosthdr, sizeof(hosthdr), "%s:%u", host, (unsigned)port);
	else
		strlcpy(hosthdr, host, sizeof(hosthdr));
	n = so_snprintf(req, sizeof(req), "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: melee-wii\r\n"
		"Accept: application/json\r\nConnection: keep-alive\r\n", method, path, hosthdr);
	if (bearer && bearer[0])
		n += so_snprintf(req + n, sizeof(req) - n, "Authorization: Bearer %s\r\n", bearer);
	if (body)
		n += so_snprintf(req + n, sizeof(req) - n, "Content-Type: %s\r\nContent-Length: %d\r\n", type, blen);
	n += so_snprintf(req + n, sizeof(req) - n, "\r\n");
	if (n >= (int)sizeof(req) - 1 || so_tls_write(s_http, req, (u32)n) < 0 ||
		(blen && so_tls_write(s_http, body, (u32)blen) < 0)) {
		so_tls_close(s_http);
		memset(req, 0, sizeof(req));	/* it held the access token */
		if (reused && !stopped(id)) {	/* the site had closed the kept connection: a fresh one */
			reused = 0;
			goto again;
		}
		return -4;
	}
	memset(req, 0, sizeof(req));
	while (total < RESP_MAX - 1 && !stopped(id)) {
		int r = so_tls_read(s_http, s_resp + total, (u32)(RESP_MAX - 1 - total), s_quiet ? RENEW_ANSWER_MS : HTTP_WAIT_MS);
		if (r <= 0)
			break;
		total += r;
		s_resp[total] = '\0';
		if ((whole = http_whole(total)) != 0)
			break;
	}
	s_resp[total] = '\0';
	if (total == 0 && reused && s_http->failed && !stopped(id)) {
		so_tls_close(s_http);	/* closed as the request went out */
		reused = 0;
		goto again;
	}
	if (total < 12 || strncmp(s_resp, "HTTP/1.", 7) != 0) {
		so_tls_close(s_http);
		return -5;
	}
	*status = (int)so_parse_long(s_resp + 9, NULL);
	so_log("yg: answer %d (%d bytes)", *status, total);
	split = strstr(s_resp, "\r\n\r\n");
	if (!split) {
		so_tls_close(s_http);
		return -5;
	}
	*split = '\0';
	if (whole && !(header_value(s_resp, "connection", value, sizeof(value)) == 0 && (value[0] == 'c' || value[0] == 'C'))) {
		s_keep = 1;
		s_keep_tls = tls;
		s_keep_port = port;
		s_keep_at = so_time_ms();
		strlcpy(s_keep_host, host, sizeof(s_keep_host));
	} else {
		so_tls_close(s_http);
	}
	n = total - (int)(split + 4 - s_resp);
	if (header_value(s_resp, "transfer-encoding", value, sizeof(value)) == 0 && strstr(value, "chunked")) {
		memmove(s_resp, split + 4, (size_t)n);
		n = dechunk(s_resp, n);
	} else {
		if (header_value(s_resp, "content-length", value, sizeof(value)) == 0) {
			long cl = so_parse_long(value, NULL);
			if (cl >= 0 && cl < n)
				n = (int)cl;
		}
		memmove(s_resp, split + 4, (size_t)n);
		s_resp[n] = '\0';
	}
	return n;
}

/* http_once, again up to twice a second apart when no answer came at all (status 0): a tester 12-11,
 * on Wi-Fi a connection to yougame.co opened and its answer never came, and the search said "Could not reach
 * YouGame" at once */
static int http(u32 id, const char *method, const char *url, const char *type, const char *body, const char *bearer,
	int *status)
{
	int n = http_once(id, method, url, type, body, bearer, status);
	for (int again = 0; again < (s_quiet ? 0 : 2) && *status == 0 && !stopped(id); again++) {
		so_log("yg: no answer; trying again");
		so_sleep_us(1000000);
		n = http_once(id, method, url, type, body, bearer, status);
	}
	return n;
}

static void json_text(const char *body, int len, const char *key, char *out, int size)
{
	SoJson doc;
	out[0] = '\0';
	if (len > 0 && so_json_parse(&doc, body, (u32)len) == 0 && so_json_type(&doc) == SO_JSON_OBJECT)
		so_json_get_string(&doc, key, out, size, "");
}

static void url(char *out, int size, const char *path)
{
	so_snprintf(out, size, "%s%s", s_p.site, path);
}

/* ---- sign-in ------------------------------------------------------------ */

static void write_session(void);
static volatile int s_save_pending;

/* The sign-in, kept on the card. In the launcher's sign-in (signin_only) not
 * from this thread: Seimy 12-11, the card's write from it never returned and
 * the sign-in stayed on "Connecting" after YouGame had answered (as its read
 * did, 1.2.9). The launcher's thread writes it (so_ygws_flush_session). */
static void save_session(void)
{
	/* never from this thread: the launcher's thread writes it at the sign-in's end, the online
	 * client's thread in a game (so_client.c, beside its own card writes; a tester 12-11:
	 * YouGame's searches crashed, Slippi's never; each refreshed and saved the token here) */
	s_save_pending = 1;
}

int so_ygws_flush_session(void)
{
	if (!s_save_pending)
		return 0;
	s_save_pending = 0;
	write_session();
	return 1;
}

static void write_session(void)
{
	static char text[1536];
	SoJsonWriter w;
	int n;
	so_jw_init(&w, text, sizeof(text));
	so_jw_object_begin(&w);
	so_jw_key(&w, "refresh");
	so_jw_string(&w, s_refresh);
	so_jw_key(&w, "site");
	so_jw_string(&w, s_p.site);
	/* the account's name, for the launcher's "YouGame account" line */
	so_jw_key(&w, "name");
	so_jw_string(&w, s_name);
	/* the account's code (ABCD#123), for the developers' DEV tag offline */
	so_jw_key(&w, "code");
	so_jw_string(&w, s_code);
	so_jw_object_end(&w);
	n = so_jw_finish(&w);
	if (n < 0 || so_write_file(SO_YG_SESSION_PATH, text, (u32)n) < 0)
		so_log("yg: could not save the sign-in");
	memset(text, 0, sizeof(text));
}

/* The saved sign-in as read at the game's start, on its main thread
 * (so_ygws_preload_session): the session thread never reads the card
 * (a tester 12-11: YouGame's search crashed where Slippi's played; the
 * session thread's card read had already hung Seimy's sign-in) */
static int s_preloaded;
static char s_pre_site[64], s_pre_refresh[768], s_pre_name[48], s_pre_code[24];

void so_ygws_preload_session(void)
{
	static char text[1536];
	SoJson doc;
	int n = so_read_file(SO_YG_SESSION_PATH, text, sizeof(text) - 1);
	s_preloaded = 1;
	s_pre_site[0] = s_pre_refresh[0] = s_pre_name[0] = s_pre_code[0] = '\0';
	if (n > 0) {
		text[n] = '\0';
		if (so_json_parse(&doc, text, (u32)n) == 0 && so_json_type(&doc) == SO_JSON_OBJECT) {
			so_json_get_string(&doc, "site", s_pre_site, sizeof(s_pre_site), "");
			so_json_get_string(&doc, "refresh", s_pre_refresh, sizeof(s_pre_refresh), "");
			so_json_get_string(&doc, "name", s_pre_name, sizeof(s_pre_name), "");
			so_json_get_string(&doc, "code", s_pre_code, sizeof(s_pre_code), "");
		}
	}
	memset(text, 0, sizeof(text));
	so_log("yg: the saved sign-in read at the start (%s)", s_pre_refresh[0] ? "there" : "none");
}

static void load_session(void)
{
	static char text[1536];
	char site[64];
	SoJson doc;
	int n;
	if (s_preloaded) {
		/* (the start's copy; a newer token this session got stays: only the first search takes it) */
		if (!s_refresh[0] && strcmp(s_pre_site, s_p.site) == 0) {
			strlcpy(s_refresh, s_pre_refresh, sizeof(s_refresh));
			strlcpy(s_name, s_pre_name, sizeof(s_name));
			strlcpy(s_code, s_pre_code, sizeof(s_code));
		}
		return;
	}
	n = so_read_file(SO_YG_SESSION_PATH, text, sizeof(text) - 1);
	s_refresh[0] = '\0';
	if (n <= 0)
		return;
	text[n] = '\0';
	if (so_json_parse(&doc, text, (u32)n) == 0 && so_json_type(&doc) == SO_JSON_OBJECT) {
		so_json_get_string(&doc, "site", site, sizeof(site), "");
		if (strcmp(site, s_p.site) == 0) {
			so_json_get_string(&doc, "refresh", s_refresh, sizeof(s_refresh), "");
			so_json_get_string(&doc, "name", s_name, sizeof(s_name), "");
			so_json_get_string(&doc, "code", s_code, sizeof(s_code), "");
		}
	}
	memset(text, 0, sizeof(text));
}

/* host.cpp takeTokens: the new refresh token is kept before the access
 * token is used (the old one is spent). */
static int take_tokens(int len)
{
	char refresh[sizeof(s_refresh)];
	SoJson doc;
	long expires;
	if (len <= 0 || so_json_parse(&doc, s_resp, (u32)len) < 0)
		return -1;
	so_json_get_string(&doc, "refresh_token", refresh, sizeof(refresh), "");
	so_json_get_string(&doc, "access_token", s_access, sizeof(s_access), "");
	if (!refresh[0] || !s_access[0])
		return -1;
	strlcpy(s_refresh, refresh, sizeof(s_refresh));
	save_session();
	expires = so_json_get_long(&doc, "expires_in", 3600);
	if (expires < 60 || expires > 86400)
		expires = 3600;
	s_access_until = so_time_ms() + (u32)expires * 1000 - TOKEN_MARGIN_MS;
	memset(refresh, 0, sizeof(refresh));
	return 0;
}

static int get_client(u32 id)
{
	char u[256], slug[96];
	int status, n;
	if (s_client_id[0])
		return 0;
	so_yg_form_escape(s_p.slug, slug, sizeof(slug));
	so_snprintf(u, sizeof(u), "%s/oauth/game-client?game=%s", s_p.site, slug);
	n = http(id, "GET", u, NULL, NULL, NULL, &status);
	if (status == 200)
		json_text(s_resp, n, "client_id", s_client_id, sizeof(s_client_id));
	if (s_client_id[0])
		return 0;
	fail(id, status == 0 ? "Could not reach YouGame: check Wii Settings > Internet"
		: "This game isn't on YouGame right now");
	return -1;
}

static int form_post(u32 id, const char *path, const char *form, int *status)
{
	char u[160];
	url(u, sizeof(u), path);
	return http(id, "POST", u, "application/x-www-form-urlencoded", form, NULL, status);
}

/* RFC 8628: a code on the TV, approved on a phone or PC. */
static int device_signin(u32 id)
{
	static char form[1024];
	char cid[160], dev[256];
	SoYgDeviceCode dc;
	u32 until, wait;
	int status, n;
	so_yg_form_escape(s_client_id, cid, sizeof(cid));
	so_snprintf(form, sizeof(form), "client_id=%s&scope=player&device_label=Wii", cid);
	n = form_post(id, "/oauth/device_authorization", form, &status);
	if (status != 200 || so_yg_device_code_parse(s_resp, (u32)(n > 0 ? n : 0), &dc) < 0) {
		fail(id, status == 0 ? "Could not reach YouGame" : "Couldn't start the YouGame sign-in. Try again.");
		return -1;
	}
	so_mutex_lock(&s_lock);
	strlcpy(s_signin_link, dc.verify_complete, sizeof(s_signin_link));
	so_snprintf(s_signin, sizeof(s_signin), "YouGame: go to %s and enter %s", dc.verify[0] ? dc.verify : s_p.site,
		dc.user);
	so_mutex_unlock(&s_lock);
	so_log("yg: sign-in code shown (expires in %u s)", (unsigned)dc.expires_s);
	set_state(id, SO_YGWS_SIGNIN);
	so_yg_form_escape(dc.device, dev, sizeof(dev));
	until = so_time_ms() + dc.expires_s * 1000;
	wait = dc.interval_s * 1000;
	while (!stopped(id) && (s32)(so_time_ms() - until) < 0) {
		char error[32];
		nap(id, wait);
		/* (1.2.70) never during a match: each poll is a TLS connection, and one every 5 s ran through whole
		 * matches (CO 12-19). It goes on after the match, while the code is still good. */
		if (so_client_in_match()) {
			so_log("yg: the sign-in waits for the match to end");
			while (!stopped(id) && so_client_in_match())
				nap(id, 1000);
		}
		if (stopped(id))
			break;
		so_snprintf(form, sizeof(form),
			"grant_type=urn%%3Aietf%%3Aparams%%3Aoauth%%3Agrant-type%%3Adevice_code&device_code=%s&client_id=%s", dev,
			cid);
		n = form_post(id, "/oauth/token", form, &status);
		if (status == 200) {
			if (take_tokens(n) < 0)
				break;
			so_log("yg: signed in");
			set_state(id, SO_YGWS_CONNECTING);
			return 0;
		}
		json_text(s_resp, n, "error", error, sizeof(error));
		if (status == 400 && strcmp(error, "slow_down") == 0)
			wait += 5000;
		else if (status == 400 && strcmp(error, "authorization_pending") == 0)
			continue;
		else if (status == 400 && strcmp(error, "access_denied") == 0) {
			if (!stopped(id))
				fail(id, "The YouGame sign-in was declined");
			return -1;
		} else if (status != 0 && status < 500 && status != 429)
			break;
	}
	if (!stopped(id))
		fail(id, "The YouGame sign-in ended. Try again.");
	return -1;
}

/* A working access token: refreshed, or signed in afresh. */
static int sign_in(u32 id, int fresh)
{
	static char form[1536];
	char cid[160], ref[sizeof(s_refresh) * 3];
	int status, n;
	if (!fresh && s_access[0] && (s32)(so_time_ms() - s_access_until) < 0)
		return 0;
	if (get_client(id) < 0)
		return -1;
	if (s_refresh[0]) {
		so_yg_form_escape(s_client_id, cid, sizeof(cid));
		so_yg_form_escape(s_refresh, ref, sizeof(ref));
		so_snprintf(form, sizeof(form), "grant_type=refresh_token&refresh_token=%s&client_id=%s", ref, cid);
		n = form_post(id, "/oauth/token", form, &status);
		memset(form, 0, sizeof(form));
		memset(ref, 0, sizeof(ref));
		if (status == 200 && take_tokens(n) == 0)
			return 0;
		if (status == 400) {
			so_log("yg: the saved sign-in was refused; signing in again");
			s_refresh[0] = '\0';
			save_session();
		} else {
			fail(id, status == 0 ? "Could not reach YouGame" : "YouGame is busy. Try again soon.");
			return -1;
		}
	}
	if (s_quiet)
		return -1;	/* a ticket's renewal: no code on the TV in the middle of a search */
	return device_signin(id);
}

static void who(u32 id)
{
	char u[160];
	int status, n;
	url(u, sizeof(u), "/api/multiplayer/code");
	n = http(id, "GET", u, NULL, NULL, s_access, &status);
	if (status == 200) {
		json_text(s_resp, n, "name", s_name, sizeof(s_name));
		json_text(s_resp, n, "code", s_code, sizeof(s_code));
		if (s_name[0] && s_refresh[0])
			save_session();	/* the name beside the sign-in */
	}
	if (!s_name[0])
		strlcpy(s_name, "Player", sizeof(s_name));
}

/* ---- this copy's build -------------------------------------------------- */

static int program_sha(char out[65])
{
	static u8 chunk[32768] __attribute__((aligned(32)));
	static u8 bounce[4096] __attribute__((aligned(32)));
	br_sha256_context sha;
	u8 digest[32];
	u32 off = 0;
	int err = 0, n, i;
	void *f = so_file_open(s_p.build_path, &err);
	if (!f)
		return -1;
	br_sha256_init(&sha);
	while ((n = so_file_read_at(f, off, chunk, sizeof(chunk), bounce, sizeof(bounce))) > 0) {
		br_sha256_update(&sha, chunk, (size_t)n);
		off += (u32)n;
	}
	so_file_close(f);
	if (n < 0 || off == 0)
		return -1;
	br_sha256_out(&sha, digest);
	for (i = 0; i < 32; i++)
		so_snprintf(out + 2 * i, 3, "%02x", digest[i]);
	return 0;
}

static int find_build(u32 id)
{
	char u[384], slug[96], ver[96], sha[65];
	int status, n;
	if (s_build[0])
		return 0;
	s_stand_in = 0;
	s_copy_version[0] = '\0';
	if (s_p.build_sha[0])
		strlcpy(sha, s_p.build_sha, sizeof(sha));
	else if (program_sha(sha) < 0) {
		fail(id, "Could not read this program to name it to YouGame");
		return -1;
	}
	so_yg_form_escape(s_p.slug, slug, sizeof(slug));
	so_yg_form_escape(s_p.version, ver, sizeof(ver));
	/* system: what this is, honestly; the site names no build for it until
	 * YouGame lists Wii copies (outside-build.ts hostSystem has none) */
	so_snprintf(u, sizeof(u), "%s/api/native/builds/by-file?slug=%s&sha256=%s%s%s&system=wii-ppc", s_p.site, slug,
		sha, ver[0] ? "&version=" : "", ver);
	n = http(id, "GET", u, NULL, NULL, NULL, &status);
	if (status == 200)
		json_text(s_resp, n, "build_id", s_build, sizeof(s_build));
	if (s_build[0])
		return 0;
	if (status == 404 && s_p.system[0]) {
		/* A copy no build row names plays as Melee Unlocked's live build stands
		 * in for it (yougame-native host.cpp build(): "by": "listing"), in the
		 * live version's pool. The site names that build and version to a copy
		 * that asks with a version older than every listed one ("Replaced
		 * build": current_build, current_version), so the Wii follows each
		 * Melee Unlocked release without being changed. */
		/* The newest of Windows' and the configured system's live builds (owner 12-11: the PC on 1.0.73
		 * and the Wii standing in as Linux's 1.0.72 never met; YouGame pools by version) */
		static const char *const systems[2] = { "windows-x64", NULL };
		char sys[48], cur_build[96], cur_version[32], best_build[96] = "", best_version[32] = "", best_sys[24] = "";
		for (int k = 0; k < 2; k++) {
			const char *one = systems[k] ? systems[k] : s_p.system;
			if (k == 1 && strcmp(one, systems[0]) == 0)
				break;
			so_yg_form_escape(one, sys, sizeof(sys));
			so_snprintf(u, sizeof(u), "%s/api/native/builds/by-file?slug=%s&sha256=%s&version=0&system=%s", s_p.site, slug,
				sha, sys);
			n = http(id, "GET", u, NULL, NULL, NULL, &status);
			if (stopped(id))
				return -1;
			json_text(s_resp, n, "current_build", cur_build, sizeof(cur_build));
			json_text(s_resp, n, "current_version", cur_version, sizeof(cur_version));
			if (cur_build[0] && cur_version[0] && (!best_version[0] || so_version_newer(cur_version, best_version))) {
				strlcpy(best_build, cur_build, sizeof(best_build));
				strlcpy(best_version, cur_version, sizeof(best_version));
				strlcpy(best_sys, one, sizeof(best_sys));
			}
		}
		if (best_build[0]) {
			strlcpy(s_build, best_build, sizeof(s_build));
			strlcpy(s_copy_version, best_version, sizeof(s_copy_version));
			s_stand_in = 1;
			so_log("yg: plays as Melee Unlocked %s (%s, the live build standing in)", best_version, best_sys);
			return 0;
		}
		so_log("yg: no stand-in build: %d", status);
	}
	if (stopped(id))
		return -1;	/* (cancelled mid-lookup: its cut answer is no verdict; a tester 12-11 saw "out of date") */
	so_log("yg: build lookup answered %d for sha256 %s", status, sha);
	fail(id, status == 0 ? "Could not reach YouGame"
		: status == 404 ? "YouGame doesn't recognise this copy (melee-wii): it must be listed on YouGame first"
		: status == 410 ? "This copy is out of date. Get the newest one to play online."
		: "YouGame is busy. Try again soon.");
	return -1;
}

/* ---- the ticket --------------------------------------------------------- */

/* room, direct: "" for none (this search's own, or the room it is renewed for) */
static int get_ticket(u32 id, const char *room, const char *direct)
{
	static char body[1024];
	char u[160], code[32];
	int attempt, status = 0, n = -1;
	SoJson doc;
	if (so_yg_ticket_body(body, sizeof(body), s_p.slug, s_build, s_p.player_id, s_name, s_stand_in ? s_copy_version : s_p.version,
			s_compat, room, direct, s_p.ranked, s_stand_in, s_p.guest) < 0) {
		fail(id, "Could not build the YouGame ticket");
		return -1;
	}
	url(u, sizeof(u), "/api/multiplayer/ticket");
	for (attempt = 0; attempt < 3 && !stopped(id); attempt++) {
		n = http(id, "POST", u, "application/json", body, s_access, &status);
		if (status == 200 && n > 0 && so_json_parse(&doc, s_resp, (u32)n) == 0) {
			so_json_get_string(&doc, "url", s_ticket_url, sizeof(s_ticket_url), "");
			so_json_get_string(&doc, "ticket", s_ticket, sizeof(s_ticket), "");
			so_json_get_string(&doc, "room", s_room, sizeof(s_room), "");
			if (s_p.ranked && !so_yg_ticket_contract_ok(&doc)) {
				/* yougame_link.cpp: the set's rules must come back with the ticket */
				fail(id, "YouGame did not return the Ranked best-of-three rules. Please try again later.");
				return -1;
			}
			if (s_ticket_url[0] && s_ticket[0]) {
				s_ticket_at = so_time_ms();
				return 0;
			}
		}
		if (status == 401 && attempt == 0 && !s_p.guest) {
			if (sign_in(id, 1) < 0)
				return -1;
			continue;
		}
		if (status == 503 && attempt < 2 && !s_quiet) {
			nap(id, 1000 * (u32)(attempt + 1));
			continue;
		}
		break;
	}
	if (stopped(id))
		return -1;
	json_text(s_resp, n, "code", code, sizeof(code));
	so_log("yg: ticket refused: %d %s", status, code);
	/* ranked::ticket_error */
	if (strcmp(code, "ranked_signed_out") == 0) {
		fail(id, "Sign in to YouGame to play Ranked.");
		return -1;
	}
	if (strcmp(code, "ranked_off") == 0) {
		fail(id, "Ranked is off for this game.");
		return -1;
	}
	{
		char text[128];
		json_text(s_resp, n, "error", text, sizeof(text));
		fail(id, status == 0 ? "Could not reach YouGame" : text[0] ? text : "YouGame refused the match ticket");
	}
	return -1;
}

/* ---- sockets: the queue and the room ------------------------------------ */

static int ws_open_on(SoTls *tls, SoWs *ws, const char *base, const char *path)
{
	char host[64], ignored[8], wsurl[128];
	u16 port;
	int secure;
	u32 addr;
	/* rooms.cpp: the site names its rooms server by its web address */
	if (strncmp(base, "https://", 8) == 0)
		so_snprintf(wsurl, sizeof(wsurl), "wss://%s", base + 8);
	else if (strncmp(base, "http://", 7) == 0)
		so_snprintf(wsurl, sizeof(wsurl), "ws://%s", base + 7);
	else
		strlcpy(wsurl, base, sizeof(wsurl));
	if (split_url(wsurl, host, sizeof(host), &port, &secure, ignored, sizeof(ignored)) < 0 || so_resolve(host, &addr) < 0)
		return -1;
	if (tls_open(tls, host, addr, port, secure) < 0) {
		so_log("yg: connecting to the rooms server failed (%s)", so_tls_error_text(tls));
		return -1;
	}
	if (so_ws_open(ws, tls, host, path, HANDSHAKE_MS) < 0) {
		so_log("yg: the rooms server's upgrade failed");
		so_tls_close(tls);
		return -1;
	}
	return 0;
}

static int ws_connect(u32 id, const char *base, const char *path)
{
	(void)id;
	return ws_open_on(s_wstls, s_ws, base, path);
}

static void ws_send(const char *text)
{
	so_ws_send_text(s_ws, text, (u32)strlen(text));
}

static void ws_ping(void)
{
	char ping[48];
	so_snprintf(ping, sizeof(ping), "{\"t\":\"ping\",\"at\":%u}", (unsigned)so_time_ms());
	ws_send(ping);
}

static void ws_end(void)
{
	/* a clean close (1000), never "leave": Rooms keeps the seat's match */
	so_ws_send_close(s_ws);
	so_tls_close(s_wstls);
}

/* (1.2.86) A ticket near its 5 minutes, before the queue or the room is opened with it: another one, the search's state
 * and error kept (get_ticket ends the session's on a refusal). 0 when s_ticket is fresh. */
static int renew_ticket(u32 id, const char *room)
{
	char url_was[sizeof(s_ticket_url)], ticket_was[sizeof(s_ticket)], code[sizeof(s_room)], direct[sizeof(s_p.direct)] = "";
	SoYgwsState was = SO_YGWS_IDLE;
	u32 at_was = s_ticket_at;
	int res, ours;
	if (so_time_ms() - s_ticket_at <= TICKET_RENEW_MS)
		return 0;
	so_mutex_lock(&s_lock);
	ours = !stopped(id);
	if (ours) {
		was = s_state;
		if (!room)
			strlcpy(direct, s_p.direct, sizeof(direct));
	}
	so_mutex_unlock(&s_lock);
	if (!ours)
		return -1;
	so_log("yg: the search's ticket is %u s old: another", (unsigned)((so_time_ms() - s_ticket_at) / 1000));
	strlcpy(url_was, s_ticket_url, sizeof(url_was));
	strlcpy(ticket_was, s_ticket, sizeof(ticket_was));
	strlcpy(code, s_room, sizeof(code));
	s_quiet = 1;
	res = get_ticket(id, room ? room : "", direct);	/* (a room: for it by its code, never a new search) */
	s_quiet = 0;
	set_state(id, was);	/* (a refreshed sign-in moves it) */
	if (res < 0) {
		strlcpy(s_ticket_url, url_was, sizeof(s_ticket_url));
		strlcpy(s_ticket, ticket_was, sizeof(s_ticket));
		s_ticket_at = at_was;
	}
	strlcpy(s_room, code, sizeof(s_room));
	return res;
}

static int queue_open(u32 id)
{
	static char path[1800];
	char enc[1600];
	so_yg_form_escape(s_ticket, enc, sizeof(enc));
	so_snprintf(path, sizeof(path), "/match?ticket=%s&accept=1", enc);
	return ws_connect(id, s_ticket_url, path);
}

/* The queue's socket dropped: open it again, as Melee Unlocked does (the player pressed search once). */
static int queue_reopen(u32 id)
{
	u32 start = so_time_ms();
	so_log("yg: the queue's connection dropped; opening it again");
	while (!stopped(id) && so_time_ms() - start < QUEUE_REOPEN_MS) {
		(void)renew_ticket(id, NULL);
		if (!stopped(id) && queue_open(id) == 0) {
			so_log("yg: back in the queue");
			return 0;
		}
		nap(id, 1000);
	}
	return -1;
}

/* The queue: accept each proposal; a go (or matched) names the room. */
static int queue(u32 id)
{
	char ticket2[sizeof(s_ticket)], paused[96] = "";
	u32 ping_at, heard_at;
	int quick = 0, answers = 0;	/* answers: this service answers pings, so its silence means a dead socket */
	u32 opened_at;
	long waiting = -1;
	http_drop();
	if (queue_open(id) < 0) {
		fail(id, "Could not reach the YouGame queue");
		return -1;
	}
	set_state(id, SO_YGWS_QUEUED);
	so_log("yg: in the queue");
	ping_at = heard_at = opened_at = so_time_ms();
	while (!stopped(id)) {
		int res = so_ws_poll(s_ws, POLL_MS);
		if (res == SO_WS_MESSAGE || res == SO_WS_FRAME) {
			heard_at = so_time_ms();
			if (s_ws->pongs)
				answers = 1;
		} else if (res != SO_WS_CLOSED && answers && so_time_ms() - heard_at >= QUEUE_SILENT_MS) {
			so_log("yg: the queue has been silent for %u s", (unsigned)((so_time_ms() - heard_at) / 1000));
			res = SO_WS_CLOSED;
		}
		if (res == SO_WS_MESSAGE) {
			SoJson doc;
			char t[24], prop[40], msg[160];
			if (so_json_parse(&doc, s_ws->msg, s_ws->msg_len) < 0)
				continue;
			so_json_get_string(&doc, "t", t, sizeof(t), "");
			if (!t[0])
				so_json_get_string(&doc, "type", t, sizeof(t), "");
			if (strcmp(t, "pong") == 0) {
				answers = 1;
			} else if (strcmp(t, "searching") == 0) {
				/* who else waits, and the service's own line for a search nobody can meet (paused) */
				long w = so_json_get_long(&doc, "waiting", -1);
				char why[sizeof(paused)];
				so_json_get_string(&doc, "paused", why, sizeof(why), "");
				if (w != waiting || strcmp(why, paused) != 0)
					so_log("yg: searching, %ld waiting%s%s", w, why[0] ? ": " : "", why);
				waiting = w;
				strlcpy(paused, why, sizeof(paused));
			} else if (strcmp(t, "proposal") == 0) {
				so_json_get_string(&doc, "id", prop, sizeof(prop), "");
				so_snprintf(msg, sizeof(msg), "{\"type\":\"accept\",\"proposal\":\"%s\"}", prop);
				if (strlen(prop) == 32)
					ws_send(msg);
			} else if (strcmp(t, "matched") == 0 || strcmp(t, "go") == 0) {
				so_json_get_string(&doc, "room", s_room, sizeof(s_room), "");
				so_json_get_string(&doc, "ticket", ticket2, sizeof(ticket2), "");
				if (ticket2[0]) {
					strlcpy(s_ticket, ticket2, sizeof(s_ticket));
					s_ticket_at = so_time_ms();
				}
				ws_end();
				if (!s_room[0]) {
					fail(id, "YouGame didn't name a match room");
					return -1;
				}
				so_log("yg: opponent found");
				/* after a long search the room would refuse the old ticket */
				(void)renew_ticket(id, s_room);
				http_drop();
				return stopped(id) ? -1 : 0;
			} else if (strcmp(t, "search-error") == 0 || strcmp(t, "error") == 0) {
				so_json_get_string(&doc, t[0] == 's' ? "message" : "error", msg, sizeof(msg), "YouGame stopped the search");
				ws_end();
				fail(id, msg);
				return -1;
			}
		} else if (res == SO_WS_CLOSED) {
			u32 code = s_ws->close_code;
			so_tls_close(s_wstls);
			/* a close that says the search itself is over (yougame_link.cpp): another search of this
			 * account took over, or a refusal. Any other: the queue again. */
			if (code == 4000) {
				fail(id, "This account started a search somewhere else, so this one stopped");
				return -1;
			}
			/* (one that opens and closes again at once is not a drop: later each time, then no more) */
			quick = so_time_ms() - opened_at < QUEUE_QUICK_MS ? quick + 1 : 0;
			if (quick)
				nap(id, 1000 * (u32)quick);
			if (code == 4003 || code == 4403 || code == 1008 || quick >= QUEUE_QUICK_MAX || queue_reopen(id) < 0) {
				http_drop();
				if (stopped(id))
					return -1;
				fail(id, "Lost the connection to the YouGame queue");
				return -1;
			}
			http_drop();
			ping_at = heard_at = opened_at = so_time_ms();
			continue;
		}
		if (so_time_ms() - ping_at >= QUEUE_PING_MS) {
			ws_ping();
			so_ws_send_ping(s_ws);	/* (every WebSocket server answers this one) */
			ping_at = so_time_ms();
		}
	}
	ws_end();
	return -1;
}

/* so_socket's hook (network thread): queued for the room thread */
static void relay_send(u32 addr, u16 port, const u8 *data, u32 len)
{
	RelaySlot *slot;
	(void)port;
	if (len > sizeof(slot->data))
		return;
	so_mutex_lock(&s_lock);
	if (s_rtx_head - s_rtx_tail >= RELAY_SLOTS)
		s_rtx_tail++;	/* the oldest goes first, as UDP loss: ENet resends */
	slot = &s_rtx[s_rtx_head % RELAY_SLOTS];
	slot->to = (u8)(addr & 0xFF);
	slot->len = (u16)len;
	memcpy(slot->data, data, len);
	s_rtx_head++;
	so_mutex_unlock(&s_lock);
}

/* Sends what the hook queued, as few room messages as fit. */
static void relay_flush(void)
{
	static char frame[RELAY_FRAME_MAX + 64];
	static RelaySlot slot;
	int len = 0;
	for (;;) {
		int n;
		so_mutex_lock(&s_lock);
		if (s_rtx_tail == s_rtx_head) {
			so_mutex_unlock(&s_lock);
			break;
		}
		slot = s_rtx[s_rtx_tail % RELAY_SLOTS];
		so_mutex_unlock(&s_lock);
		n = so_yg_relay_add(frame, len, RELAY_FRAME_MAX, s_my_port, slot.to, slot.data, slot.len);
		if (n < 0 && len) {
			if (so_yg_relay_end(frame, len, sizeof(frame)) > 0)
				ws_send(frame);
			len = 0;
			continue;	/* the same datagram, in a new frame */
		}
		len = n < 0 ? 0 : n;
		so_mutex_lock(&s_lock);
		s_rtx_tail++;
		so_mutex_unlock(&s_lock);
	}
	if (len && so_yg_relay_end(frame, len, sizeof(frame)) > 0)
		ws_send(frame);
}

static void relay_in(int from, const u8 *data, u32 n, void *ctx)
{
	(void)ctx;
	so_socket_inject(SO_RELAY_NET | (u32)from, SO_RELAY_PORT, data, n);
}

/* The opponent's relay words; 1 when the frame was one. */
static int relay_frame(const SoJson *frame, const char *their_conn, int their_port)
{
	SoJson d;
	char from[64], kind[16], compat[48];
	so_json_get_string(frame, "from", from, sizeof(from), "");
	if (strcmp(from, their_conn) != 0 || so_json_get(frame, "d", &d) < 0 || so_json_type(&d) != SO_JSON_OBJECT)
		return 0;
	so_json_get_string(&d, "k", kind, sizeof(kind), "");
	if (strcmp(kind, "mu.relay") == 0) {
		if (s_relay_state == 1 && so_json_get_long(&d, "s", 0) == their_port)
			so_yg_relay_parse(frame, s_my_port, relay_in, NULL);
		return 1;
	}
	so_json_get_string(&d, "kind", kind, sizeof(kind), "");
	so_json_get_string(&d, "compat", compat, sizeof(compat), "");
	if (strcmp(kind, "mu-relay-ok") == 0 && so_json_get_long(&d, "v", 0) == 1 && strcmp(compat, s_compat) == 0) {
		s_peer_relay_ok = 1;
		return 1;
	}
	return 0;
}

static void publish_peer(u32 id, const SoYgwsPeer *p)
{
	so_mutex_lock(&s_lock);
	if (s_session == id) {
		s_peer = *p;
		s_peer_ready = 1;
		s_state = SO_YGWS_PEER;
	}
	so_mutex_unlock(&s_lock);
}

static int renew_ticket(u32 id, const char *room);

/* The room socket dropped: open it again for up to 15 s, as Melee Unlocked
 * does (yougame_link.cpp), with a fresh ticket once this one is 4 minutes
 * old (renewals at most every 1.5 s). Returns 1 when it is open again. */
static int reopen_room(u32 id, char *path, int path_size)
{
	char code[sizeof(s_room)], enc[1600];
	u32 until = so_time_ms() + 15000, renewed = 0;
	strlcpy(code, s_room, sizeof(code));
	so_log("yg: the room socket dropped; reconnecting");
	while (!stopped(id) && (s32)(so_time_ms() - until) < 0) {
		nap(id, 250);
		if (so_time_ms() - s_ticket_at > 240000 && (!renewed || so_time_ms() - renewed >= 1500)) {
			renewed = so_time_ms();
			(void)renew_ticket(id, code);
			http_drop();
		}
		so_yg_form_escape(s_ticket, enc, sizeof(enc));
		so_snprintf(path, path_size, "/room/%s?ticket=%s", code, enc);
		if (ws_connect(id, s_ticket_url, path) == 0) {
			so_log("yg: back in the room");
			return 1;
		}
	}
	return 0;
}

/* The room: seats, our candidate to the other seat each second, theirs in;
 * then the room stays open (pings, the link report) for the match. */
static void room(u32 id)
{
	static char path[1800], out[1024];
	static SoYgwsPeer peer;
	char enc[1600], me[64] = "";
	SoYgSeat seats[SO_YG_MAX_SEATS];
	int nseats = 0, have_peer = 0, revision = 0, configured = 0;
	char host[64] = "";
	u32 ping_at, cand_at = 0, full_at = 0, after_peer = 0, agree_until = 0, flush_at = 0, drain_until = 0;
	so_yg_form_escape(s_ticket, enc, sizeof(enc));
	so_snprintf(path, sizeof(path), "/room/%s?ticket=%s", s_room, enc);
	if (ws_connect(id, s_ticket_url, path) < 0) {
		fail(id, "Could not open the match's room");
		return;
	}
	set_state(id, SO_YGWS_ROOM);
	memset(&peer, 0, sizeof(peer));
	s_relay_want = s_relay_state = s_peer_relay_ok = 0;
	s_rtx_head = s_rtx_tail = 0;
	ping_at = so_time_ms();
	for (;;) {
		int res, i, mine = -1, other = -1;
		u32 now = so_time_ms();
		if (stopped(id)) {
			/* Ranked: the room's result first (yougame_link.cpp close_room) */
			int keep = 0, flush = 0;
			SoYgrMsg m;
			so_mutex_lock(&s_lock);
			if (s_ranked && configured) {
				if (!drain_until) {
					drain_until = now + SO_YGR_DRAIN_MS;
					so_log("yg: ranked: leaving the room (%s)", so_ygr_leaves_at_once(&s_set) ? "conceded" : "waiting for its result");
				}
				if (so_ygr_leaves_at_once(&s_set))
					flush = so_ygr_flush(&s_set, &m);
				else
					keep = so_ygr_needs_drain(&s_set) && (s32)(now - drain_until) < 0;
			}
			so_mutex_unlock(&s_lock);
			if (flush) {
				ws_send(m.text);
				so_mutex_lock(&s_lock);
				so_ygr_sent(&s_set, &m);
				keep = so_ygr_flush(&s_set, &m) != 0;	/* another owed message: next turn */
				so_mutex_unlock(&s_lock);
			}
			if (!keep)
				break;
		}
		res = so_ws_poll(s_ws, s_relay_state == 1 ? RELAY_POLL_MS : POLL_MS);
		if (res == SO_WS_MESSAGE) {
			SoJson doc;
			char t[24];
			if (so_json_parse(&doc, s_ws->msg, s_ws->msg_len) < 0 || so_json_type(&doc) != SO_JSON_OBJECT)
				continue;
			so_json_get_string(&doc, "t", t, sizeof(t), "");
			if (strcmp(t, "error") == 0) {
				char text[128];
				so_json_get_string(&doc, "error", text, sizeof(text), "The room refused this player");
				if (!have_peer) {
					ws_end();
					fail(id, text);
					return;
				}
			}
			/* the room's host and roster revision (yougame_room.h read_roster), for Ranked's begin */
			{
				SoJson h;
				if (so_json_get(&doc, "host", &h) == 0)
					so_json_get_string(&doc, "host", host, sizeof(host), host);
			}
			revision = (int)so_json_get_long(&doc, "revision", revision);
			if (s_ranked && (strcmp(t, "start") == 0 || strcmp(t, "game-result") == 0 || strcmp(t, "result") == 0 ||
				strcmp(t, "refused") == 0)) {
				int final;
				so_mutex_lock(&s_lock);
				if (strcmp(t, "refused") == 0)
					so_ygr_refused(&s_set, &doc, now), final = 0;
				else
					final = so_ygr_receive(&s_set, &doc);
				so_mutex_unlock(&s_lock);
				so_log("yg: ranked: room %s%s", t, final ? " (the set's result)" : "");
			} else if (strcmp(t, "welcome") == 0 || strcmp(t, "join") == 0 || strcmp(t, "leave") == 0) {
				int n = so_yg_roster(&doc, seats, SO_YG_MAX_SEATS, strcmp(t, "welcome") == 0 ? me : NULL, sizeof(me));
				if (n >= 0)
					nseats = n;
				if (strcmp(t, "leave") == 0 && !have_peer)
					full_at = 0;
			} else if (strcmp(t, "msg") == 0 && peer.them.conn[0] && relay_frame(&doc, peer.them.conn, peer.them.slot + 1)) {
				/* (mu-relay-ok or mu.relay from the opponent) */
			} else if (!have_peer && strcmp(t, "msg") == 0) {
				char err[96];
				int r = so_yg_cand_parse(&doc, s_compat, &peer.peer, err, sizeof(err));
				if (r < 0) {
					ws_end();
					fail(id, err);
					return;
				}
				if (r == 1 && peer.them.conn[0] && strcmp(peer.peer.from, peer.them.conn) == 0) {
					have_peer = 1;
					after_peer = now;
					strlcpy(peer.match, peer.my_slot == 0 ? s_p.match : peer.peer.match, sizeof(peer.match));
					strlcpy(peer.my_name, s_name, sizeof(peer.my_name));
					peer.my_token = s_p.token;
					/* the one other seat, as the punch reads every seat */
					peer.count = 1;
					peer.others[0] = peer.them;
					peer.cands[0] = peer.peer;
					peer.doubles = 0;
					so_log("yg: the opponent's candidate is here (we are seat %d)", peer.my_slot);
					publish_peer(id, &peer);
				}
			}
		} else if (res == SO_WS_CLOSED) {
			so_tls_close(s_wstls);
			if (reopen_room(id, path, sizeof(path))) {
				/* Rooms keeps the seat: rosters come again; candidates are
				 * sent again until theirs is here */
				nseats = 0;
				full_at = 0;
				ping_at = so_time_ms();
				continue;
			}
			if (s_relay_state == 1)
				so_socket_set_relay(NULL);
			so_mutex_lock(&s_lock);
			so_ygr_room_closed(&s_set);
			so_mutex_unlock(&s_lock);
			if (!have_peer)
				fail(id, "Lost the connection to the YouGame room");
			else
				so_log("yg: the room closed during the match and did not reopen");
			return;
		}
		/* who sits where */
		for (i = 0; i < nseats; i++) {
			if (me[0] && strcmp(seats[i].conn, me) == 0)
				mine = i;
			else if (other < 0)
				other = i;
		}
		if (!have_peer && mine >= 0 && other >= 0) {
			peer.my_slot = seats[mine].slot;
			s_my_port = peer.my_slot + 1;
			peer.me = seats[mine];
			peer.them = seats[other];
			if (!full_at)
				full_at = now;
		}
		/* our candidate, each second until a few after theirs came */
		if (full_at && peer.them.conn[0] && (!have_peer || now - after_peer < 3000) && now - cand_at >= CAND_EVERY_MS) {
			if (so_yg_cand_msg(out, sizeof(out), peer.them.conn, s_compat, "",
					peer.my_slot == 0 ? s_p.match : "", s_p.lan, s_p.ext, s_p.token) > 0)
				ws_send(out);
			cand_at = now;
		}
		if (!have_peer && full_at && now - full_at > CAND_WAIT_MS) {
			ws_end();
			fail(id, "Your opponent did not answer");
			return;
		}
		/* Ranked: the set, once both seats are known; then what it owes the room */
		if (s_ranked && have_peer && !configured) {
			const char *ids[2] = { "", "" };
			for (i = 0; i < nseats; i++)
				if (seats[i].slot == 0 || seats[i].slot == 1)
					ids[seats[i].slot] = seats[i].id;
			if (ids[0][0] && ids[1][0]) {
				so_mutex_lock(&s_lock);
				so_ygr_configure(&s_set, peer.my_slot, ids[0], ids[1]);
				so_mutex_unlock(&s_lock);
				configured = 1;
				so_log("yg: ranked: a best-of-3 set, we are port %d", peer.my_slot + 1);
			}
		}
		if (s_ranked && configured) {
			SoYgrMsg m;
			int due;
			so_mutex_lock(&s_lock);
			due = so_ygr_due(&s_set, now ? now : 1, me[0] && strcmp(me, host) == 0, revision, &m);
			so_mutex_unlock(&s_lock);
			if (due) {
				ws_send(m.text);
				so_mutex_lock(&s_lock);
				so_ygr_sent(&s_set, &m);
				so_mutex_unlock(&s_lock);
			}
		}
		so_mutex_lock(&s_lock);
		if (s_report_pending) {
			strlcpy(out, s_report, sizeof(out));
			s_report_pending = 0;
		} else {
			out[0] = '\0';
		}
		so_mutex_unlock(&s_lock);
		if (out[0])
			ws_send(out);
		/* the room relay: agreed by both seats, then 16 ms flushes */
		if (s_relay_want && !agree_until) {
			char ok[128];
			so_snprintf(ok, sizeof(ok), "{\"t\":\"msg\",\"d\":{\"kind\":\"mu-relay-ok\",\"v\":1,\"compat\":\"%s\"}}", s_compat);
			ws_send(ok);
			agree_until = now + RELAY_AGREE_MS;
			so_log("yg: own UDP failed: asking the opponent for the room relay");
		}
		if (agree_until && s_relay_state == 0) {
			if (s_peer_relay_ok) {
				so_socket_set_relay(relay_send);
				s_relay_state = 1;
				so_log("yg: every seat agreed: this match uses the room relay");
			} else if ((s32)(now - agree_until) > 0) {
				s_relay_state = -1;
				so_log("yg: room relay not agreed");
			}
		}
		if (s_relay_state == 1 && now - flush_at >= RELAY_FLUSH_MS) {
			relay_flush();
			flush_at = now;
		}
		if (now - ping_at >= ROOM_PING_MS) {
			ws_ping();
			ping_at = now;
		}
	}
	if (s_relay_state == 1)
		so_socket_set_relay(NULL);
	ws_end();
}

/* ---- Doubles (so_yg_dbl.h): the home, its search, the match room --------- */

static SoTls *s_qtls;	/* the queue's socket, beside the home's */
static SoWs *s_qws;
static volatile int s_relay_agreed;	/* Doubles: a bit per other seat that said mu-relay-ok */

static void send_on(SoWs *ws, const char *text)
{
	so_ws_send_text(ws, text, (u32)strlen(text));
}

/* One ticket (the home's or the search's): its url, ticket and room. The site's answer is logged as it came
 * when it refuses, for the record (a production refusal must be compared with Melee Unlocked's request). */
static int dbl_ticket(u32 id, const char *body, char *turl, int turl_size, char *ticket, int ticket_size, char *room,
	int room_size)
{
	char u[160], code[48];
	int attempt, status = 0, n = -1;
	SoJson doc;
	url(u, sizeof(u), "/api/multiplayer/ticket");
	for (attempt = 0; attempt < 3 && !stopped(id); attempt++) {
		n = http(id, "POST", u, "application/json", body, s_access, &status);
		if (status == 200 && n > 0 && so_json_parse(&doc, s_resp, (u32)n) == 0) {
			so_json_get_string(&doc, "url", turl, turl_size, "");
			so_json_get_string(&doc, "ticket", ticket, ticket_size, "");
			so_json_get_string(&doc, "room", room, room_size, "");
			if (turl[0] && ticket[0])
				return 0;
		}
		if (status == 401 && attempt == 0 && !s_p.guest) {
			if (sign_in(id, 1) < 0)
				return -1;
			continue;
		}
		if (status == 503 && attempt < 2 && !s_quiet) {
			nap(id, 1000 * (u32)(attempt + 1));
			continue;
		}
		break;
	}
	if (stopped(id))
		return -1;
	json_text(s_resp, n, "code", code, sizeof(code));
	so_log("yg: doubles: ticket refused: %d %s: %.300s", status, code, n > 0 ? s_resp : "");
	{
		char text[128];
		json_text(s_resp, n, "error", text, sizeof(text));
		fail(id, status == 0 ? "Could not reach YouGame" : text[0] ? text : "YouGame refused the Doubles ticket");
	}
	return -1;
}

static void dbl_participant(const SoJson *doc, const char *conn, char *id_out, int size)
{
	SoJson list, item;
	int i, n;
	if (!conn[0] || so_json_get(doc, "participants", &list) < 0 || so_json_type(&list) != SO_JSON_ARRAY)
		return;
	n = so_json_count(&list);
	for (i = 0; i < n; i++) {
		char c[64];
		if (so_json_at(&list, i, &item) < 0 || so_json_type(&item) != SO_JSON_OBJECT)
			continue;
		so_json_get_string(&item, "connectionId", c, sizeof(c), "");
		if (strcmp(c, conn) == 0 && so_json_get_long(&item, "localIndex", 0) == 0)
			so_json_get_string(&item, "id", id_out, size, "");
	}
}

/* The relay's words from one of the match's other seats; 1 when the frame was one */
static int dbl_relay_frame(const SoJson *frame, const SoYgwsPeer *p)
{
	SoJson d;
	char from[64], kind[16], compat[48];
	int k;
	so_json_get_string(frame, "from", from, sizeof(from), "");
	for (k = 0; k < p->count; k++)
		if (strcmp(from, p->others[k].conn) == 0)
			break;
	if (k == p->count || so_json_get(frame, "d", &d) < 0 || so_json_type(&d) != SO_JSON_OBJECT)
		return 0;
	so_json_get_string(&d, "k", kind, sizeof(kind), "");
	if (strcmp(kind, "mu.relay") == 0) {
		if (s_relay_state == 1 && so_json_get_long(&d, "s", 0) == p->others[k].slot + 1)
			so_yg_relay_parse(frame, s_my_port, relay_in, NULL);
		return 1;
	}
	so_json_get_string(&d, "kind", kind, sizeof(kind), "");
	so_json_get_string(&d, "compat", compat, sizeof(compat), "");
	if (strcmp(kind, "mu-relay-ok") == 0 && so_json_get_long(&d, "v", 0) == 1 && strcmp(compat, s_compat) == 0) {
		s_relay_agreed |= 1 << k;
		return 1;
	}
	return 0;
}

/* The match room: every connection's picks, the host's begin, the room's start; the setup; then the
 * candidates, one to each other seat, and the room kept open for the match (pings, link report, relay). */
static void dbl_match(u32 id, const char *turl, const char *ticket, const char *room_code, const char *settings, int ch,
	int color, int team)
{
	static char path[1800], out[1024];
	static SoYgdAgree a;
	static SoYgwsPeer peer;
	char enc[1600], me_id[64] = "";
	int planned = 0, published = 0, k, have, owe = 0;	/* owe: a bit per seat whose first candidate came: ours again */
	u32 start = so_time_ms(), ping_at, sel_at = 0, begin_at = 0, cand_at = 0, planned_at = 0, all_at = 0, agree_until = 0,
	    flush_at = 0;
	so_ygd_agree_init(&a);
	memset(&peer, 0, sizeof(peer));
	so_yg_form_escape(ticket, enc, sizeof(enc));
	so_snprintf(path, sizeof(path), "/room/%s?ticket=%s", room_code, enc);
	if (ws_open_on(s_wstls, s_ws, turl, path) < 0) {
		fail(id, "Could not open the Doubles match's room");
		return;
	}
	so_log("yg: doubles: joining the match room");
	set_state(id, SO_YGWS_ROOM);
	s_relay_want = s_relay_state = s_peer_relay_ok = 0;
	s_relay_agreed = 0;
	s_rtx_head = s_rtx_tail = 0;
	ping_at = so_time_ms();
	while (!stopped(id)) {
		int res = so_ws_poll(s_ws, s_relay_state == 1 ? RELAY_POLL_MS : POLL_MS);
		u32 now = so_time_ms();
		if (res == SO_WS_MESSAGE) {
			SoJson doc;
			char t[24];
			if (so_json_parse(&doc, s_ws->msg, s_ws->msg_len) < 0 || so_json_type(&doc) != SO_JSON_OBJECT)
				continue;
			so_json_get_string(&doc, "t", t, sizeof(t), "");
			if (strcmp(t, "error") == 0 && !published) {
				char text[128];
				so_json_get_string(&doc, "error", text, sizeof(text), "The room refused this player");
				so_log("yg: doubles: the match room refused: %.200s", s_ws->msg);
				ws_end();
				fail(id, text);
				return;
			}
			if (!published && (strcmp(t, "ended") == 0 || strcmp(t, "roomClosed") == 0 || strcmp(t, "kicked") == 0)) {
				ws_end();
				fail(id, "The match ended before it started");
				return;
			}
			so_ygd_agree_observe(&a, &doc);
			if (!me_id[0])
				dbl_participant(&doc, a.me, me_id, sizeof(me_id));
			if (planned && strcmp(t, "msg") == 0 && !dbl_relay_frame(&doc, &peer)) {
				SoYgCand c;
				char err[96];
				int r = so_yg_cand_parse(&doc, s_compat, &c, err, sizeof(err));
				if (r < 0 && !published) {
					ws_end();
					fail(id, err);
					return;
				}
				for (k = 0; r == 1 && k < peer.count; k++)
					if (strcmp(c.from, peer.others[k].conn) == 0 && !peer.cands[k].token) {
						peer.cands[k] = c;
						owe |= 1 << k;	/* (yougame_link.cpp: a player not heard from before is answered at once) */
						so_log("yg: doubles: port %d's candidate is here", peer.others[k].slot + 1);
					}
			}
		} else if (res == SO_WS_CLOSED) {
			so_tls_close(s_wstls);
			if (s_relay_state == 1)
				so_socket_set_relay(NULL);
			if (!published)
				fail(id, "Lost the connection to the Doubles match's room");
			else
				so_log("yg: doubles: the room closed during the match");
			return;
		}
		/* our picks, every half second, until the match is ours (SelectionAgreement::announcement) */
		if (a.me[0] && !published && now - sel_at >= 500) {
			if (so_ygd_selection(out, sizeof(out), ch, color, team, settings) > 0)
				ws_send(out);
			so_ygd_agree_own(&a, ch, color, team, settings);
			sel_at = now;
		}
		if (!a.started && a.me[0] && strcmp(a.me, a.host) == 0 && a.revision >= 0 && now - begin_at >= 2000) {
			static SoYgdPlan ready;
			if (me_id[0] && so_ygd_agree_plan(&a, me_id, settings, 0, &ready) == 0 && so_ygd_begin(out, sizeof(out), a.revision) > 0) {
				ws_send(out);
				so_log("yg: doubles: every pick is in: begin (revision %ld)", a.revision);
			}
			begin_at = now;
		}
		if (!planned && a.started && me_id[0]) {
			if (so_ygd_agree_plan(&a, me_id, settings, 1, &peer.plan) == 0) {
				int port;
				planned = 1;
				planned_at = now;
				peer.doubles = 1;
				peer.my_slot = peer.plan.local_port;
				s_my_port = peer.my_slot + 1;
				peer.count = 0;
				for (port = 0; port < peer.plan.ports; port++) {
					SoYgSeat *o;
					if (peer.plan.port[port].cpu)
						continue;
					if (port == peer.plan.local_port) {
						strlcpy(peer.me.id, peer.plan.port[port].id, sizeof(peer.me.id));
						strlcpy(peer.me.conn, peer.plan.port[port].conn, sizeof(peer.me.conn));
						strlcpy(peer.me.name, peer.plan.port[port].name, sizeof(peer.me.name));
						peer.me.slot = port;
						continue;
					}
					o = &peer.others[peer.count++];
					strlcpy(o->id, peer.plan.port[port].id, sizeof(o->id));
					strlcpy(o->conn, peer.plan.port[port].conn, sizeof(o->conn));
					strlcpy(o->name, peer.plan.port[port].name, sizeof(o->name));
					o->slot = port;
				}
				so_log("yg: doubles: the match room froze the setup (stage %d, seed %u): we are port %d, %d other machine%s",
					peer.plan.stage, (unsigned)peer.plan.seed, peer.my_slot + 1, peer.count, peer.count == 1 ? "" : "s");
			} else if (!planned_at) {
				so_log("yg: doubles: the setup is unusable (%s)", peer.plan.why);
				planned_at = now;	/* (logged once; the agreement may still complete) */
			}
		}
		if (!planned && now - start > 90000) {
			ws_end();
			fail(id, "The match did not start. Press START to search again.");
			return;
		}
		if (planned) {
			have = 0;
			for (k = 0; k < peer.count; k++)
				have += peer.cands[k].token != 0;
			if (have == peer.count && !all_at)
				all_at = now;
			/* our addresses to every other seat each second, until a few seconds after theirs */
			if (((!all_at || now - all_at < 3000) && now - cand_at >= CAND_EVERY_MS) || owe) {
				int every = (!all_at || now - all_at < 3000) && now - cand_at >= CAND_EVERY_MS;
				for (k = 0; k < peer.count; k++)
					if ((every || (owe & (1 << k))) &&
					    so_yg_cand_msg(out, sizeof(out), peer.others[k].conn, s_compat, "", peer.my_slot == 0 ? s_p.match : "",
							s_p.lan, s_p.ext, s_p.token) > 0)
						ws_send(out);
				if (every)
					cand_at = now;
				owe = 0;
			}
			if (!published && have == peer.count) {
				published = 1;
				peer.my_token = s_p.token;
				strlcpy(peer.my_name, s_name, sizeof(peer.my_name));
				if (peer.my_slot == 0) {
					strlcpy(peer.match, s_p.match, sizeof(peer.match));
				} else {
					for (k = 0; k < peer.count; k++)
						if (peer.others[k].slot == 0)
							strlcpy(peer.match, peer.cands[k].match, sizeof(peer.match));
				}
				peer.them = peer.others[0];
				peer.peer = peer.cands[0];
				so_log("yg: doubles: every seat's candidate is here (we are port %d)", peer.my_slot + 1);
				publish_peer(id, &peer);
			}
			if (!published && now - planned_at > CAND_WAIT_MS) {
				ws_end();
				fail(id, "A Doubles player did not answer");
				return;
			}
		}
		so_mutex_lock(&s_lock);
		if (s_report_pending) {
			strlcpy(out, s_report, sizeof(out));
			s_report_pending = 0;
		} else {
			out[0] = '\0';
		}
		so_mutex_unlock(&s_lock);
		if (out[0])
			ws_send(out);
		/* the room relay: every seat agrees (mu-relay-ok), then 16 ms flushes */
		if (s_relay_want && !agree_until) {
			char ok[128];
			so_snprintf(ok, sizeof(ok), "{\"t\":\"msg\",\"d\":{\"kind\":\"mu-relay-ok\",\"v\":1,\"compat\":\"%s\"}}", s_compat);
			ws_send(ok);
			agree_until = now + RELAY_AGREE_MS;
			so_log("yg: doubles: own UDP failed: asking every seat for the room relay");
		}
		if (agree_until && s_relay_state == 0) {
			if (peer.count && s_relay_agreed == (1 << peer.count) - 1) {
				s_peer_relay_ok = 1;
				so_socket_set_relay(relay_send);
				s_relay_state = 1;
				so_log("yg: doubles: every seat agreed: this match uses the room relay");
			} else if ((s32)(now - agree_until) > 0) {
				s_relay_state = -1;
				so_log("yg: doubles: room relay not agreed");
			}
		}
		if (s_relay_state == 1 && now - flush_at >= RELAY_FLUSH_MS) {
			relay_flush();
			flush_at = now;
		}
		if (now - ping_at >= ROOM_PING_MS) {
			ws_ping();
			ping_at = now;
		}
	}
	if (s_relay_state == 1)
		so_socket_set_relay(NULL);
	ws_end();
}

/* The home: held in mode doubles, this player seated, picked and searching; the queue on a second socket;
 * "matched" names the match room. */
static void dbl_session(u32 id)
{
	static char body[3072], out[1024], qurl[sizeof(s_ticket_url)], qticket[sizeof(s_ticket)], qroom[32], mroom[32],
		mticket[sizeof(s_ticket)], path[1800];
	static SoYgdState st, s2;
	char enc[1600], me_conn[64] = "", me_id[64] = "", gen[72] = "", queued[72] = "", settings[24], qcode[48];
	SoYgdTicket tk;
	int have_state = 0, hello_seat = -1, qopen = 0, matched = 0, my_team = 0, my_seat = -1;
	long rules_rev = -1, close_rev = -1, search_rev = -1;
	u32 ping_at, qping_at = 0, pick_at = 0, search_at = 0, start = so_time_ms();
	memset(&st, 0, sizeof(st));
	tk.slug = s_p.slug;
	tk.build = s_build;
	tk.player_id = s_p.player_id;
	tk.name = s_name;
	tk.version = s_stand_in ? s_copy_version : s_p.version;
	tk.stand_in = s_stand_in;
	tk.guest = s_p.guest;
	so_ygd_settings_digest(SO_YGD_KEY, settings);
	if (so_ygd_hold_body(body, sizeof(body), &tk, s_p.home) < 0) {
		fail(id, "Could not build the YouGame Doubles ticket");
		return;
	}
	if (dbl_ticket(id, body, s_ticket_url, sizeof(s_ticket_url), s_ticket, sizeof(s_ticket), s_room, sizeof(s_room)) < 0)
		return;
	if (!s_room[0])
		strlcpy(s_room, s_p.home, sizeof(s_room));
	s_ticket_at = so_time_ms();
	so_yg_form_escape(s_ticket, enc, sizeof(enc));
	so_snprintf(path, sizeof(path), "/room/%s?ticket=%s", s_room, enc);
	if (ws_connect(id, s_ticket_url, path) < 0) {
		fail(id, "Could not open your Doubles home");
		return;
	}
	so_log("yg: doubles: in the home (%s)", s_room);
	set_state(id, SO_YGWS_QUEUED);
	ping_at = so_time_ms();
	while (!stopped(id) && !matched) {
		int res = so_ws_poll(s_ws, qopen ? 20 : POLL_MS);
		u32 now = so_time_ms();
		if (res == SO_WS_MESSAGE) {
			SoJson doc;
			SoYgdParty party;
			char t[24];
			int r;
			if (so_json_parse(&doc, s_ws->msg, s_ws->msg_len) < 0 || so_json_type(&doc) != SO_JSON_OBJECT)
				continue;
			so_json_get_string(&doc, "t", t, sizeof(t), "");
			if (strcmp(t, "error") == 0) {
				char text[128];
				so_json_get_string(&doc, "error", text, sizeof(text), "The room refused this player");
				so_log("yg: doubles: the home refused: %.200s", s_ws->msg);
				ws_end();
				fail(id, text);
				return;
			}
			if (strcmp(t, "welcome") == 0)
				so_json_get_string(&doc, "me", me_conn, sizeof(me_conn), "");
			if (!me_id[0])
				dbl_participant(&doc, me_conn, me_id, sizeof(me_id));
			r = so_ygd_state(&doc, &s2);
			if (r == 1 && s2.error[0])
				so_log("yg: doubles: the home said %s (rev %ld)", s2.error, s2.rev);
			if (r == 1 && s2.size > 0) {
				st = s2;
				have_state = 1;
			} else if (r < 0) {
				so_log("yg: doubles: unusable home frame: %.160s", s_ws->msg);
			}
			if ((strcmp(t, "lobby") == 0 || strcmp(t, "welcome") == 0) && so_ygd_party(&doc, &party) == 1) {
				strlcpy(gen, party.gen, sizeof(gen));
				if (party.gen[0])
					so_log("yg: doubles: the home is queueing (%d player%s)", party.n, party.n == 1 ? "" : "s");
			}
		} else if (res == SO_WS_CLOSED) {
			so_tls_close(s_wstls);
			fail(id, "Lost the connection to your Doubles home");
			return;
		}
		if (have_state && me_id[0]) {
			my_seat = so_ygd_my_seat(&st, me_id);
			if (my_seat >= 0) {
				const SoYgdSeat *mine = &st.seats[my_seat];
				int host = st.host == my_seat, i, filled = 0, all_picked = 1, ready_seen = 0, all_ready = 1;
				if (hello_seat != my_seat && so_ygd_hello(out, sizeof(out), settings) > 0) {
					ws_send(out);
					hello_seat = my_seat;
					so_log("yg: doubles: seat %d of the home; hello sent", my_seat);
				}
				if (host && !st.searching && !st.has_setup) {
					if (!st.doubles_rules) {
						if (rules_rev != st.rev && so_ygd_rules(out, sizeof(out), st.rev) > 0) {
							ws_send(out);
							rules_rev = st.rev;
						}
					} else if (close_rev != st.rev) {
						for (i = 2; i < st.size; i++)
							if (st.seats[i].kind == SO_YGD_OPEN) {
								if (so_ygd_close_seat(out, sizeof(out), i, st.rev) > 0)
									ws_send(out);
								close_rev = st.rev;
								break;
							}
					}
				}
				if ((!mine->picked || mine->ch != s_p.pick_ch || mine->color != s_p.pick_color) && now - pick_at >= 1500 &&
				    !st.searching) {
					if (so_ygd_pick(out, sizeof(out), my_seat, s_p.pick_ch, s_p.pick_color, my_team) > 0)
						ws_send(out);
					pick_at = now;
				}
				for (i = 0; i < st.size; i++) {
					const SoYgdSeat *x = &st.seats[i];
					if (x->kind == SO_YGD_OPEN && i >= 2)
						all_picked = 0;	/* (the host closes the seats past the pair first, one a state) */
					if (x->kind == SO_YGD_OPEN || x->kind == SO_YGD_CLOSED)
						continue;
					filled++;
					if (!x->picked)
						all_picked = 0;
					if (x->ready_shown)
						ready_seen = 1;
					if ((x->kind == SO_YGD_HUMAN || x->kind == SO_YGD_LOCAL) && !x->ready)
						all_ready = 0;
				}
				if (host && !st.searching && !st.has_setup && st.doubles_rules && mine->picked && all_picked &&
				    (!ready_seen || all_ready) && filled <= 2 && search_rev != st.rev && now - search_at >= 2000 &&
				    so_ygd_search(out, sizeof(out), st.rev) > 0) {
					ws_send(out);
					search_rev = st.rev;
					search_at = now;
					so_log("yg: doubles: the home's search (casual, rev %ld)", st.rev);
				}
			}
		}
		if (!qopen && gen[0] && strcmp(gen, queued) != 0) {
			strlcpy(queued, gen, sizeof(queued));
			if (so_ygd_search_body(body, sizeof(body), &tk, "") < 0 ||
			    dbl_ticket(id, body, qurl, sizeof(qurl), qticket, sizeof(qticket), qroom, sizeof(qroom)) < 0) {
				ws_end();
				return;
			}
			if (!s_qtls) {
				s_qtls = (SoTls *)memalign(32, sizeof(SoTls));
				s_qws = (SoWs *)malloc(sizeof(SoWs));
			}
			so_yg_form_escape(qticket, enc, sizeof(enc));
			so_snprintf(path, sizeof(path), "/match?ticket=%s", enc);
			if (!s_qtls || !s_qws || ws_open_on(s_qtls, s_qws, qurl, path) < 0) {
				so_log("yg: doubles: the search could not open");
				if (so_ygd_cancel(out, sizeof(out)) > 0)
					ws_send(out);
			} else {
				qopen = 1;
				qping_at = now;
				so_log("yg: doubles: searching (casual 2v2)");
			}
		}
		if (qopen) {
			int qres = so_ws_poll(s_qws, 0);
			if (qres == SO_WS_MESSAGE) {
				SoJson q;
				if (so_json_parse(&q, s_qws->msg, s_qws->msg_len) == 0) {
					int news = so_ygd_queue_news(&q, mroom, sizeof(mroom), mticket, sizeof(mticket), qcode, sizeof(qcode));
					if (news == 1) {
						if (!mticket[0])
							strlcpy(mticket, qticket, sizeof(mticket));
						matched = 1;
						so_log("yg: doubles: matchmaking placed the home; joining the match");
					} else if (news == -1) {
						so_log("yg: doubles: the search was refused (%s): %.200s", qcode, s_qws->msg);
						so_ws_send_close(s_qws);
						so_tls_close(s_qtls);
						qopen = 0;
						if (so_ygd_cancel(out, sizeof(out)) > 0)
							ws_send(out);
					} else if (news == 2) {
						long waiting = so_json_get_long(&q, "waiting", -1);
						set_state(id, SO_YGWS_QUEUED);
						if (waiting >= 0)
							so_log("yg: doubles: searching, %ld waiting", waiting);
					}
				}
			} else if (qres == SO_WS_CLOSED) {
				so_tls_close(s_qtls);
				qopen = 0;
				so_log("yg: doubles: the search's socket closed");
			}
			if (qopen && now - qping_at >= QUEUE_PING_MS) {
				char ping[48];
				so_snprintf(ping, sizeof(ping), "{\"t\":\"ping\",\"at\":%u}", (unsigned)now);
				send_on(s_qws, ping);
				qping_at = now;
			}
		}
		if (my_seat < 0 && now - start > 20000) {
			ws_end();
			fail(id, "Your Doubles home did not seat you");
			return;
		}
		if (now - ping_at >= ROOM_PING_MS) {
			ws_ping();
			ping_at = now;
		}
	}
	if (!matched) {
		/* stopped: the search and the home end (a cancel, a clean close) */
		if (qopen) {
			send_on(s_qws, "{\"t\":\"cancel\"}");
			so_ws_send_close(s_qws);
			so_tls_close(s_qtls);
		}
		if (so_ygd_cancel(out, sizeof(out)) > 0)
			ws_send(out);
		ws_end();
		return;
	}
	/* the match: the home is told (party-matched) and closed; the match room with the queue's ticket */
	if (so_ygd_party_matched(out, sizeof(out), queued) > 0)
		ws_send(out);
	so_ws_send_close(s_qws);
	so_tls_close(s_qtls);
	ws_end();
	{
		int ch = s_p.pick_ch, color = s_p.pick_color;
		if (my_seat >= 0 && st.seats[my_seat].picked) {
			ch = st.seats[my_seat].ch;
			color = st.seats[my_seat].color;
			my_team = st.seats[my_seat].team;
		}
		http_drop();
		dbl_match(id, qurl, mticket, mroom, settings, ch, color, my_team);
	}
}

/* ---- Friends rooms (so_ygf_*): the room a friend's code names, as Melee Unlocked's Friends row ---------
 * slippi_online.cpp join_friends_typed and typed_join_tick: a typed code is that player's own room. Two friends who
 * type each other's code are each alone in the other's room; the higher code stays there, the lower one goes to its
 * own room after 8 s, waits 12 s, then tries the friend's again. */
#define FRD_ALONE_MS 8000
#define FRD_OWN_MS 12000
#define FRD_LOOK_MS 45000
#define FRD_RULES_MS 3000
enum { FRD_OVER = 0, FRD_OTHER, FRD_AGAIN };

static volatile int s_friends_end;	/* the match's end from the game thread: 0 none, 1 void, 2 + the winner's port */

static volatile int s_friends_over;	/* the last match ended by itself: kept until the next one is made (the room may be open again before the other game hangs up) */
static volatile int s_friends_go;	/* the player locked in for the next match in the room (so_ygws_friends_go) */
static char s_wants_pass[24];	/* the friend whose room asked for a password, for the next search */

void so_ygws_friends_end(int winner)
{
	s_friends_over = 1;
	s_friends_end = winner == 0 || winner == 1 ? 2 + winner : 1;
}

int so_ygws_friends_ended(void)
{
	return s_friends_over;
}

void so_ygws_friends_go(const SoYgwsParams *params)
{
	so_mutex_lock(&s_lock);
	strlcpy(s_p.ext, params->ext, sizeof(s_p.ext));
	strlcpy(s_p.lan, params->lan, sizeof(s_p.lan));
	strlcpy(s_p.match, params->match, sizeof(s_p.match));
	s_p.token = params->token;
	s_p.pick_ch = params->pick_ch;
	s_p.pick_color = params->pick_color;
	so_mutex_unlock(&s_lock);
	s_friends_go = 1;
}

int so_ygws_wants_password(char *code, int size)
{
	strlcpy(code, s_wants_pass, size);
	return code[0] != '\0';
}

enum { FRD_LOCKED = 9 };

/* the password in this search's spelling: the Wii's code entry has capitals only, so also in small letters and with a
 * capital first. 0 when there is no such spelling */
static int frd_pass(int form, char out[12])
{
	int i;
	strlcpy(out, s_p.pass, 12);
	for (i = form == 2 ? 1 : 0; form && out[i]; i++)
		if (out[i] >= 'A' && out[i] <= 'Z')
			out[i] += 32;
	return out[0] != '\0' && form < 3 && (!form || strcmp(out, s_p.pass) != 0);
}

/* One of a player's room codes: its ticket, then its socket. 0 open, 1 refused (the next code), FRD_LOCKED, -1 the session failed */
static int frd_open(u32 id, const SoYgdTicket *tk, const char *code, const char *pass)
{
	static char body[3072], path[1800];
	char enc[1600];
	if (so_ygf_ticket_body(body, sizeof(body), tk, code) < 0) {
		fail(id, "Could not build the YouGame room ticket");
		return -1;
	}
	if (dbl_ticket(id, body, s_ticket_url, sizeof(s_ticket_url), s_ticket, sizeof(s_ticket), s_room, sizeof(s_room)) < 0)
		return -1;
	if (!s_room[0])
		strlcpy(s_room, code, sizeof(s_room));
	s_ticket_at = so_time_ms();
	so_yg_form_escape(s_ticket, enc, sizeof(enc));
	so_snprintf(path, sizeof(path), "/room/%s?ticket=%s", s_room, enc);
	if (pass[0]) {
		so_yg_form_escape(pass, enc, sizeof(enc));
		strlcpy(path + strlen(path), "&pass=", sizeof(path) - strlen(path));
		strlcpy(path + strlen(path), enc, sizeof(path) - strlen(path));
	}
	s_ws->refused[0] = '\0';
	if (ws_connect(id, s_ticket_url, path) == 0)
		return 0;
	return strcmp(s_ws->refused, "locked") == 0 ? FRD_LOCKED : 1;
}

static int frd_stopped(void *id)
{
	return stopped(*(u32 *)id);
}

/* Where the friend's launcher says their public or password room is (the players' shared world): 1 with its code. Only
 * read, never written; without an answer the friend's own room is tried. */
static int frd_find(u32 id, const SoYgdTicket *tk, const char *home, char room[13], int *locked)
{
	static SoYgfWorld world;
	static char body[1024], path[1800], turl[sizeof(s_ticket_url)], ticket[sizeof(s_ticket)];
	char enc[1600], none[32];
	int status = 0, n;
	SoJson doc;
	*locked = 0;
	if (so_ygf_world_body(body, sizeof(body), tk) < 0)
		return 0;
	url(path, 160, "/api/multiplayer/ticket");
	n = http(id, "POST", path, "application/json", body, s_access, &status);
	if (status != 200 || n <= 0 || so_json_parse(&doc, s_resp, (u32)n) < 0) {
		so_log("yg: room: the players' world gave no ticket (%d)", status);
		return 0;
	}
	so_json_get_string(&doc, "url", turl, sizeof(turl), "");
	so_json_get_string(&doc, "ticket", ticket, sizeof(ticket), "");
	(void)none;
	if (!turl[0] || !ticket[0])
		return 0;
	so_yg_form_escape(ticket, enc, sizeof(enc));
	so_snprintf(path, sizeof(path), "/world/player-mains?ticket=%s", enc);
	if (ws_connect(id, turl, path) < 0)
		return 0;
	so_ygf_world_init(&world, s_p.direct, home);
	n = so_ws_stream(s_ws, "\"welcome\"", so_ygf_world_feed, &world, frd_stopped, &id, 8000);
	ws_end();
	if (!so_ygf_world_room(&world, room, locked)) {
		so_log("yg: room: the friend shares no room of another code%s", n ? "" : " (the list did not come whole)");
		return 0;
	}
	so_log("yg: room: the friend has a %s room (%s)", *locked ? "password" : "public", room);
	return 1;
}

static void frd_leave(void)
{
	char out[96];
	if (so_ygf_leave(out, sizeof(out)) > 0)
		ws_send(out);
	ws_send("{\"t\":\"leave\"}");
	ws_end();
}

/* In the open room until its match is over (FRD_OVER), nobody came within alone_ms (FRD_OTHER; 0: stays), or its socket
 * dropped before a match (FRD_AGAIN) */
static int frd_room(u32 id, u32 alone_ms, const char *settings)
{
	static char out[5120];
	static SoYgdAgree a;
	static SoYgdState st, s2;
	static SoYgwsPeer peer;
	static SoYgCand cand[SO_YGWS_PEERS + 1];	/* by connection: Melee Unlocked sends its own as soon as it sits down */
	SoYgfRules rules;
	char me_id[64] = "", acks[SO_YGWS_PEERS + 1][64], shown[64] = "";
	int ncand = 0, nacks = 0, have_state = 0, hello_seat = -1, planned = 0, published = 0, finished = 0, k, owe = 0;
	int waiting = 0, games = 0;	/* waiting: between two matches, this player not locked in again yet */
	long fix_rev = -1, start_rev = -1;
	u32 start = so_time_ms(), ping_at = start, pick_at = 0, rules_at = 0, cand_at = 0, planned_at = 0, all_at = 0, agree_until = 0,
	    flush_at = 0, alone_at = start, crowd_at = start, start_at = 0;
	so_ygd_agree_init(&a);
	memset(&st, 0, sizeof(st));
	memset(&peer, 0, sizeof(peer));
	memset(&rules, 0, sizeof(rules));
	s_relay_want = s_relay_state = s_peer_relay_ok = 0;
	s_relay_agreed = 0;
	s_rtx_head = s_rtx_tail = 0;
	s_friends_end = s_friends_go = s_friends_over = 0;
	while (!stopped(id)) {
		int res = so_ws_poll(s_ws, s_relay_state == 1 ? RELAY_POLL_MS : POLL_MS);
		u32 now = so_time_ms();
		if (res == SO_WS_MESSAGE) {
			SoJson doc;
			char t[24], op[12];
			int r;
			if (so_json_parse(&doc, s_ws->msg, s_ws->msg_len) < 0 || so_json_type(&doc) != SO_JSON_OBJECT)
				continue;
			so_json_get_string(&doc, "t", t, sizeof(t), "");
			if (!published && (strcmp(t, "error") == 0 || strcmp(t, "kicked") == 0 || strcmp(t, "roomClosed") == 0)) {
				char text[128];
				so_json_get_string(&doc, "error", text, sizeof(text), strcmp(t, "kicked") == 0 ? "The host removed you from the room" :
					"Your friend's room closed");
				so_log("yg: room: refused: %.200s", s_ws->msg);
				ws_end();
				fail(id, text);
				return FRD_OVER;
			}
			so_ygd_agree_observe(&a, &doc);
			if (!me_id[0])
				dbl_participant(&doc, a.me, me_id, sizeof(me_id));
			r = so_ygd_state(&doc, &s2);
			if (r == 1 && s2.error[0]) {
				so_log("yg: room: the room said %s (rev %ld)", s2.error, s2.rev);
				start_rev = fix_rev = -1;
			}
			if (r == 1 && s2.size > 0) {
				st = s2;
				have_state = 1;
			}
			if (have_state && st.host >= 0 && st.host < st.size && !planned &&
			    so_ygf_take_rules_x(&doc, a.host, st.seats[st.host].id, &rules)) {
				const char *no = so_ygf_rules_refused(&rules);
				if (no) {
					so_log("yg: room: rules this Wii can't play (set %d, flags %02x)", rules.x[9] >> 6, rules.x[10]);
					frd_leave();
					fail(id, no);
					return FRD_OVER;
				}
				if (so_ygf_rules_ack(out, sizeof(out), &rules, me_id) > 0)
					ws_send(out);
			}
			if (rules.have) {
				char from[64], who_id[64];
				if (so_ygf_take_ack(&doc, rules.rev, from, sizeof(from), who_id, sizeof(who_id)) && strcmp(from, a.me) != 0) {
					for (k = 0; k < nacks && strcmp(acks[k], who_id) != 0; k++)
						;
					if (k == nacks && nacks < SO_YGWS_PEERS + 1)
						strlcpy(acks[nacks++], who_id, sizeof(acks[0]));
				}
			}
			so_json_get_string(&doc, "op", op, sizeof(op), "");
			if (!planned && strcmp(t, "yg.mu.lobby") == 0 && strcmp(op, "setup") == 0 && me_id[0]) {
				if (!rules.have || so_ygf_setup(&doc, &a, me_id, settings, &rules, &peer.plan) < 0 || peer.plan.ports != 2) {
					so_log("yg: room: the match can't be played here (%s): %.600s", rules.have ? peer.plan.why : "no item settings",
						s_ws->msg);
					frd_leave();
					fail(id, "The room started a match the Wii can't play. It plays Friends rooms with two players.");
					return FRD_OVER;
				}
				planned = 1;
				planned_at = now;
				peer.doubles = 1;	/* (the setup names the match, as in Doubles) */
				peer.my_slot = peer.plan.local_port;
				s_my_port = peer.my_slot + 1;
				peer.count = 0;
				for (k = 0; k < peer.plan.humans; k++) {
					SoYgSeat *o = k == peer.my_slot ? &peer.me : &peer.others[peer.count++];
					strlcpy(o->id, peer.plan.port[k].id, sizeof(o->id));
					strlcpy(o->conn, peer.plan.port[k].conn, sizeof(o->conn));
					strlcpy(o->name, peer.plan.port[k].name, sizeof(o->name));
					o->slot = k;
				}
				so_log("yg: room: the host started the match (stage %d, seed %u): we are port %d of %d", peer.plan.stage,
					(unsigned)peer.plan.seed, peer.my_slot + 1, peer.plan.ports);
				set_state(id, SO_YGWS_ROOM);
			}
			if (strcmp(t, "msg") == 0 && !(planned && dbl_relay_frame(&doc, &peer))) {
				SoYgCand c;
				char err[96];
				r = so_yg_cand_parse(&doc, s_compat, &c, err, sizeof(err));
				if (r < 0 && !published) {
					frd_leave();
					fail(id, err);
					return FRD_OVER;
				}
				if (r == 1) {
					for (k = 0; k < ncand && strcmp(cand[k].from, c.from) != 0; k++)
						;
					if (k == ncand)
						ncand = k < SO_YGWS_PEERS + 1 ? ncand + 1 : ncand;
					if (k < SO_YGWS_PEERS + 1)
						cand[k] = c;
				}
			}
		} else if (res == SO_WS_CLOSED) {
			so_tls_close(s_wstls);
			if (s_relay_state == 1)
				so_socket_set_relay(NULL);
			if (!published && !games)
				return s_ws->close_code == 4003 ? FRD_LOCKED : FRD_AGAIN;
			if (!published || finished)
				fail(id, "The connection to your friend's room was lost");
			so_log("yg: room: closed %s", published && !finished ? "during the match" : "between matches");
			return FRD_OVER;
		}
		/* the match is over and the room open again: the same room's next one, once this player locks in */
		if (published && finished && have_state && !st.has_setup) {
			games++;
			waiting = 1;
			planned = published = finished = owe = 0;
			ncand = 0;
			planned_at = all_at = cand_at = agree_until = 0;
			memset(&peer, 0, sizeof(peer));
			if (s_relay_state == 1)
				so_socket_set_relay(NULL);
			s_relay_want = s_relay_state = s_peer_relay_ok = 0;
			s_relay_agreed = 0;
			s_friends_end = 0;
			start_rev = fix_rev = -1;
			start_at = pick_at = 0;
			start = alone_at = crowd_at = now;
			k = me_id[0] ? so_ygd_my_seat(&st, me_id) : -1;
			if (k >= 0 && so_ygf_unpick(out, sizeof(out), k) > 0)
				ws_send(out);
			set_state(id, SO_YGWS_ROOM);
			so_log("yg: room: match %d is over; still in the room", games);
		}
		if (waiting && s_friends_go) {
			waiting = s_friends_go = 0;
			pick_at = 0;
			so_log("yg: room: locked in for the next match");
		}
		if (have_state && me_id[0] && !planned) {
			int mine = so_ygd_my_seat(&st, me_id), i, others = 0, cpus = 0, before = 0, ready = 1, open_cpu = -1;
			for (i = 0; i < st.size; i++) {
				const SoYgdSeat *x = &st.seats[i];
				if (x->kind == SO_YGD_CPU && open_cpu < 0)
					open_cpu = i;
				cpus += x->kind == SO_YGD_CPU && st.host != mine;	/* (our own room's old CPUs are opened below) */
				if (x->kind != SO_YGD_HUMAN)
					continue;
				if (!x->picked || (x->ready_shown && !x->ready))
					ready = 0;
				if (i != mine) {
					others++;
					before += i < mine;
					for (k = 0; k < nacks && strcmp(acks[k], x->id) != 0; k++)
						;
					if (k == nacks)
						ready = 0;
				}
			}
			if (others + cpus <= 1)
				crowd_at = now;
			if (others + cpus > 1 && (before > 1 || now - crowd_at > 5000)) {
				/* (1.2.87) the Friends row's match is the game's own two-player one: whoever came third leaves at once,
				 * the others when the room stays crowded, before it starts a match with more */
				frd_leave();
				fail(id, "The Wii plays Friends rooms with two players. This room has more.");
				return FRD_OVER;
			}
			if (others)
				alone_at = now;
			else if (games && now - alone_at > 5000) {
				frd_leave();
				fail(id, "Your friend left the room");
				return FRD_OVER;
			} else if (!games && alone_ms && now - alone_at > alone_ms && !st.has_setup) {
				frd_leave();
				return FRD_OTHER;
			}
			if (mine < 0 && now - start > 20000) {
				frd_leave();
				fail(id, "Your friend's room is full");
				return FRD_OVER;
			}
			if (mine >= 0) {
				const SoYgdSeat *s = &st.seats[mine];
				if (hello_seat != mine && so_ygd_hello(out, sizeof(out), settings) > 0) {
					ws_send(out);
					hello_seat = mine;
					so_log("yg: room: seat %d; hello sent", mine + 1);
				}
				if (!waiting && !st.has_setup && (!s->picked || s->ch != s_p.pick_ch || s->color != s_p.pick_color) && now - pick_at >= 1500) {
					if (so_ygd_pick(out, sizeof(out), mine, s_p.pick_ch, s_p.pick_color, s->picked ? s->team : 0) > 0)
						ws_send(out);
					pick_at = now;
				}
				if (st.host == mine && !st.has_setup) {
					/* this Wii has the room: its rules, its item settings, then the start once everyone picked */
					if (strcmp(shown, a.me) != 0) {
						strlcpy(shown, a.me, sizeof(shown));
						so_ygf_rules_default(&rules);
						nacks = 0;
						so_log("yg: room: this Wii is the host");
					}
					if (rules_at == 0 || now - rules_at >= FRD_RULES_MS) {
						if (so_ygf_rules_x(out, sizeof(out), &rules, me_id) > 0)
							ws_send(out);
						rules_at = now ? now : 1;
					}
					if (fix_rev != st.rev && (!st.friends_rules || strcmp(st.mode, "ffa") != 0)) {
						if (so_ygf_rules(out, sizeof(out), st.rev) > 0)
							ws_send(out);
						fix_rev = st.rev;
					} else if (fix_rev != st.rev && open_cpu >= 0) {
						if (so_ygf_open_seat(out, sizeof(out), open_cpu, st.rev) > 0)
							ws_send(out);
						fix_rev = st.rev;
					} else if (others == 1 && ready && open_cpu < 0 && st.friends_rules && strcmp(st.mode, "ffa") == 0 &&
						   !waiting && (start_rev != st.rev || now - start_at >= 3000)) {
						if (so_ygf_start(out, sizeof(out), st.rev) > 0)
							ws_send(out);
						start_rev = st.rev;
						start_at = now;
						so_log("yg: room: everyone picked: start (rev %ld)", st.rev);
					}
				} else if (st.host != mine && shown[0]) {
					shown[0] = '\0';	/* the host moved: their settings count now */
					memset(&rules, 0, sizeof(rules));
				}
			}
		}
		if (planned && !published) {
			int have = 0;
			for (k = 0; k < peer.count; k++) {
				int j;
				for (j = 0; j < ncand && !peer.cands[k].token; j++)
					if (strcmp(cand[j].from, peer.others[k].conn) == 0) {
						peer.cands[k] = cand[j];
						owe |= 1 << k;
					}
				have += peer.cands[k].token != 0;
			}
			if (have == peer.count && !all_at)
				all_at = now ? now : 1;
		}
		if (planned && (owe || ((!all_at || now - all_at < 3000) && now - cand_at >= CAND_EVERY_MS))) {
			int every = (!all_at || now - all_at < 3000) && now - cand_at >= CAND_EVERY_MS;
			for (k = 0; k < peer.count; k++)
				if ((every || (owe & (1 << k))) &&
				    so_yg_cand_msg(out, sizeof(out), peer.others[k].conn, s_compat, "", peer.my_slot == 0 ? s_p.match : "", s_p.lan,
						s_p.ext, s_p.token) > 0)
					ws_send(out);
			if (every)
				cand_at = now;
			owe = 0;
		}
		if (planned && !published && all_at) {
			published = 1;
			s_friends_over = 0;
			peer.my_token = s_p.token;
			strlcpy(peer.my_name, s_name, sizeof(peer.my_name));
			strlcpy(peer.match, s_p.match, sizeof(peer.match));
			for (k = 0; k < peer.count; k++)
				if (peer.others[k].slot == 0)
					strlcpy(peer.match, peer.cands[k].match, sizeof(peer.match));
			peer.them = peer.others[0];
			peer.peer = peer.cands[0];
			so_log("yg: room: every player's address is here (we are port %d)", peer.my_slot + 1);
			publish_peer(id, &peer);
		}
		if (planned && !published && now - planned_at > CAND_WAIT_MS) {
			frd_leave();
			fail(id, "Your friend's game did not answer");
			return FRD_OVER;
		}
		if (published && s_friends_end && !finished) {
			finished = 1;
			if (so_ygf_finish(out, sizeof(out), &peer.plan, s_friends_end - 2) > 0) {
				ws_send(out);
				so_log("yg: room: the match's result sent (%s)", s_friends_end >= 2 ? "a winner" : "void");
			}
		}
		so_mutex_lock(&s_lock);
		if (s_report_pending) {
			strlcpy(out, s_report, sizeof(out));
			s_report_pending = 0;
		} else {
			out[0] = '\0';
		}
		so_mutex_unlock(&s_lock);
		if (out[0])
			ws_send(out);
		if (s_relay_want && !agree_until) {
			char ok[128];
			so_snprintf(ok, sizeof(ok), "{\"t\":\"msg\",\"d\":{\"kind\":\"mu-relay-ok\",\"v\":1,\"compat\":\"%s\"}}", s_compat);
			ws_send(ok);
			agree_until = now + RELAY_AGREE_MS;
			so_log("yg: room: own UDP failed: asking for the room relay");
		}
		if (agree_until && s_relay_state == 0) {
			if (peer.count && s_relay_agreed == (1 << peer.count) - 1) {
				s_peer_relay_ok = 1;
				so_socket_set_relay(relay_send);
				s_relay_state = 1;
				so_log("yg: room: this match uses the room relay");
			} else if ((s32)(now - agree_until) > 0) {
				s_relay_state = -1;
			}
		}
		if (s_relay_state == 1 && now - flush_at >= RELAY_FLUSH_MS) {
			relay_flush();
			flush_at = now;
		}
		if (now - ping_at >= ROOM_PING_MS) {
			ws_ping();
			ping_at = now;
		}
	}
	if (s_relay_state == 1)
		so_socket_set_relay(NULL);
	/* the result may still be owed: the game stopped the search the moment its match ended */
	if (published && s_friends_end && !finished && so_ygf_finish(out, sizeof(out), &peer.plan, s_friends_end - 2) > 0)
		ws_send(out);
	frd_leave();
	return FRD_OVER;
}

static void frd_session(u32 id)
{
	static char theirs[SO_YGF_ROOMS][13], ours[SO_YGF_ROOMS][13];
	const char *version = s_stand_in ? s_copy_version : s_p.version;
	char settings[24];
	SoYgdTicket tk;
	int own = 0, lower = 0, res, i, drops = 0, shared = 0, locked = 0, form = 0;
	char room[13] = "", pass[12];
	memset(&tk, 0, sizeof(tk));
	tk.slug = s_p.slug;
	tk.build = s_build;
	tk.player_id = s_p.player_id;
	tk.name = s_name;
	tk.version = version;
	tk.stand_in = s_stand_in;
	tk.guest = s_p.guest;
	so_ygd_settings_digest(SO_YGD_KEY, settings);
	if (!so_ygf_rooms(theirs, s_p.direct, version)) {
		fail(id, "Type your friend's YouGame code, like ABCD#123");
		return;
	}
	if (!s_code[0] && !s_p.guest)
		who(id);	/* (a sign-in saved before the code was) */
	if (s_code[0] && so_ygf_rooms(ours, s_code, version)) {
		if (strcmp(ours[0], theirs[0]) == 0) {
			fail(id, "That is your own code. Type your friend's.");
			return;
		}
		lower = strcmp(s_code, s_p.direct) < 0;
	}
	set_state(id, SO_YGWS_QUEUED);
	s_wants_pass[0] = '\0';
	while (!stopped(id)) {
		char (*list)[13] = own ? ours : theirs;
		res = 1;
		pass[0] = '\0';
		if (!own && !shared) {
			shared = frd_find(id, &tk, theirs[0], room, &locked);
			form = 0;
			if (stopped(id))
				return;
		}
		if (!own && shared) {
			if (locked)
				frd_pass(form, pass);
			res = frd_open(id, &tk, room, pass);
			if (res == 1)
				shared = 0;	/* that room is gone: their own one */
		}
		for (i = 0; i < SO_YGF_ROOMS && res == 1 && !stopped(id); i++) {
			res = frd_open(id, &tk, list[i], "");
			if (res == FRD_LOCKED)
				res = 1;	/* an old password on that code: the next one, as Melee Unlocked does */
		}
		if (res < 0 || stopped(id)) {
			if (res == 0)
				frd_leave();
			return;
		}
		if (res == 1) {
			if (own) {	/* our own can't be held: wait in the friend's */
				own = 0;
				lower = 0;
				continue;
			}
			fail(id, "Your friend's room refused the Wii. It may be full or have a password.");
			return;
		}
		if (res == 0) {
			so_log("yg: room: in %s room (%s)", own ? "our own" : "the friend's", s_room);
			res = frd_room(id, own ? FRD_OWN_MS : shared ? 0 : lower ? FRD_ALONE_MS : FRD_LOOK_MS, settings);
		}
		if (res == FRD_LOCKED && !own) {
			/* the next spelling of the password, or ask for one */
			char next[12];
			shared = locked = 1;
			strlcpy(room, s_room, sizeof(room));
			if (s_p.pass[0] && ((!form && !pass[0]) || frd_pass(++form, next) || frd_pass(++form, next)))
				continue;
			strlcpy(s_wants_pass, s_p.direct, sizeof(s_wants_pass));
			fail(id, s_p.pass[0] ? "That password didn't work. Search again to type it once more."
					     : "This room has a password. Search again and type the password instead of the code.");
			return;
		}
		if (res == FRD_OVER)
			return;
		if (res == FRD_OTHER)
			own = lower && !own;	/* (the higher code stays in the friend's: it only looks for a public room again) */
		else if (++drops > 20) {
			fail(id, "Lost the connection to your friend's room");
			return;
		} else
			nap(id, 1000);
	}
}

static void run_session(u32 id)
{
	set_state(id, SO_YGWS_CONNECTING);
	s_build[0] = '\0';
	s_room[0] = '\0';
	so_log("yg: session starts (%s)", s_p.signin_only ? "sign-in" : "search");
	/* The launcher's sign-in is a fresh one: no saved sign-in to read (Seimy 12-11: on a real Wii the
	 * sign-in stopped without a line; this thread reading the SD card is the one step that may never
	 * return there, files being the kernel main thread's) */
	if (!s_p.signin_only)
		load_session();
	if (s_p.guest && !s_p.signin_only) {
		/* tests (yougame_guest=1): an anonymous ticket, as casual and private rooms allow */
		s_access[0] = '\0';
		if (!s_name[0])
			strlcpy(s_name, "Wii", sizeof(s_name));
	} else {
		if (sign_in(id, 0) < 0 || stopped(id))
			return;
		if (!s_name[0] || s_p.signin_only)
			who(id);
	}
	if (s_p.signin_only) {
		if (!stopped(id))
			set_state(id, SO_YGWS_SIGNED_IN);
		return;
	}
	if (find_build(id) < 0 || stopped(id))
		return;
	if (s_p.doubles) {
		dbl_session(id);
		return;
	}
	if (s_p.friends) {
		frd_session(id);
		return;
	}
	if (get_ticket(id, s_p.room, s_p.direct) < 0 || stopped(id))
		return;
	if (!s_room[0]) {
		char code[32];
		int path = so_yg_ticket_path(s_ticket, code, sizeof(code));
		if (path == 1)
			strlcpy(s_room, code, sizeof(s_room));
		else if (queue(id) < 0)
			return;
	}
	http_drop();
	if (!stopped(id))
		room(id);
}

static u32 SessionThread(void *unused)
{
	u32 done = 0;
	(void)unused;
	for (;;) {
		u32 id = s_session;
		if (id == done || s_cancelled == id) {
			so_event_wait(&s_wake, 500000);
			continue;
		}
		done = id;
		run_session(id);
		http_drop();
		so_mutex_lock(&s_lock);
		/* (a finished sign-in stays SIGNED_IN for the launcher to see: set to IDLE
		 * here at once, the launcher's frame never saw it and its sign-in waited a
		 * minute on "Connecting", Seimy and a tester 12-11) */
		if (s_session == id && s_state != SO_YGWS_FAILED && s_state != SO_YGWS_PEER && s_state != SO_YGWS_SIGNED_IN)
			s_state = SO_YGWS_IDLE;
		so_mutex_unlock(&s_lock);
	}
	return 0;
}

int so_ygws_start(const SoYgwsParams *params)
{
	if (!s_started) {
		s_http = (SoTls *)memalign(32, sizeof(SoTls));
		s_wstls = (SoTls *)memalign(32, sizeof(SoTls));
		s_ws = (SoWs *)malloc(sizeof(SoWs));
		s_resp = (char *)malloc(RESP_MAX);
		s_rtx = (RelaySlot *)malloc(sizeof(RelaySlot) * RELAY_SLOTS);
		if (!s_http || !s_wstls || !s_ws || !s_resp || !s_rtx || so_mutex_init(&s_lock) < 0 || so_event_init(&s_wake) < 0)
			return -1;
		if (so_thread_start(SessionThread, NULL, NULL, 64 * 1024, 0) < 0)
			return -2;
		s_started = 1;
	}
	if (!params->token)
		return -3;
	so_mutex_lock(&s_lock);
	s_p = *params;
	s_ranked = params->ranked;
	strlcpy(s_compat, params->compat[0] ? params->compat : params->ranked ? SO_YG_COMPAT_RANKED : SO_YG_COMPAT, sizeof(s_compat));
	so_ygr_init(&s_set);
	s_error[0] = '\0';
	s_signin[0] = '\0';
	s_signin_link[0] = '\0';
	s_peer_ready = 0;
	s_report_pending = 0;
	s_state = SO_YGWS_CONNECTING;
	s_session++;
	so_mutex_unlock(&s_lock);
	so_event_signal(&s_wake);
	return 0;
}

void so_ygws_cancel(void)
{
	if (!s_started)
		return;
	so_mutex_lock(&s_lock);
	s_cancelled = s_session;
	s_state = SO_YGWS_IDLE;
	so_mutex_unlock(&s_lock);
	so_event_signal(&s_wake);
}

SoYgwsState so_ygws_state(void)
{
	return s_state;
}

int so_ygws_take_peer(SoYgwsPeer *out)
{
	int ok;
	so_mutex_lock(&s_lock);
	ok = s_peer_ready;
	if (ok)
		*out = s_peer;
	s_peer_ready = 0;
	so_mutex_unlock(&s_lock);
	return ok ? 0 : -1;
}

void so_ygws_error(char *out, int size)
{
	so_mutex_lock(&s_lock);
	strlcpy(out, s_error[0] ? s_error : "YouGame search was cancelled", size);
	so_mutex_unlock(&s_lock);
}

void so_ygws_signin_text(char *out, int size)
{
	so_mutex_lock(&s_lock);
	strlcpy(out, s_signin, size);
	so_mutex_unlock(&s_lock);
}

void so_ygws_signin_link(char *out, int size)
{
	so_mutex_lock(&s_lock);
	strlcpy(out, s_signin_link, size);
	so_mutex_unlock(&s_lock);
}

void so_ygws_report(int ok, const char *via, u32 ms)
{
	char text[128];
	if (!s_started || so_yg_link_report(text, sizeof(text), ok, via, ms) < 0)
		return;
	so_mutex_lock(&s_lock);
	strlcpy(s_report, text, sizeof(s_report));
	s_report_pending = 1;
	so_mutex_unlock(&s_lock);
}

/* ---- Ranked, from the game thread ---------------------------------------- */

void so_ygws_ranked_game_start(const char *key)
{
	if (!s_started)
		return;
	so_mutex_lock(&s_lock);
	if (s_ranked)
		so_ygr_start_game(&s_set, key);
	so_mutex_unlock(&s_lock);
}

void so_ygws_ranked_game_end(const SoYgrGame *g)
{
	if (!s_started)
		return;
	so_mutex_lock(&s_lock);
	if (s_ranked)
		so_ygr_report_game(&s_set, g);
	so_mutex_unlock(&s_lock);
	so_log("yg: ranked game: %s%s", g->winner >= 0 ? (g->winner == 0 ? "port 1 won" : "port 2 won") : "no winner",
		g->forfeit ? "; a No Contest: the set goes to the other player" : "");
}

void so_ygws_ranked_quit(void)
{
	if (!s_started)
		return;
	so_mutex_lock(&s_lock);
	if (s_ranked)
		so_ygr_quit(&s_set);
	so_mutex_unlock(&s_lock);
}

void so_ygws_ranked_game_setup(void)
{
	if (!s_started)
		return;
	so_mutex_lock(&s_lock);
	if (s_ranked)
		so_ygr_set_game_setup(&s_set);
	so_mutex_unlock(&s_lock);
}

void so_ygws_ranked_complete(int end_mode)
{
	if (!s_started)
		return;
	so_mutex_lock(&s_lock);
	if (s_ranked)
		so_ygr_complete(&s_set, end_mode);
	so_mutex_unlock(&s_lock);
	so_log("yg: ranked: the game's set ended (C2, mode %d)", end_mode);
}

void so_ygws_ranked_lost(void)
{
	if (!s_started)
		return;
	so_mutex_lock(&s_lock);
	if (s_ranked)
		so_ygr_lost(&s_set, so_time_ms());
	so_mutex_unlock(&s_lock);
}

int so_ygws_ranked_status(char *score, int size, int *over)
{
	int on;
	if (!s_started)
		return 0;
	so_mutex_lock(&s_lock);
	on = s_ranked;
	if (on) {
		if (score)
			so_ygr_score_text(&s_set, score, size);
		if (over)
			*over = so_ygr_over(&s_set);
	}
	so_mutex_unlock(&s_lock);
	return on;
}

int so_ygws_saved_account(char *name, int size)
{
	static char text[1536];
	/* (the token whole: a real one is hundreds of characters, and a buffer too
	 * small for it read as no sign-in, Seimy and a tester 12-11) */
	static char refresh[sizeof(s_refresh)];
	SoJson doc;
	int n = so_read_file(SO_YG_SESSION_PATH, text, sizeof(text) - 1), ok = 0;
	if (size > 0)
		name[0] = '\0';
	if (n <= 0)
		return 0;
	text[n] = '\0';
	if (so_json_parse(&doc, text, (u32)n) == 0 && so_json_type(&doc) == SO_JSON_OBJECT) {
		so_json_get_string(&doc, "refresh", refresh, sizeof(refresh), "");
		ok = refresh[0] != '\0';
		if (ok && size > 0)
			so_json_get_string(&doc, "name", name, size, "");
	}
	memset(text, 0, sizeof(text));
	memset(refresh, 0, sizeof(refresh));
	return ok;
}

int so_ygws_saved_code(char *code, int size)
{
	static char text[1536];
	SoJson doc;
	int n = so_read_file(SO_YG_SESSION_PATH, text, sizeof(text) - 1);
	if (size > 0)
		code[0] = '\0';
	if (n <= 0)
		return 0;
	text[n] = '\0';
	if (so_json_parse(&doc, text, (u32)n) == 0 && so_json_type(&doc) == SO_JSON_OBJECT)
		so_json_get_string(&doc, "code", code, size, "");
	memset(text, 0, sizeof(text));
	return size > 0 && code[0] != '\0';
}

void so_ygws_forget_account(void)
{
	static const char none[] = "{}";
	if (so_write_file(SO_YG_SESSION_PATH, none, sizeof(none) - 1) < 0)
		so_log("yg: could not forget the sign-in");
	s_refresh[0] = s_access[0] = s_name[0] = s_code[0] = '\0';
}

void so_ygws_relay_agree(void)
{
	s_relay_want = 1;
}

int so_ygws_relay_state(void)
{
	return s_relay_state;
}

void so_ygws_relay_off(void)
{
	so_socket_set_relay(NULL);
}
