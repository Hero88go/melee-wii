#include "so_piece_compare.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    unsigned tests = 0;
    for (unsigned len = 1; len <= 512; ++len) {
        for (unsigned offset = 0; offset < 4; ++offset) {
            unsigned char* a = malloc(len + offset);
            unsigned char* b = malloc(len + offset);
            assert(a && b);
            for (unsigned i = 0; i < len + offset; ++i)
                a[i] = b[i] = (unsigned char)(i * 113 + len);
            if (offset)
                b[offset - 1] ^= 1;
            assert(!so_piece_differs(a + offset, b + offset, len));
            for (unsigned i = 0; i < len; ++i) {
                b[i + offset] ^= 128;
                assert(so_piece_differs(a + offset, b + offset, len));
                b[i + offset] ^= 128;
                ++tests;
            }
            free(a);
            free(b);
        }
    }
    printf("%u piece differences detected\n", tests);
}
