#ifndef SO_LANDED_H
#define SO_LANDED_H
#include "global.h"
#include <string.h>

typedef struct {
    u32 addr, len, serial;
} SoLanded;

/* Merge only completed bytes into the rollback image. Subtract before
 * clipping so neither endpoint addition can wrap. */
static inline int so_merge_landed(u8* image, const u8* live, u32 ea, u32 len,
                                const SoLanded* read, u32 serial)
{
    if (read->serial < serial || !read->len)
        return 0;
    u32 start = read->addr > ea ? read->addr - ea : 0;
    u32 skip = ea > read->addr ? ea - read->addr : 0;
    if (start >= len || skip >= read->len)
        return 0;
    u32 n = read->len - skip;
    if (n > len - start)
        n = len - start;
    memcpy(image + start, live + start, n);
    return 1;
}
#endif
