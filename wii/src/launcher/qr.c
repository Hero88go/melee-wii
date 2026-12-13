/* A QR code of a short text (qr.h): byte mode, error correction L,
 * versions 1 to 5 (one block each), mask 0. For the YouGame sign-in's link,
 * so a phone opens it with the code filled in. */
#include "qr.h"

#include <string.h>

static const int TOTAL[6] = { 0, 26, 44, 70, 100, 134 }; /* codewords */
static const int EC[6] = { 0, 7, 10, 15, 20, 26 };        /* level L, one block */
static const int ALIGN[6] = { 0, 0, 18, 22, 26, 30 };     /* the one alignment pattern's centre */

static unsigned char s_exp[512], s_log[256];

static void gf_init(void)
{
    int x = 1;
    for (int i = 0; i < 255; i++) {
        s_exp[i] = (unsigned char) x;
        s_log[x] = (unsigned char) i;
        x <<= 1;
        if (x & 0x100) {
            x ^= 0x11D;
        }
    }
    for (int i = 255; i < 512; i++) {
        s_exp[i] = s_exp[i - 255];
    }
}

static unsigned char gf_mul(unsigned char a, unsigned char b)
{
    return a == 0 || b == 0 ? 0 : s_exp[s_log[a] + s_log[b]];
}

/* Reed-Solomon: n check bytes of data[0..len) into out */
static void rs(const unsigned char* data, int len, int n, unsigned char* out)
{
    unsigned char gen[32];
    memset(gen, 0, sizeof(gen));
    gen[0] = 1; /* gen[i]: x^i's coefficient, highest degree n */
    for (int i = 0; i < n; i++) {
        /* times (x + a^i) */
        for (int j = i + 1; j > 0; j--) {
            gen[j] = gen[j - 1] ^ gf_mul(gen[j], s_exp[i]);
        }
        gen[0] = gf_mul(gen[0], s_exp[i]);
    }
    memset(out, 0, (size_t) n);
    for (int i = 0; i < len; i++) {
        unsigned char f = data[i] ^ out[0];
        memmove(out, out + 1, (size_t) (n - 1));
        out[n - 1] = 0;
        for (int j = 0; j < n; j++) {
            out[j] ^= gf_mul(gen[n - 1 - j], f);
        }
    }
}

static unsigned char s_fixed[QR_MAX_SIZE][QR_MAX_SIZE]; /* function modules (not data) */

static void set(QrCode* q, int r, int c, int dark)
{
    if (r >= 0 && r < q->size && c >= 0 && c < q->size) {
        q->m[r][c] = (unsigned char) dark;
        s_fixed[r][c] = 1;
    }
}

static void finder(QrCode* q, int r0, int c0)
{
    for (int r = -1; r <= 7; r++) {
        for (int c = -1; c <= 7; c++) {
            int d = r < 0 || r > 6 || c < 0 || c > 6 ? 0
                    : (r == 0 || r == 6 || c == 0 || c == 6) ? 1
                    : (r >= 2 && r <= 4 && c >= 2 && c <= 4);
            set(q, r0 + r, c0 + c, d);
        }
    }
}

int qr_encode(QrCode* q, const char* text)
{
    int len = (int) strlen(text), v, size, nd, bit = 0;
    unsigned char code[134];
    gf_init();
    for (v = 1; v <= 5; v++) {
        if (len + 2 <= TOTAL[v] - EC[v]) { /* 4 + 8 bits of header, 4 of the end, fit in 2 bytes */
            break;
        }
    }
    if (v > 5) {
        return -1;
    }
    size = 17 + 4 * v;
    nd = TOTAL[v] - EC[v];
    q->size = size;
    memset(q->m, 0, sizeof(q->m));
    memset(s_fixed, 0, sizeof(s_fixed));

    /* the data: 0100, the length, the bytes, 0000, then 0xEC 0x11 ... */
    memset(code, 0, sizeof(code));
#define PUT(val, nbits) \
    for (int _i = (nbits) - 1; _i >= 0; _i--, bit++) \
        if (((val) >> _i) & 1) code[bit >> 3] |= (unsigned char) (0x80 >> (bit & 7));
    PUT(4, 4);
    PUT(len, 8);
    for (int i = 0; i < len; i++) {
        PUT((unsigned char) text[i], 8);
    }
    bit += 4;
    if (bit > nd * 8) {
        bit = nd * 8;
    }
#undef PUT
    for (int i = (bit + 7) / 8, k = 0; i < nd; i++, k++) {
        code[i] = k & 1 ? 0x11 : 0xEC;
    }
    rs(code, nd, EC[v], code + nd);

    /* the patterns */
    finder(q, 0, 0);
    finder(q, 0, size - 7);
    finder(q, size - 7, 0);
    for (int i = 8; i < size - 8; i++) {
        set(q, 6, i, i % 2 == 0);
        set(q, i, 6, i % 2 == 0);
    }
    if (ALIGN[v]) {
        for (int r = -2; r <= 2; r++) {
            for (int c = -2; c <= 2; c++) {
                int d = r == -2 || r == 2 || c == -2 || c == 2 || (r == 0 && c == 0);
                set(q, ALIGN[v] + r, ALIGN[v] + c, d);
            }
        }
    }
    set(q, size - 8, 8, 1); /* the dark module */
    /* the format's places, kept for below */
    for (int i = 0; i < 9; i++) {
        s_fixed[8][i] = s_fixed[i][8] = 1;
    }
    for (int i = 0; i < 8; i++) {
        s_fixed[8][size - 1 - i] = s_fixed[size - 1 - i][8] = 1;
    }

    /* the codewords, up and down two columns at a time from the right, mask 0 */
    {
        int k = 0, total_bits = TOTAL[v] * 8, up = 1;
        for (int right = size - 1; right >= 1; right -= 2) {
            if (right == 6) {
                right = 5;
            }
            for (int n = 0; n < size; n++) {
                int r = up ? size - 1 - n : n;
                for (int j = 0; j < 2; j++) {
                    int c = right - j, d = 0;
                    if (s_fixed[r][c]) {
                        continue;
                    }
                    if (k < total_bits) {
                        d = (code[k >> 3] >> (7 - (k & 7))) & 1;
                        k++;
                    }
                    if ((r + c) % 2 == 0) {
                        d ^= 1;
                    }
                    q->m[r][c] = (unsigned char) d;
                }
            }
            up = !up;
        }
    }

    /* the format: level L (01), mask 0 (000), BCH, XOR 0x5412 */
    {
        int data = 1 << 3, rem = data << 10;
        for (int i = 14; i >= 10; i--) {
            if (rem & (1 << i)) {
                rem ^= 0x537 << (i - 10);
            }
        }
        int fmt = ((data << 10) | rem) ^ 0x5412;
        /* bits 0..14, bit 14 first in reading order */
        for (int i = 0; i < 15; i++) {
            int b = (fmt >> i) & 1;
            /* around the top-left finder */
            if (i < 6) {
                q->m[i][8] = (unsigned char) b;
            } else if (i < 8) {
                q->m[i + 1][8] = (unsigned char) b;
            } else {
                q->m[8][14 - i + (i == 8 ? 1 : 0)] = (unsigned char) b;
            }
            /* the copy by the other two */
            if (i < 8) {
                q->m[8][size - 1 - i] = (unsigned char) b;
            } else {
                q->m[size - 15 + i][8] = (unsigned char) b;
            }
        }
        /* (i 8: column 7; i 9..14: columns 5..0) */
    }
    q->m[size - 8][8] = 1;
    return 0;
}
