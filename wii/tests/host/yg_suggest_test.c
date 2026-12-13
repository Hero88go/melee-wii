/* so_suggest.c (mid-frame inputs from the other players): the rules Slippi
 * 3.7.0 and Melee Unlocked use. Native: gcc ... so_suggest.c so_platform_host.c */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "so_suggest.h"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s\n", what); fails++; } } while (0)

static void pad(u8 *p, u8 b0, u8 b1, s8 x, s8 y)
{
	memset(p, 0, SO_SUGGEST_PAD);
	p[0] = b0; p[1] = b1; p[2] = (u8)x; p[3] = (u8)y;
}

/* Reference the original radial clamp, including signed diagonals. */
static void check_sticks(void)
{
	static const int probe[][2] = {{0,0},{23,0},{0,23},{23,23},{64,0},{-64,0},{0,53},{0,-56},{64,40},{40,60}};
	for (int axis = 2; axis <= 4; axis += 2)
	for (int x = -128; x <= 127; x++)
	for (int y = -128; y <= 127; y++) {
		u8 a[SO_SUGGEST_PAD] = {0}, b[SO_SUGGEST_PAD] = {0};
		float len = sqrtf((float)(x*x+y*y));
		float scale = len > 80 ? 80 / len : 1;
		float u = x*scale, v = y*scale;
		int down = axis == 2 ? 56 : 53;
		b[axis] = (u8)x;
		b[axis+1] = (u8)y;
		for (unsigned k = 0; k < sizeof(probe)/sizeof(probe[0]); k++) {
			int i = probe[k][0], j = probe[k][1];
			a[axis] = (u8)i;
			a[axis+1] = (u8)j;
			int expected = (fabsf(u)>=23 && i<23 && i>-23) || (fabsf(v)>=23 && j<23 && j>-23)
				|| (u>=64 && i<64) || (u<=-64 && i>-64) || (v>=53 && j<53) || (v<=-down && j>-down);
			if (so_suggest_meaningful(a,b) != expected) {
				printf("stick mismatch %d %d %d %u\n",axis,x,y,k);
				fails++;
				return;
			}
		}
	}
}

