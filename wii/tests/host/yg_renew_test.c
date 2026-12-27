/* A ticket's renewal on a cancelled search's thread, while the player has already started the next search: the next
 * search's code and room stay as the player asked. Built with so_ygws.c itself; the name lookup is where the player acts. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../src/slippi/so_ygws.c"

int so_client_in_match(void) { return 0; }
static int next_search, quiet_seen;

int __wrap_so_resolve(const char *host, u32 *addr)
{
	(void)host;
	(void)addr;
	quiet_seen = s_quiet;
	if (next_search) {	/* so_ygws_start, for a friend's code */
		so_mutex_lock(&s_lock);
		s_session++;
		strlcpy(s_p.direct, "NEXT#1", sizeof(s_p.direct));
		s_p.room[0] = '\0';
		s_state = SO_YGWS_CONNECTING;
		so_mutex_unlock(&s_lock);
		next_search = 0;
	}
	return -1;	/* the renewal's own request finds nobody */
}

static void begin(void)
{
	memset(&s_p, 0, sizeof(s_p));
	strlcpy(s_p.site, "http://test.invalid", sizeof(s_p.site));
	strlcpy(s_p.direct, "OLD#1", sizeof(s_p.direct));
	strlcpy(s_ticket, "old-ticket", sizeof(s_ticket));
	strlcpy(s_ticket_url, "ws://old", sizeof(s_ticket_url));
	strlcpy(s_room, "ROOM1", sizeof(s_room));
	strlcpy(s_build, "b", sizeof(s_build));
	s_ticket_at = so_time_ms() - TICKET_RENEW_MS - 1000;
	s_state = SO_YGWS_QUEUED;
	s_cancelled = 0;
}

int main(void)
{
	u32 at;
	s_http = calloc(1, sizeof(*s_http));
	s_resp = malloc(RESP_MAX);
	so_mutex_init(&s_lock);
	/* refused: the old ticket, the room and the search's state stay, and no failure is shown */
	s_session = 5;
	begin();
	at = s_ticket_at;
	assert(renew_ticket(5, NULL) < 0 && quiet_seen == 1 && s_quiet == 0);
	assert(s_state == SO_YGWS_QUEUED && s_ticket_at == at && !strcmp(s_ticket, "old-ticket") && !strcmp(s_ticket_url, "ws://old"));
	assert(!strcmp(s_room, "ROOM1") && !strcmp(s_p.direct, "OLD#1") && !s_error[0]);
	/* the player has cancelled and searches a friend's code meanwhile */
	begin();
	next_search = 1;
	assert(renew_ticket(5, "ROOM1") < 0);
	assert(s_session == 6 && !strcmp(s_p.direct, "NEXT#1") && !s_p.room[0] && s_state == SO_YGWS_CONNECTING && !s_error[0]);
	/* cancelled before it began: nothing is asked */
	begin();
	quiet_seen = 7;
	assert(renew_ticket(5, NULL) < 0 && quiet_seen == 7);
	/* a fresh ticket is kept */
	s_ticket_at = so_time_ms();
	assert(renew_ticket(6, NULL) == 0 && quiet_seen == 7);
	/* http_whole: when an answer has ended */
	{
		static const struct { const char *a; int whole; } T[] = {
			{ "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}", 1 }, { "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\n{}", 0 },
			{ "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n", 0 }, { "HTTP/1.1 204 No Content\r\n\r\n", 1 }, { "HTTP/1.1 200 OK\r\n\r\n{}", 0 },
			{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n", 1 },
			{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n", 0 },
			{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n", 0 },
			{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{", 0 },
			{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\nX: y\r\n\r\n", 0 },
			{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffffffff\r\n{}", 0 },
			{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nA;x=1\r\n0123456789\r\n0\r\n\r\n", 1 } };
		for (unsigned i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
			char was[256];
			strcpy(s_resp, T[i].a);
			strcpy(was, T[i].a);
			if (http_whole((int)strlen(s_resp)) != T[i].whole || strcmp(was, s_resp) != 0) {
				printf("http_whole case %u\n", i);
				return 1;
			}
		}
	}
	puts("yg_renew_test: ok");
	return 0;
}
