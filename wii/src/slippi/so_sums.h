/* The opponent's checksums, before the game compares them (1.2.76; so_exi.c, wii/tests/host/sums_test.c): one that
 * differs from ours for its frame is kept back until one of a later frame differs too. Meanwhile the game is given the
 * last pair that agreed again. A checksum we have none of ours for is passed on as it is. */
#ifndef SO_SUMS_H
#define SO_SUMS_H

typedef struct {
	int good_frame;			/* the last that agreed (0: none yet) */
	unsigned int good_sum;
	int odd_frame;			/* one that differed, waiting for another (0: none) */
	int desynced;			/* two differed, none between agreed: everything passed on from now */
	unsigned int alone;		/* differed once, the next agreed */
} SoSumFilter;

static inline void so_sum_filter(SoSumFilter *s, int have_ours, unsigned int ours, int *frame, unsigned int *sum)
{
	int f = *frame;
	if (s->desynced || f <= 0 || !have_ours)
		return;
	if (*sum == ours) {
		if (f >= s->good_frame) {
			s->good_frame = f;
			s->good_sum = *sum;
		}
		if (s->odd_frame != 0 && f > s->odd_frame) {
			s->alone++;
			s->odd_frame = 0;
		}
		return;
	}
	if (s->odd_frame != 0 && f > s->odd_frame) {
		s->desynced = 1;
		return;
	}
	if (s->odd_frame == 0)
		s->odd_frame = f;
	*frame = s->good_frame;
	*sum = s->good_sum;
}

#endif
