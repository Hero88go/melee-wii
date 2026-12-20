/* so_sums.h: one checksum that differs is held back, two are a desync */
#include <assert.h>
#include <stdio.h>
#include "../../src/slippi/so_sums.h"
static int F; static unsigned S;
static void give(SoSumFilter *s, int have, unsigned ours, int f, unsigned theirs) { F = f; S = theirs; so_sum_filter(s, have, ours, &F, &S); }
int main(void)
{
	SoSumFilter s = {0};
	give(&s, 1, 10, 100, 10); assert(F == 100 && S == 10);
	give(&s, 1, 11, 101, 99); assert(F == 100 && S == 10 && !s.desynced);	/* odd: the last good pair */
	give(&s, 1, 11, 101, 99); assert(F == 100 && !s.desynced);		/* the same again (polled many times) */
	give(&s, 1, 12, 102, 12); assert(F == 102 && S == 12 && s.alone == 1 && !s.odd_frame);
	give(&s, 1, 13, 103, 98); assert(F == 102 && !s.desynced);		/* another alone later */
	give(&s, 0, 0, 104, 55); assert(F == 104 && S == 55 && !s.desynced);	/* none of ours: as it is */
	give(&s, 1, 14, 105, 97); assert(F == 105 && S == 97 && s.desynced);	/* the second: a desync, passed on */
	give(&s, 1, 15, 106, 96); assert(F == 106 && S == 96);			/* and from now on everything */
	SoSumFilter t = {0};
	give(&t, 1, 1, 1, 2); assert(F == 0 && S == 0 && !t.desynced);	/* the first ever is odd: frame 0, no compare */
	give(&t, 1, 1, 2, 3); assert(t.desynced && F == 2 && S == 3);
	SoSumFilter u = {0};
	give(&u, 1, 5, 50, 5); give(&u, 1, 6, 52, 7); give(&u, 1, 5, 50, 5);	/* an older good one does not clear it */
	assert(u.odd_frame == 52 && u.alone == 0);
	give(&u, 1, 8, 53, 9); assert(u.desynced);
	puts("sums_test PASS");
	return 0;
}
