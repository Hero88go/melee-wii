#include <assert.h>
#include <stdio.h>
#include "match_pacing.h"

int main(void)
{
    MatchRetraces v = {0};
    uint32_t now = UINT32_MAX - 37;
    retrace_record(&v, now, UINT32_MAX);
    for (uint32_t i = 0; i < 100000; ++i)
        retrace_record(&v, now += 1013512 + (i & 1), i);
    assert(v.ticks == 101351250000ULL && !v.late && !v.empty && !v.multiple);
    assert(v.startup_ticks == 121621500ULL && v.short_intervals == 0);
    retrace_record(&v, now += 2027025, 99999);
    retrace_record(&v, now += 1013512, 99999);
    retrace_record(&v, now += 1013513, 100001);
    assert(v.late == 1 && v.empty == 2 && v.longest == 2 && v.multiple == 1 && !v.run);
    for (uint32_t ms = 7; ms <= 20; ms += 13) {
        MatchCadence c = {0};
        uint32_t t = UINT32_MAX - 5, limit = 60750 * ms;
        cadence_record(&c, t, limit);
        assert(!c.late && !c.worst && c.count == 1);
        cadence_record(&c, t += limit, limit);
        assert(!c.late && c.worst == limit);
        for (unsigned i = 1; i <= 100000; ++i) {
            cadence_record(&c, t += limit + (i % 2), limit);
            assert(c.late == (i + 1) / 2 && c.count == i + 2 && c.worst == limit + 1);
        }
    }
    puts("audio/video cadence boundary, start and 32-bit wrap checks passed");
}
