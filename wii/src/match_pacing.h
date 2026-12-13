/* Online diagnostics only. One producer per counter on the Wii CPU.
 * No allocations, logging, floating point or locks in either callback.
 * The Wii time base is 60.75 MHz. Delta arithmetic wraps at 32 bits. */
#ifndef MELEE_WII_MATCH_PACING_H
#define MELEE_WII_MATCH_PACING_H
#include <stdint.h>
typedef struct {
    uint32_t count, last, late, worst;
} MatchCadence;

/* Count the VI callback independently of game progress. The low time-base
 * word wraps in about 71 seconds. Only subtract adjacent readings. */
typedef struct {
    uint64_t ticks, startup_ticks;
    uint32_t samples, last, submitted, empty, multiple, run, longest, late;
    uint32_t short_intervals, startup_empty, startup_short, steady_late;
} MatchRetraces;

static inline void retrace_record(volatile MatchRetraces* v, uint32_t now, uint32_t submitted)
{
    if (v->samples) {
        uint32_t dt = now - v->last;
        uint32_t n = submitted - v->submitted;
        v->ticks += dt;
        if (dt > 60750u * 20)
            v->late++;
        if (dt < 60750u * 13)
            v->short_intervals++;
        if (n == 0) {
            v->empty++;
            v->run++;
            if (v->run > v->longest)
                v->longest = v->run;
        } else {
            v->run = 0;
            if (n > 1)
                v->multiple++;
        }
        if (v->samples == 120) {
            v->startup_ticks = v->ticks;
            v->startup_empty = v->empty;
            v->startup_short = v->short_intervals;
        } else if (v->samples > 120 && dt > 60750u * 20) {
            v->steady_late++;
        }
    }
    v->last = now;
    v->submitted = submitted;
    v->samples++;
}

static inline void cadence_record(volatile MatchCadence* c, uint32_t now, uint32_t threshold)
{
    uint32_t elapsed = now - c->last;
    if (c->count) {
        if (elapsed > threshold)
            c->late++;
        if (elapsed > c->worst)
            c->worst = elapsed;
    }
    c->last = now;
    c->count++;
}

extern volatile int melee_pacing_active;
extern volatile MatchCadence melee_audio_cadence;
static inline void cadence_sample(volatile MatchCadence* c, uint32_t threshold_ms)
{
    if (melee_pacing_active) {
        uint32_t tick;
        __asm__ volatile("mftb %0" : "=r"(tick));
        cadence_record(c, tick, 60750u * threshold_ms);
    }
}
#endif
