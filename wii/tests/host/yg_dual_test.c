/* so_dual.c: "Both Unranked", Slippi's and YouGame's searches on one socket. */
#include <stdio.h>

#include "so_dual.h"

static int fails;
#define CHECK(cond)                                                                \
	do {                                                                       \
		if (!(cond)) {                                                     \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
			fails++;                                                   \
		}                                                                  \
	} while (0)

/* a step after setting the searches' states; returns the actions as bits */
static int step(SoDual *d, int mm, int yg_state, int yg_phase)
{
	d->mm_state = mm;
	d->yg_state = yg_state;
	d->yg_phase = yg_phase;
	so_dual_step(d);
	if (d->start_yg)
		d->yg_started = 1;
	return d->poll_mm | d->poll_yg << 1 | d->start_yg << 2 | d->stop_mm << 3 | d->stop_yg << 4;
}
enum { PM = 1, PY = 2, SY = 4, XM = 8, XY = 16 };

int main(void)
{
	SoDual d;
	const int I = SO_DUAL_MM_IDLE, ST = SO_DUAL_MM_STUN, CO = SO_DUAL_MM_CONNECTING, SE = SO_DUAL_MM_SEARCHING,
		  MA = SO_DUAL_MM_MATCHED, ER = SO_DUAL_MM_ERROR;
	const int YS = SO_DUAL_YG_STUN, YSE = SO_DUAL_YG_SESSION, YP = SO_DUAL_YG_PUNCH;

	/* turns: Slippi's STUN alone, then YouGame's alone, then both */
	so_dual_init(&d);
	CHECK(step(&d, ST, I, YS) == PM);
	CHECK(step(&d, ST, I, YS) == PM);
	CHECK(step(&d, CO, I, YS) == (SY | PY));
	CHECK(step(&d, CO, ST, YS) == PY);	/* YouGame's STUN: Slippi not polled */
	CHECK(step(&d, SE, SE, YSE) == (PM | PY));
	CHECK(d.winner < 0 && !d.failed);
	/* Slippi finds a match: YouGame stopped, Slippi's result taken */
	CHECK(step(&d, MA, SE, YSE) == XY);
	CHECK(d.winner == 0);
	CHECK(step(&d, MA, SE, YSE) == 0);	/* decided: nothing more */

	/* YouGame pairs: Slippi stopped before the punch, then YouGame's result */
	so_dual_init(&d);
	step(&d, ST, I, YS);
	step(&d, CO, I, YS);
	step(&d, SE, SE, YSE);
	CHECK(step(&d, SE, SE, YP) == (XM | PY));
	CHECK(step(&d, SE, SE, YP) == PY);	/* Slippi's later states do not matter now */
	CHECK(step(&d, MA, SE, YP) == PY);	/* (a stopped Slippi's stale MATCHED is ignored) */
	CHECK(step(&d, SE, MA, YP) == 0 && d.winner == 1);

	/* YouGame fails (not signed in, not recognised): Slippi goes on alone */
	so_dual_init(&d);
	step(&d, ST, I, YS);
	step(&d, CO, I, YS);
	CHECK(step(&d, SE, ER, YSE) == PM);
	CHECK(step(&d, SE, ER, YSE) == PM && !d.failed);
	CHECK(step(&d, MA, ER, YSE) == 0 && d.winner == 0);

	/* Slippi fails first (its STUN): YouGame starts at once and goes on alone */
	so_dual_init(&d);
	CHECK(step(&d, ER, I, YS) == (SY | PY));
	CHECK(step(&d, ER, ST, YS) == PY);
	CHECK(step(&d, ER, SE, YSE) == PY);
	CHECK(step(&d, ER, MA, YP) == 0 && d.winner == 1);

	/* both fail: the search's error */
	so_dual_init(&d);
	step(&d, ST, I, YS);
	step(&d, CO, I, YS);
	step(&d, SE, SE, YSE);
	step(&d, ER, SE, YSE);
	CHECK(!d.failed);
	CHECK(step(&d, ER, ER, YSE) == 0 && d.failed && d.winner < 0);

	/* same step: Slippi's match wins over YouGame's still unpaired queue */
	so_dual_init(&d);
	step(&d, ST, I, YS);
	step(&d, CO, I, YS);
	CHECK(step(&d, MA, SE, YSE) == XY && d.winner == 0);

	if (fails == 0)
		printf("yg both unranked: ok\n");
	return fails != 0;
}
