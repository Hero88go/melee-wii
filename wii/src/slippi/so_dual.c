/* slippi_online/so_dual.c: see so_dual.h */
#include "so_dual.h"

void so_dual_init(SoDual *d)
{
	d->mm_state = SO_DUAL_MM_STUN;
	d->yg_started = 0;
	d->yg_state = SO_DUAL_MM_IDLE;
	d->yg_phase = SO_DUAL_YG_STUN;
	d->mm_out = 0;
	d->yg_out = 0;
	d->winner = -1;
	d->failed = 0;
}

void so_dual_step(SoDual *d)
{
	d->poll_mm = d->poll_yg = d->start_yg = d->stop_mm = d->stop_yg = 0;
	if (d->winner >= 0 || d->failed)
		return;
	if (!d->mm_out && d->mm_state == SO_DUAL_MM_ERROR)
		d->mm_out = 1;
	if (d->yg_started && !d->yg_out && d->yg_state == SO_DUAL_MM_ERROR)
		d->yg_out = 1;

	/* a match */
	if (!d->mm_out && d->mm_state == SO_DUAL_MM_MATCHED) {
		d->winner = 0;
		if (d->yg_started && !d->yg_out) {
			d->stop_yg = 1;
			d->yg_out = 1;
		}
		return;
	}
	if (d->yg_started && !d->yg_out && d->yg_state == SO_DUAL_MM_MATCHED) {
		d->winner = 1;
		if (!d->mm_out) {
			d->stop_mm = 1;
			d->mm_out = 1;
		}
		return;
	}
	if (d->yg_started && !d->yg_out && d->yg_phase >= SO_DUAL_YG_PUNCH) {
		/* YouGame paired: its punch needs the socket */
		if (!d->mm_out) {
			d->stop_mm = 1;
			d->mm_out = 1;
		}
		d->poll_yg = 1;
		return;
	}
	if (d->mm_out && d->yg_out) {
		d->failed = 1;
		return;
	}

	/* turns on the socket */
	if (!d->yg_started) {
		if (d->mm_out || (d->mm_state != SO_DUAL_MM_IDLE && d->mm_state != SO_DUAL_MM_STUN)) {
			d->start_yg = 1;	/* Slippi's STUN done (or Slippi gone): YouGame's turn */
			d->poll_yg = 1;
		} else {
			d->poll_mm = 1;
		}
		return;
	}
	if (d->yg_out) {
		d->poll_mm = !d->mm_out;
		return;
	}
	if (d->yg_phase == SO_DUAL_YG_STUN) {
		d->poll_yg = 1;	/* YouGame's STUN: Slippi waits */
		return;
	}
	d->poll_yg = 1;
	d->poll_mm = !d->mm_out;
}
