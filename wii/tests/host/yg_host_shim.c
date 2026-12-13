/* Host stand-ins for the parts of the Wii platform the YouGame provider
 * uses beyond so_platform_host.c: the session's UDP socket (so_socket.h),
 * the online heap, and files under $YG_ROOT (so /slippi/yougame.json is
 * a per-client file). Tests only. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <pthread.h>
#include "so_platform.h"
#include "so_socket.h"

static int s_udp = -1;
static u16 s_port;

int so_socket_open(u16 port)
{
	struct sockaddr_in me;
	s_udp = socket(AF_INET, SOCK_DGRAM, 0);
	memset(&me, 0, sizeof(me));
	me.sin_family = AF_INET;
	me.sin_port = htons(port);
	if (bind(s_udp, (struct sockaddr *)&me, sizeof(me)) < 0)
		return -1;
	fcntl(s_udp, F_SETFL, O_NONBLOCK);
	s_port = port;
	return 0;
}

/* the relay hook and injected datagrams, as so_socket_ogc.c */
static SoRelaySend volatile s_relay;
static pthread_mutex_t s_inj_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { u32 addr; u16 port; u32 len; u8 data[1536]; } s_inj[64];
static u32 s_inj_head, s_inj_tail;

void so_socket_set_relay(SoRelaySend fn)
{
	s_relay = fn;
}

void so_socket_inject(u32 addr, u16 port, const void *data, u32 len)
{
	pthread_mutex_lock(&s_inj_lock);
	if (s_inj_head - s_inj_tail < 64 && len <= 1536) {
		s_inj[s_inj_head % 64].addr = addr;
		s_inj[s_inj_head % 64].port = port;
		s_inj[s_inj_head % 64].len = len;
		memcpy(s_inj[s_inj_head % 64].data, data, len);
		s_inj_head++;
	}
	pthread_mutex_unlock(&s_inj_lock);
}

int so_socket_send(u32 addr, u16 port, const void *data, u32 len)
{
	struct sockaddr_in to;
	/* Only affect the test driver's timestamped P packets. Keep negotiation
	 * and responses intact so loss in one direction is observable. */
	const char *profile = getenv("YG_TEST_PROFILE");
	static unsigned seq;
	if (profile && len == 5 && *(const u8 *)data == 'P') {
		unsigned i = ++seq;
		if ((!strcmp(profile, "first3") && i <= 3) ||
		    (!strcmp(profile, "loss20") && i % 5 == 0) ||
		    (!strcmp(profile, "burst") && i >= 20 && i < 30))
			return (int)len;
		if (!strcmp(profile, "jitter") && i % 4 == 0)
			so_sleep_us(12000);
	}
	SoRelaySend relay = s_relay;
	if (relay && (addr & 0xFFFF0000u) == SO_RELAY_NET) {
		relay(addr, port, data, len);
		return (int)len;
	}
	/* tests: YG_BLOCK_PUNCH=1 loses every probe, as two strict NATs would */
	if (getenv("YG_BLOCK_PUNCH") && len == 14 && !memcmp(data, "YGP2", 4))
		return (int)len;
	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_addr.s_addr = htonl(addr);	/* the Wii's u32 is the address as a number: a no-op on big-endian */
	to.sin_port = htons(port);
	return (int)sendto(s_udp, data, len, 0, (struct sockaddr *)&to, sizeof(to));
}

int so_socket_receive(u32 *addr, u16 *port, void *buf, u32 size, u64 *arrived_us)
{
	struct sockaddr_in from;
	socklen_t fl = sizeof(from);
	ssize_t n;
	pthread_mutex_lock(&s_inj_lock);
	if (s_inj_tail != s_inj_head) {
		u32 k = s_inj_tail++ % 64;
		n = s_inj[k].len < size ? s_inj[k].len : size;
		memcpy(buf, s_inj[k].data, (size_t)n);
		*addr = s_inj[k].addr;
		*port = s_inj[k].port;
		pthread_mutex_unlock(&s_inj_lock);
		return (int)n;
	}
	pthread_mutex_unlock(&s_inj_lock);
	n = recvfrom(s_udp, buf, size, 0, (struct sockaddr *)&from, &fl);
	if (n < 0)
		return 0;
	*addr = ntohl(from.sin_addr.s_addr);
	*port = ntohs(from.sin_port);
	if (arrived_us)
		*arrived_us = so_time_us();
	return (int)n;
}

void so_socket_flush(void)
{
	u8 b[2048];
	u32 a;
	u16 p;
	while (so_socket_receive(&a, &p, b, sizeof(b), NULL) > 0)
		;
}

u32 so_local_ip(void)
{
	return 0x7F000001;	/* 127.0.0.1 as a number, as so_format_ipv4 reads it */
}

void *so_malloc(u32 size)
{
	return calloc(1, size);
}

static void full(const char *path, char *out, int size)
{
	const char *root = getenv("YG_ROOT");
	snprintf(out, size, "%s%s", root && path[0] == '/' ? root : "", path);
}

int so_write_file(const char *path, const void *buf, u32 size)
{
	char p[256];
	FILE *f;
	full(path, p, sizeof(p));
	f = fopen(p, "wb");
	if (!f)
		return -1;
	fwrite(buf, 1, size, f);
	fclose(f);
	return 0;
}

int so_read_file(const char *path, void *buf, u32 size)
{
	char p[256];
	FILE *f;
	size_t n;
	full(path, p, sizeof(p));
	f = fopen(p, "rb");
	if (!f)
		return -1;
	n = fread(buf, 1, size, f);
	fclose(f);
	return (int)n;
}

void *so_file_open(const char *path, int *error)
{
	FILE *f = fopen(path, "rb");
	*error = f ? 0 : errno;
	return f;
}

int so_file_read_at(void *file, u32 offset, u8 *out, u32 size, u8 *bounce, u32 bounce_size)
{
	(void)bounce;
	(void)bounce_size;
	fseek((FILE *)file, (long)offset, SEEK_SET);
	return (int)fread(out, 1, size, (FILE *)file);
}

void so_file_close(void *file)
{
	fclose((FILE *)file);
}
const char *volatile so_phase;
