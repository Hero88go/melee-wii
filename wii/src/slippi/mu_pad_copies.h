/* Input packets sent more than once, between Melee Unlocked builds that both say so (MU_BUILD caps5 0x40; the Wii build
 * has this same file). A lost packet's input used to come with the next frame's packet, 16.7 ms late: a wrong guess and a
 * rollback. While packets get lost, each one goes out again 2, 4 and 6 ms later. A connection that loses nothing sends each
 * once, as before.
 *
 * A copy ends in one byte more, 0xC0 + its number: the receiver can tell that it brought an input the first packet did
 * not (its ack then ends in the same byte), and when the first one was sent. */
#ifndef MU_PAD_COPIES_H
#define MU_PAD_COPIES_H
#include <stdint.h>

#define MU_PAD_COPY_MAX 3
#define MU_PAD_COPY_US 2000
#define MU_PAD_COPY_MARK 0xC0
#define MU_PAD_COPY_FIRST_FRAMES 30 /* a copy past these with no input before it is the last game's */
#define MU_PAD_COPY_START 600      /* packets: a connection begins with copies on for this long */
#define MU_PAD_COPY_HOLD 3600      /* and keeps them on for this long after a loss */
#define MU_PAD_COPY_HOLD_MAX 28800 /* twice as long each time a loss follows soon after they went off */

typedef struct {
    uint32_t sent;   /* packets so far */
    uint32_t off_at; /* on until then */
    uint32_t hold;
    uint8_t on;
} MuPadCopies;

static inline void mu_pad_copies_start(MuPadCopies* c)
{
    c->sent = 0;
    c->off_at = MU_PAD_COPY_START;
    c->hold = MU_PAD_COPY_HOLD;
    c->on = 1;
}

/* A new pad packet goes out: how many copies follow it */
static inline int mu_pad_copies_packet(MuPadCopies* c)
{
    c->sent++;
    if (c->on && (int32_t) (c->sent - c->off_at) >= 0) {
        c->on = 0;
    }
    return c->on ? MU_PAD_COPY_MAX : 0;
}

/* The other side's acks say a packet was lost: a frame nobody acked, or one that only a copy brought */
static inline void mu_pad_copies_lost(MuPadCopies* c)
{
    if (c->sent < 120) {
        return; /* a game's first frames go out together: nobody acks each of them */
    }
    if (!c->on) {
        c->on = 1;
        c->hold = c->hold < MU_PAD_COPY_HOLD_MAX / 2 ? c->hold * 2 : MU_PAD_COPY_HOLD_MAX;
    }
    c->off_at = c->sent + c->hold;
}

/* The number of a copy (1 up), 0 for a first packet: `extra` bytes follow the last whole pad (or the ack), `last` is the last */
static inline int mu_pad_copy_number(uint32_t extra, uint8_t last)
{
    int k = last - MU_PAD_COPY_MARK;
    return extra == 1 && k >= 1 && k <= MU_PAD_COPY_MAX ? k : 0;
}

#endif
