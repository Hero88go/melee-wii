/* slippi_online/so_logsend.c
 * The online log, sent when going online fails (see so_logsend.h).
 */
#include "so_logsend.h"
#include "so_socket.h"
#include "so_tcp.h"
#include "so_tls.h"
#include <stdlib.h>
#include <stdint.h>
#include "so_util.h"
#include "../launcher.h"
#include "string.h"

#define TAIL_SIZE (16 * 1024)
#define EVERY_MS (120 * 1000)

static u32 s_busy; /* nonzero start time also identifies the current worker */
/* A live fault can arrive during a routine POST. Keep one pending reason
 * without overwriting the active request body. A crash takes precedence. */
static unsigned s_pending_fault;
static const char *take_fault(void)
{
	unsigned kind = __atomic_exchange_n(&s_pending_fault, 0, __ATOMIC_ACQ_REL);
	return kind & 2 ? "crash (live)" : kind & 1 ? "freeze (live)" : NULL;
}
static volatile u32 s_last_ms;
static char s_why[64];


/* The launcher's background check can finish after a match starts.
 * Share its failure with the end-of-game report rather than starting
 * a second TLS connection during play. Actual game errors stay urgent. */
int melee_wii_match_active(void) __attribute__((weak));
void so_background_report_priority(void) __attribute__((weak));
static volatile int s_update_pending;
#define UPDATE_FAILURE "launcher start: update check failed"
#define GAME_AND_UPDATE "online game over, launcher update check failed"

static int defer_background_report(const char* why)
{
	if (!why || !melee_wii_match_active || !melee_wii_match_active())
		return 0;
	if (!strcmp(why, UPDATE_FAILURE) || !strcmp(why, GAME_AND_UPDATE)) {
		s_update_pending = 1;
		return 1;
	}
	/* A quick rematch may have started during the worker's sleep.
	 * Let its final report cover the session instead. */
	if (!strcmp(why, "online game over")) {
		s_last_ms = 0;
		return 1;
	}
	return !strcmp(why, "launcher start") || !strcmp(why, "online session start");
}

static void url_escape(const char *in, char *out, int size)
{
	static const char hex[] = "0123456789ABCDEF";
	int n = 0;
	for (; *in && n < size - 4; in++) {
		unsigned char ch = (unsigned char)*in;
		if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.') {
			out[n++] = (char)ch;
		} else {
			out[n++] = '%';
			out[n++] = hex[ch >> 4];
			out[n++] = hex[ch & 15];
		}
	}
	out[n] = '\0';
}

/* One POST of the log: over TLS (443) or plain (80). 0 when the collector
 * said it has it. Its own connection each time (malloc'd): a stuck one never
 * holds the next attempt's. */
static int post_buf(u32 addr, int tls, const char *hbuf, int head, const char *body, int len)
{
	char answer[64];
	int n, ok;
	SoTls *t = (SoTls *)malloc(sizeof(SoTls));
	if (t == NULL)
		return -1;
	if (so_tls_open(t, SO_LOGSEND_HOST, addr, tls ? 443 : 80, tls, 10000) < 0) {
		so_log("logsend: %s connection failed (%s)", tls ? "TLS" : "plain", so_tls_error_text(t));
		free(t);
		return -1;
	}
	if (so_tls_write(t, hbuf, (u32)head) < 0 || so_tls_write(t, body, (u32)len) < 0) {
		so_tls_close(t);
		free(t);
		return -1;
	}
	n = so_tls_read(t, answer, sizeof(answer) - 1, 8000);
	answer[n > 0 ? n : 0] = '\0';
	so_tls_close(t);
	free(t);
	ok = strncmp(answer, "HTTP/1.1 200", 12) == 0;
	if (!ok)
		so_log("logsend: %s: the collector did not confirm (%.20s)", tls ? "TLS" : "plain", answer);
	return ok ? 0 : -2;
}

static void send_current(const char *reason, u32 ticket)
{
	/* The 64 KiB worker stack owns its snapshot. An old timed-out
	 * connection cannot reuse another POST's headers or body. */
	char body[TAIL_SIZE], header[512];
	char why[200];
	u32 addr;
	int len, head, how;
	if (so_background_report_priority)
		so_background_report_priority();
	so_sleep_us(3000000);	/* the lines that follow the error, too */
	if (__atomic_load_n(&s_busy, __ATOMIC_ACQUIRE) != ticket || defer_background_report(reason)) {
		return;
	}
	len = so_log_tail(body, sizeof(body));
	url_escape(reason, why, sizeof(why));
	head = so_snprintf(header, sizeof(header),
		"POST /log?v=%s&why=%s HTTP/1.1\r\nHost: %s\r\nUser-Agent: melee-wii\r\nContent-Type: text/plain\r\n"
		"Content-Length: %d\r\nConnection: close\r\n\r\n", MELEE_WII_VERSION, why, SO_LOGSEND_HOST, len);
	if (so_resolve(SO_LOGSEND_HOST, &addr) < 0) {
		so_log("logsend: the log collector's name could not be looked up");
		return;
	}
	/* TLS first (a network that blocks or rewrites plain HTTP still lets it
	 * through), plain HTTP when TLS fails */
	/* three tries, a pause between (owner 12-11: logs more reliably; a Wi-Fi Wii's first try can fail) */
	how = 0;
	for (int attempt = 0; attempt < 3 && how == 0; attempt++) {
		if (attempt)
			so_sleep_us(2000000);
		if (__atomic_load_n(&s_busy, __ATOMIC_ACQUIRE) != ticket || defer_background_report(reason))
			break;
		if (post_buf(addr, 1, header, head, body, len) == 0)
			how = 1;
		else if (!defer_background_report(reason) && post_buf(addr, 0, header, head, body, len) == 0)
			how = 2;
	}
	/* owner 12-13: every game's log arrives. A game-over upload the network refused (a Wii whose
	 * TLS kept failing as the next search began) keeps this snapshot and tries again between matches,
	 * every 20 s for up to 10 minutes. Never during a match; a newer send or a fault takes over. */
	if (how == 0 && !strncmp(reason, "online game over", 16)) {
		so_log("logsend: %u bytes of log NOT sent yet, retrying between matches", (unsigned)len);
		for (int wait = 1; wait <= 120 && how == 0; wait++) {
			so_sleep_us(5000000);
			if (__atomic_load_n(&s_busy, __ATOMIC_ACQUIRE) != ticket)
				return;
			if ((melee_wii_match_active && melee_wii_match_active()) || wait % 4)
				continue;
			if (post_buf(addr, 1, header, head, body, len) == 0)
				how = 1;
			else if (post_buf(addr, 0, header, head, body, len) == 0)
				how = 2;
		}
	}
	so_log("logsend: %u bytes of log %s", (unsigned)len, how == 1 ? "sent (TLS)" : how == 2 ? "sent (plain)" : "NOT sent");
}