int main(void)
{
	u8 latest[SO_SUGGEST_REPORT], out[SO_SUGGEST_FRAMES][SO_SUGGEST_REPORT], a[SO_SUGGEST_REPORT] = {0}, b[SO_SUGGEST_REPORT] = {0};
	int k, i;
	check_sticks();
	memset(latest, 0, sizeof(latest));
	latest[8] = 0x5A;	/* RNG bits of the real report */

	/* off: predictions are the latest input, suggestions or not */
	so_suggest_start(0, 1);
	so_suggest_on_input(0, 100, latest);
	pad(a, 0x01, 0x00, 0, 0);
	so_suggest_on_suggestion(0, 102, 1, a);
	so_suggest_fill(0, 100, 0, latest, out);
	for (k = 0; k < SO_SUGGEST_FRAMES; k++)
		CHECK(memcmp(out[k], latest, SO_SUGGEST_REPORT) == 0, "off: latest everywhere");

	/* on: a suggestion for frame 102 stands in from 102 on, not for 101 */
	so_suggest_start(1, 1);
	so_suggest_on_input(0, 100, latest);
	so_suggest_on_suggestion(0, 102, 1, a);
	so_suggest_fill(0, 100, 0, latest, out);
	CHECK(memcmp(out[0], latest, SO_SUGGEST_REPORT) == 0, "on: 101 keeps the latest");
	CHECK(out[1][0] == 0x01 && out[1][8] == 0, "on: 102 is the suggestion, rest of the report zero");
	CHECK(out[6][0] == 0x01, "on: later frames too");
	/* a newer one (higher seq) for 104 wins from 104 */
	pad(b, 0x02, 0x00, 0, 0);
	so_suggest_on_suggestion(0, 104, 2, b);
	so_suggest_fill(0, 100, 0, latest, out);
	CHECK(out[2][0] == 0x01 && out[3][0] == 0x02, "on: newest applicable");
	/* disconnected: no suggestions */
	so_suggest_fill(0, 100, 1, latest, out);
	CHECK(memcmp(out[3], latest, SO_SUGGEST_REPORT) == 0, "disconnected: latest");
	/* stale (at or before the latest real input) and too far ahead are dropped */
	so_suggest_start(1, 1);
	so_suggest_on_input(0, 100, latest);
	so_suggest_on_suggestion(0, 100, 1, a);
	so_suggest_on_suggestion(0, 400, 2, a);
	so_suggest_fill(0, 100, 0, latest, out);
	for (k = 0; k < SO_SUGGEST_FRAMES; k++)
		CHECK(memcmp(out[k], latest, SO_SUGGEST_REPORT) == 0, "stale/far: ignored");
	/* used suggestions go once the real input for their frame came */
	so_suggest_on_suggestion(0, 102, 3, a);
	so_suggest_on_input(0, 101, latest);
	so_suggest_on_input(0, 102, latest);
	so_suggest_fill(0, 102, 0, latest, out);
	CHECK(memcmp(out[0], latest, SO_SUGGEST_REPORT) == 0, "consumed after its frame");

	/* a liar: suggests A every frame, never presses it: ignored after 15 points */
	so_suggest_start(1, 1);
	so_suggest_on_input(0, 100, latest);
	for (i = 101; i < 200; i++) {
		pad(a, 0x01, 0x00, 0, 0);
		so_suggest_on_suggestion(0, i, (u32)i, a);
		so_suggest_on_input(0, i, latest);
	}
	so_suggest_on_suggestion(0, 201, 999, a);
	so_suggest_fill(0, 199, 0, latest, out);
	CHECK(memcmp(out[1], latest, SO_SUGGEST_REPORT) == 0, "liar: ignored");

	/* an honest player (suggests what they then do) is never ignored */
	so_suggest_start(1, 1);
	so_suggest_on_input(0, 100, latest);
	for (i = 101; i < 600; i++) {
		pad(a, (u8)(i & 1), 0x00, 0, 0);
		so_suggest_on_suggestion(0, i, (u32)i, a);
		so_suggest_on_input(0, i, a);
	}
	pad(a, 0x01, 0x00, 0, 0);
	so_suggest_on_suggestion(0, 601, 9999, a);
	so_suggest_fill(0, 599, 0, a, out);
	CHECK(out[1][0] == 0x01, "honest: still used");
	/* sending: only changes that can start an action, only while on */
	{
		u8 p0[8] = {0}, p1[8] = {0}, got[8];
		u32 seq = 0;
		so_suggest_set_sending(0);
		p1[0] = 0x01;	/* A */
		so_suggest_poll_pad(p0);
		so_suggest_poll_pad(p1);
		CHECK(!so_suggest_take(got, &seq), "send off: nothing");
		so_suggest_set_sending(1);
		so_suggest_poll_pad(p0);
		so_suggest_poll_pad(p0);
		CHECK(!so_suggest_take(got, &seq), "send: no change, nothing");
		so_suggest_poll_pad(p1);
		CHECK(so_suggest_take(got, &seq) && got[0] == 0x01 && seq == 1, "send: A press");
		CHECK(!so_suggest_take(got, &seq), "send: taken once");
		memset(p1, 0, 8);
		p1[2] = 100;	/* control stick to dash right */
		so_suggest_poll_pad(p1);
		CHECK(so_suggest_take(got, &seq) && (s8)got[2] == 100 && seq == 2, "send: dash crossing");
		p1[2] = 10;	/* back toward the middle: not sent */
		so_suggest_poll_pad(p1);
		CHECK(!so_suggest_take(got, &seq), "send: moving back out, nothing");
		CHECK(so_suggest_meaningful(p0, p0) == 0, "meaningful: same");
		so_suggest_set_sending(0);
	}
	so_suggest_log();
	printf("yg_suggest_test: %s\n", fails ? "FAILED" : "ok");
	return fails != 0;
}
