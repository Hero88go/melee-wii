#ifndef SO_PIECE_COMPARE_H
#define SO_PIECE_COMPARE_H
#include <stdint.h>
#include <string.h>

/* Inspect exactly the covered range. Partial edge pieces can end on
 * arbitrary bytes, and the snapshot may contain floating point NaNs. */
static inline int so_piece_differs(const void* a, const void* b, uint32_t length)
{
    typedef uint32_t Word __attribute__((may_alias));
    if (length != 512 || (((uintptr_t)a | (uintptr_t)b) & 3))
        return memcmp(a, b, length) != 0;
    const Word* p = a;
    const Word* q = b;
    for (unsigned i = 0; i < 128; i += 8) {
        if (((p[i] ^ q[i]) | (p[i+1] ^ q[i+1]) | (p[i+2] ^ q[i+2]) | (p[i+3] ^ q[i+3]) |
             (p[i+4] ^ q[i+4]) | (p[i+5] ^ q[i+5]) | (p[i+6] ^ q[i+6]) | (p[i+7] ^ q[i+7])) != 0)
            return 1;
    }
    return 0;
}
#endif
