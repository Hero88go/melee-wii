#include <assert.h>
#include <stdio.h>
#include "frame_budget.h"

int main(void)
{
    FrameBudget b = {0};
    uint32_t now = UINT32_MAX - 21;
    b.last = now;
    b.current.frame = 42;
    for (unsigned n = 0; n < 100000; ++n) {
        /* A phase already in progress when the interval begins. */
        unsigned prior = b.phase;
        budget_charge(&b, now += 100);
        assert(b.current.ticks[prior] == 100);
        b.current.wait = 2;
        for (unsigned j = 0; j < FB_PHASES; ++j) {
            b.phase = (j + n) % FB_PHASES;
            budget_charge(&b, now += j * 11111);
            assert(b.current.ticks[b.phase] == j * 11111 + (b.phase == prior ? 100 : 0));
        }
        unsigned phase = b.phase;
        budget_reset_interval(&b);
        assert(!b.current.wait && b.current.frame == 42 && b.phase == phase && b.last == now);
        for (unsigned j = 0; j < FB_PHASES; ++j)
            assert(!b.current.ticks[j]);
    }
    puts("100000 frame budget intervals passed");
}
