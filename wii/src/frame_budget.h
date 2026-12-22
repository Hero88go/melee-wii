#ifndef MELEE_FRAME_BUDGET_H
#define MELEE_FRAME_BUDGET_H
#include <stdint.h>
enum { FB_OTHER, FB_SAVE, FB_LOAD, FB_PAD, FB_LOCK, FB_HUD, FB_RETRACE, FB_PHASES };
/* Elapsed ticks, including any preemption. The VI callback splits a
 * running phase at the boundary. No per-frame I/O or allocation. */
typedef struct {
    uint32_t ticks[FB_PHASES], interval, frame, wait;
    uint32_t late; /* after the refresh it missed, until the game began its next frame */
} FrameSample;
typedef struct {
    FrameSample current;
    uint32_t last, phase;
} FrameBudget;
static inline void budget_charge(volatile FrameBudget* b, uint32_t now)
{
    b->current.ticks[b->phase] += now - b->last;
    b->last = now;
}
static inline void budget_reset_interval(volatile FrameBudget* b)
{
    for (unsigned i = 0; i < FB_PHASES; ++i)
        b->current.ticks[i] = 0;
    b->current.wait = 0;
}
void melee_frame_phase(unsigned phase, unsigned frame, unsigned wait);
const FrameSample* melee_frame_miss(unsigned i);
#endif