static u32 SendThread(void *arg)
{
	u32 ticket = (u32)(uintptr_t)arg;
	char reason[64];
	strlcpy(reason, s_why, sizeof(reason));
	for (;;) {
		send_current(reason, ticket);
		u32 expected = ticket;
		if (!__atomic_compare_exchange_n(&s_busy, &expected, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
			break;
		if (!__atomic_load_n(&s_pending_fault, __ATOMIC_ACQUIRE))
			break;
		expected = 0;
		ticket = so_time_ms() | 1u;
		if (!__atomic_compare_exchange_n(&s_busy, &expected, ticket, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
			break;
		const char *next = take_fault();
		if (!next) {
			expected = ticket;
			__atomic_compare_exchange_n(&s_busy, &expected, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
			break;
		}
		strlcpy(reason, next, sizeof(reason));
	}
	return 0;
}

/* A given text (the last run's crash report, launcher/update.c), sent now
 * from the caller's thread: TLS, then plain. 0 when the collector has it. */
int so_logsend_post_text(const char *why, const char *text, int len)
{
	char head[512], esc[200];
	u32 addr;
	int n;
	if (text == NULL || len <= 0 || so_local_ip() == 0)
		return -1;
	url_escape(why ? why : "", esc, sizeof(esc));
	n = so_snprintf(head, sizeof(head),
		"POST /log?v=%s&why=%s HTTP/1.1\r\nHost: %s\r\nUser-Agent: melee-wii\r\nContent-Type: text/plain\r\n"
		"Content-Length: %d\r\nConnection: close\r\n\r\n", MELEE_WII_VERSION, esc, SO_LOGSEND_HOST, len);
	if (so_resolve(SO_LOGSEND_HOST, &addr) < 0)
		return -1;
	if (post_buf(addr, 1, head, n, text, len) == 0 || post_buf(addr, 0, head, n, text, len) == 0) {
		so_log("logsend: the last run's crash report sent (%d bytes)", len);
		return 0;
	}
	so_log("logsend: the last run's crash report NOT sent");
	return -1;
}

/* (a send stuck longer than this, in a connect that never returns, no longer
 * holds the next one back) */
#define STUCK_MS 30000

void so_logsend_trigger(const char *why)
{
	u32 now = so_time_ms();
	int routine = why != NULL && strncmp(why, "online game over", 16) == 0;
	if (defer_background_report(why))
		return;
	if (so_local_ip() == 0)
		return;
	unsigned fault = why && !strcmp(why, "crash (live)") ? 2 :
	                 why && !strcmp(why, "freeze (live)") ? 1 : 0;
	if (fault)
		__atomic_fetch_or(&s_pending_fault, fault, __ATOMIC_RELEASE);
	/* errors always go; a game's routine log at most every two minutes */
	if (routine && !s_update_pending && s_last_ms && now - s_last_ms < EVERY_MS)
		return;
	u32 ticket = now | 1u;
	u32 current = __atomic_load_n(&s_busy, __ATOMIC_ACQUIRE);
	if ((current && ticket - current < STUCK_MS) ||
	    !__atomic_compare_exchange_n(&s_busy, &current, ticket, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		return;
	const char *pending = take_fault();
	if (pending) {
		why = pending;
		routine = 0;
	}
	if (routine)
		s_last_ms = now ? now : 1;
	if (routine && s_update_pending) {
		why = GAME_AND_UPDATE;
		s_update_pending = 0;
	}
	strlcpy(s_why, why ? why : "", sizeof(s_why));
	if (so_thread_start(SendThread, (void *)(uintptr_t)ticket, NULL, 64 * 1024, 0) < 0) {
		if (!strcmp(s_why, GAME_AND_UPDATE))
			s_update_pending = 1;
		if (pending)
			__atomic_fetch_or(&s_pending_fault, !strcmp(pending, "crash (live)") ? 2u : 1u, __ATOMIC_RELEASE);
		__atomic_compare_exchange_n(&s_busy, &ticket, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
	}
}
