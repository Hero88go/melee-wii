/* YouGame message tests (so_yg_msg.c). Run natively and big-endian
 * (powerpc-linux-gnu + qemu-ppc): the probe bytes must not depend on the
 * host's byte order. Writes the probe it builds to argv[1] (if given), for
 * the cross-check against Melee Unlocked's own parser (yg_mu_probe_check). */
#include <stdio.h>
#include <string.h>
#include "so_yg_msg.h"

static int failures;
static int relay_got;
static void on_dgram(int from, const u8 *d, u32 n, void *ctx)
{
	(void)ctx;
	if (from == 1 && n == 3 && d[0] == 0xAA && d[2] == 0xCC)
		relay_got++;
	if (from == 1 && n == 1200)
		relay_got += 10;
}
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

int main(int argc, char **argv)
{
	u8 p[SO_YG_PROBE_LEN], type, player;
	u64 token;
	char buf[1024], room[32], hex[17];
	SoJson doc;
	SoYgCand cand;
	SoYgSeat seats[6];
	char me[64], err[96];
	int n;

	/* probe: little-endian token, as Melee Unlocked's x86 memcpy */
	so_yg_probe_build(p, SO_YG_ACK, 0x0123456789abcdefULL, 2);
	{
		static const u8 want[14] = { 'Y', 'G', 'P', '2', 1, 0xef, 0xcd, 0xab, 0x89, 0x67, 0x45, 0x23, 0x01, 2 };
		CHECK(memcmp(p, want, 14) == 0);
	}
	CHECK(so_yg_probe_parse(p, 14, &type, &token, &player) == 0 && type == 1 && player == 2 &&
		token == 0x0123456789abcdefULL);
	CHECK(so_yg_probe_parse(p, 13, &type, &token, &player) < 0);
	p[13] = 7;
	CHECK(so_yg_probe_parse(p, 14, &type, &token, &player) < 0);
	if (argc > 1) {
		FILE *f = fopen(argv[1], "wb");
		so_yg_probe_build(p, SO_YG_PROBE, 0xfedcba9876543211ULL, 1);
		fwrite(p, 1, 14, f);
		fclose(f);
	}

	so_yg_hex64(0xfedcba9876543211ULL, hex);
	CHECK(strcmp(hex, "fedcba9876543211") == 0);
	CHECK(so_yg_parse_hex64(hex) == 0xfedcba9876543211ULL);
	CHECK(so_yg_parse_hex64("xyz") == 0);

	/* ticket payloads: {"p":"u1","g":"g","exp":9,"c":"abcdef"} and without c */
	CHECK(so_yg_ticket_path("eyJwIjoidTEiLCJnIjoiZyIsImV4cCI6OSwiYyI6ImFiY2RlZiJ9.sig", room, sizeof(room)) == 1 &&
		strcmp(room, "abcdef") == 0);
	CHECK(so_yg_ticket_path("eyJwIjoidTEiLCJnIjoiZyIsImV4cCI6OX0.sig", room, sizeof(room)) == 0);
	CHECK(so_yg_ticket_path("nodot", room, sizeof(room)) < 0);

	n = so_yg_ticket_body(buf, sizeof(buf), "melee-unlocked", "b1", "00ff", "Ada", "melee-wii-1.1.1", SO_YG_COMPAT, "", "", 0, 0, 0);
	CHECK(n > 0 && strstr(buf, "\"compatibility\":\"mu-any-p2-sq\"") && strstr(buf, "\"links_flag\":1") &&
		strstr(buf, "\"queue\":\"casual\"") && strstr(buf, "\"mode\":\"singles\""));

	n = so_yg_cand_msg(buf, sizeof(buf), "c2", SO_YG_COMPAT, "", "yg-00000000000000aa", "192.168.1.5:41000",
		"203.0.113.9:41000", 0x11);
	CHECK(n > 0 && strstr(buf, "\"token\":\"0000000000000011\"") && strstr(buf, "\"links\":false"));

	/* the same message as the other seat receives it */
	{
		const char *f = "{\"t\":\"msg\",\"from\":\"c1\",\"d\":{\"kind\":\"mu-cand\",\"v\":2,\"compat\":\"mu-any-p2-sq\","
			"\"code\":\"ADA#1\",\"match\":\"yg-00000000000000aa\",\"lan\":\"192.168.1.5:41000\","
			"\"ext\":\"203.0.113.9:41001\",\"token\":\"0000000000000011\"}}";
		CHECK(so_json_parse(&doc, f, strlen(f)) == 0);
		CHECK(so_yg_cand_parse(&doc, SO_YG_COMPAT, &cand, err, sizeof(err)) == 1);
		CHECK(cand.token == 0x11 && cand.lan_port == 41000 && cand.ext_port == 41001 && strcmp(cand.from, "c1") == 0);
		CHECK(so_yg_cand_parse(&doc, "mu-other", &cand, err, sizeof(err)) < 0);
	}
	{
		const char *f = "{\"t\":\"welcome\",\"me\":\"c2\",\"participants\":[{\"id\":\"u1\",\"connectionId\":\"c1\","
			"\"slot\":0,\"localIndex\":0,\"name\":\"Ada\"},{\"id\":\"u2\",\"connectionId\":\"c2\",\"slot\":1,\"localIndex\":0}]}";
		CHECK(so_json_parse(&doc, f, strlen(f)) == 0);
		n = so_yg_roster(&doc, seats, 6, me, sizeof(me));
		CHECK(n == 2 && strcmp(me, "c2") == 0 && seats[1].slot == 1 && strcmp(seats[0].name, "Ada") == 0);
	}
	{
		SoYgDeviceCode dc;
		const char *f = "{\"device_code\":\"D\",\"user_code\":\"ABCD-EFGH\",\"verification_uri\":\"https://yougame.co/device\","
			"\"expires_in\":600,\"interval\":5}";
		CHECK(so_yg_device_code_parse(f, strlen(f), &dc) == 0 && strcmp(dc.user, "ABCD-EFGH") == 0 && dc.interval_s == 5);
	}
	CHECK(so_yg_form_escape("a b+c", buf, sizeof(buf)) > 0 && strcmp(buf, "a%20b%2Bc") == 0);
	CHECK(so_yg_link_report(buf, sizeof(buf), 1, "lan", 120) > 0 && strstr(buf, "\"transport\":\"own\""));

	/* cross-checks with Melee Unlocked's own code (yg_mu_check.cpp):
	 * argv[2]: our candidate out; argv[3]: Melee Unlocked's candidate in */
	if (argc > 2) {
		FILE *f = fopen(argv[2], "wb");
		n = so_yg_cand_msg(buf, sizeof(buf), "c-mu", SO_YG_COMPAT, "", "yg-00000000000000aa", "192.168.1.5:41000",
			"203.0.113.9:41000", 0xfedcba9876543211ULL);
		fwrite(buf, 1, (size_t)n, f);
		fclose(f);
	}
	if (argc > 3 && fopen(argv[3], "rb")) {
		FILE *f = fopen(argv[3], "rb");
		n = (int)fread(buf, 1, sizeof(buf) - 1, f);
		fclose(f);
		buf[n] = '\0';
		CHECK(so_json_parse(&doc, buf, (u32)n) == 0);
		n = so_yg_cand_parse(&doc, SO_YG_COMPAT, &cand, err, sizeof(err));
		printf("MU candidate -> Wii parser: %d (%s) token %016llx lan port %u ext port %u\n", n, n < 0 ? err : "ok",
			(unsigned long long)cand.token, cand.lan_port, cand.ext_port);
		CHECK(n == 1 && cand.token == 0x0123456789abcdefULL && cand.lan_port == 50001 && cand.ext_port == 50002);
	}
	/* the room relay's frame, both ways; argv[4] out (ours), argv[5] in (Melee Unlocked's) */
	{
		static char frame[8192];
		static u8 big[1200];
		u8 small[3] = { 0xAA, 0xBB, 0xCC };
		int len = so_yg_relay_add(frame, 0, sizeof(frame), 1, 2, small, 3);
		memset(big, 0x5A, sizeof(big));
		len = so_yg_relay_add(frame, len, sizeof(frame), 1, 2, big, sizeof(big));
		len = so_yg_relay_add(frame, len, sizeof(frame), 1, 3, small, 3);	/* for another seat */
		len = so_yg_relay_end(frame, len, sizeof(frame));
		CHECK(len > 0 && so_json_parse(&doc, frame, (u32)len) == 0);
		relay_got = 0;
		CHECK(so_yg_relay_parse(&doc, 2, on_dgram, NULL) == 1 && relay_got == 11);	/* both, none for seat 3 */
		CHECK(so_yg_relay_parse(&doc, 1, on_dgram, NULL) < 0);	/* our own seat */
		{ char tiny[64]; CHECK(so_yg_relay_add(tiny, 0, sizeof(tiny), 1, 2, big, sizeof(big)) < 0); }
		if (argc > 4) {
			FILE *f = fopen(argv[4], "wb");
			fwrite(frame, 1, (size_t)len, f);
			fclose(f);
		}
		if (argc > 5) {
			FILE *f = fopen(argv[5], "rb");
			n = (int)fread(frame, 1, sizeof(frame) - 1, f);
			fclose(f);
			frame[n] = '\0';
			relay_got = 0;
			CHECK(so_json_parse(&doc, frame, (u32)n) == 0 && so_yg_relay_parse(&doc, 2, on_dgram, NULL) == 1);
			printf("Melee Unlocked relay frame -> Wii: %d datagram(s) for port 2\n", relay_got);
			CHECK(relay_got == 11);
		}
	}
	printf("%s (%d failures)\n", failures ? "FAILED" : "ok", failures);
	return failures != 0;
}
