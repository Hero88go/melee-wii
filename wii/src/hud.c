/* Pictures over the game's frames, drawn into the frame buffer as the video
 * interface takes it (vi.c, VISetNextFrameBuffer): nothing in the game's own
 * drawing, its GX state or its memory changes for them, but for the name
 * tag's "P" letters, hidden under the DEV tag as Melee Unlocked hides them.
 *
 *  - The developers' DEV tag over their player (Melee Unlocked's
 *    mu_pro_tag_robot.c dev_tag_draw, owner 12-11: "in every game mode
 *    offline too"): online by the connect code matchmaking named, offline
 *    on the Wii's own account's first human player (slippi/so_wii.c).
 *  - The character select screen's egg (launcher/bailey.c's code: Up Up
 *    Down Down Left Right Left Right, then B A for Bailey or A B for
 *    Walter): a face bouncing around the screen for each.
 *  - The network panel (Settings, "Network overlay", off): the ping, the
 *    delay, the rollbacks and a ping graph in an online game's corner.
 *
 * The frame is handed over in the retrace interrupt: what is drawn there is
 * integer work on pictures made before, in the game's thread (the
 * interrupt must not touch the floating point registers the game's thread
 * has in use). */

#include <gccore.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "launcher/bailey.h"
#include "launcher/font.h"
#include "taunt_art.h"
#include "slippi/so_logsend.h"

#define BADGE_W 64
#define BADGE_H 24
#define PANEL_W 176
#define PANEL_H 62
#define FACE 64
#define FACES_MAX 16
#define GAP_RETRACES 90 /* a longer pause between two presses starts the code over */

typedef struct Vec {
    float x, y, z;
} Vec;

/* the game's */
void Player_LoadPlayerCoords(s32 slot, Vec* out);
Vec* lbVector_WorldToScreen(void* cobj, const Vec* in, Vec* out, int d);
s32 Player_GetPlayerSlotType(s32 slot);
int ifAll_IsHUDHidden(void);
u32 VIGetRetraceCount(void);
void OSReport(const char* fmt, ...);
/* slippi/so_wii.c */
int so_wii_player_badge(int slot, int first_human) __attribute__((weak));
int so_wii_net_overlay(void) __attribute__((weak));

#define NAMETAG_GOBJS 0x804A1EE0u /* ifnametag.c's un_804A1EE0: each port's tag */
#define NAMETAG_HIDDEN 0x804D6D6Cu /* un_804D6D6C: the tags hidden (a pause, the HUD off) */

static int s_fbw = 640, s_fbh = 480;
/* Settings' switches (slippi/so_wii.c): 1 the DEV tag, 2 the character select code, 4 the network panel.
 * Off, nothing here runs (the crash at a real Wii's game start, 12-11, came with this file) */
static volatile int s_hud_on;
static u8* s_panel_pix;
#define REPORT_W 360
#define REPORT_H 56
static u8* report_pixels;
static volatile unsigned report_request;
static volatile int report_visible;

void melee_wii_hud_enable(int mask)
{
    /* Never allocate in the online input path. Keep the panel optional. */
    if ((mask & 4) && !s_panel_pix) {
        s_panel_pix = memalign(32, PANEL_W * PANEL_H * 4);
        if (!s_panel_pix) {
            mask &= ~4;
            OSReport("Net overlay disabled: insufficient memory\n");
        }
    }
    if (!report_pixels)
        report_pixels = memalign(32, REPORT_W * REPORT_H * 4);
    s_hud_on = mask;
}

/* A picture: Y, U, V and alpha a pixel, drawn at (x, y) while `until` is
 * ahead of the retrace count */
typedef struct Sprite {
    u8* yuva;
    int w, h, x, y;
    volatile u32 until;
} Sprite;

/* (each picture's memory taken the first time it is needed, in the game's
 * thread: MEM2 is short on a real Wii, Seimy 12-11) */
static u8 s_badge_pix[4][BADGE_W * BADGE_H * 4] __attribute__((aligned(32)));
static Sprite s_badge[4];
static Sprite s_panel;
/* the emoji over a fighter that taunts, a slot each */
#define TAUNT_W 32
#define TAUNT_H 36
static u8 s_taunt_pix[4][TAUNT_W * TAUNT_H * 4] __attribute__((aligned(32)));
static Sprite s_taunt[4];
static u8* s_face_pix[2];
static volatile int s_face_wanted;
static int s_face_made;
static struct {
    int x, y, vx, vy, walter;
} s_faces[FACES_MAX];
static volatile int s_face_count;
static int s_face_next;
static volatile u32 s_css_until;

static int in_mem1(u32 a)
{
    return !(a & 3u) && a >= 0x80004000u && a <= 0x817fffd4u;
}

/* ---- colours ------------------------------------------------------------ */

static void yuv(u32 rgb, u8* out)
{
    int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    int y = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
    int u = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
    int v = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
    out[0] = (u8) (y < 0 ? 0 : y > 255 ? 255 : y);
    out[1] = (u8) (u < 0 ? 0 : u > 255 ? 255 : u);
    out[2] = (u8) (v < 0 ? 0 : v > 255 ? 255 : v);
}

/* a pixel of a picture: `rgb` over what is there at `a` */
static void put(u8* pix, int w, int h, int x, int y, u32 rgb, int a)
{
    u8 c[3], *p;
    int old;
    if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) {
        return;
    }
    if (a > 255) {
        a = 255;
    }
    p = pix + (y * w + x) * 4;
    yuv(rgb, c);
    old = p[3];
    if (old == 0) {
        p[0] = c[0];
        p[1] = c[1];
        p[2] = c[2];
        p[3] = (u8) a;
        return;
    }
    /* over a pixel already there: the mix, and the cover of both */
    for (int i = 0; i < 3; i++) {
        p[i] = (u8) (p[i] + (((int) c[i] - (int) p[i]) * a) / 255);
    }
    p[3] = (u8) (old + ((255 - old) * a) / 255);
}

/* ---- the frame buffer (the interrupt's part: integers only) ------------ */

/* The network panel mostly consists of the same background pixel.
 * Precompute its exact integer blend once on the game thread. Shared
 * chroma must still be blended twice, in the original pixel order. */
static u8 panel_mix[3][256];
static u32 panel_background;
static int panel_ready;
static void panel_prepare(const u8* bg)
{
    if (panel_ready)
        return;
    for (int c = 0; c < 3; ++c) {
        int alpha = c ? bg[3] >> 1 : bg[3];
        for (int i = 0; i < 256; ++i) {
            int v = i + ((bg[c] - i) * alpha) / 256;
            if (c)
                v += ((bg[c] - v) * alpha) / 256;
            panel_mix[c][i] = (u8)v;
        }
    }
    memcpy(&panel_background, bg, sizeof(panel_background));
    panel_ready = 1;
}

static inline u8 mix_channel(int dst, int src, int alpha)
{
    return (u8)(dst + ((src - dst) * alpha) / 256);
}

static void blit_panel(u32* fb, const Sprite* s)
{
    const u8* p = s->yuva;
    for (int y = 0; y < PANEL_H; y++) {
        u8* q = (u8*)fb + 2 * ((s->y + y) * s_fbw + s->x);
        for (int x = 0; x < PANEL_W; x += 2, p += 8, q += 4) {
            int a = p[3], b = p[7];
            /* A low-coverage pixel can change colour without changing
             * the rounded alpha. Match both full pixels. */
            u32 left, right;
            memcpy(&left, p, sizeof(left));
            memcpy(&right, p + 4, sizeof(right));
            if (left == panel_background && right == panel_background) {
                q[0] = panel_mix[0][q[0]];
                q[1] = panel_mix[1][q[1]];
                q[2] = panel_mix[0][q[2]];
                q[3] = panel_mix[2][q[3]];
            } else {
                q[0] = mix_channel(q[0], p[0], a);
                q[2] = mix_channel(q[2], p[4], b);
                q[1] = mix_channel(mix_channel(q[1], p[1], a >> 1), p[5], b >> 1);
                q[3] = mix_channel(mix_channel(q[3], p[2], a >> 1), p[6], b >> 1);
            }
        }
    }
}

static void blit(u32* fb, const Sprite* s)
{
    if (s == &s_panel && panel_ready && s->w == PANEL_W && s->h == PANEL_H &&
        s->x >= 0 && !(s->x & 1) && s->x <= s_fbw - PANEL_W &&
        s->y >= 0 && s->y <= s_fbh - PANEL_H) {
        blit_panel(fb, s);
        return;
    }
    const u8* src = s->yuva;
    int x0 = s->x, y0 = s->y;
    for (int yy = 0; yy < s->h; yy++) {
        int py = y0 + yy;
        if (py < 0 || py >= s_fbh) {
            continue;
        }
        u8* row = (u8*) (fb + py * (s_fbw / 2));
        for (int xx = 0; xx < s->w; xx++) {
            const u8* p = src + (yy * s->w + xx) * 4;
            int px = x0 + xx, a = p[3], a2;
            u8* q;
            if (a == 0 || px < 0 || px >= s_fbw) {
                continue;
            }
            q = row + (px >> 1) * 4;
            /* Y U Y V: this pixel's Y, the pair's colour at half the cover */
            if (px & 1) {
                q[2] = (u8) (q[2] + (((int) p[0] - (int) q[2]) * a) / 256);
            } else {
                q[0] = (u8) (q[0] + (((int) p[0] - (int) q[0]) * a) / 256);
            }
            a2 = a >> 1;
            q[1] = (u8) (q[1] + (((int) p[1] - (int) q[1]) * a2) / 256);
            q[3] = (u8) (q[3] + (((int) p[2] - (int) q[3]) * a2) / 256);
        }
    }
}

/* Only touch cache lines containing the visible part of a sprite.
 * Invalidate every rectangle before drawing any, so an overlapping
 * panel cannot discard previously drawn tags. Flush once at the end. */
static void sprite_cache(u32* fb, const Sprite* s, int flush)
{
    int x0 = s->x < 0 ? 0 : s->x;
    int x1 = s->x + s->w > s_fbw ? s_fbw : s->x + s->w;
    int y0 = s->y < 0 ? 0 : s->y;
    int y1 = s->y + s->h > s_fbh ? s_fbh : s->y + s->h;
    if (x0 >= x1 || y0 >= y1)
        return;
    for (int y = y0; y < y1; ++y) {
        u32 row = (u32)fb + (u32)y * s_fbw * 2;
        u32 start = (row + 2 * x0) & ~31u;
        u32 end = (row + 2 * x1 + 31u) & ~31u;
        if (flush)
            DCFlushRangeNoSync((void*)start, end - start);
        else
            DCInvalidateRange((void*)start, end - start);
    }
}

static int live(const Sprite* s, u32 now)
{
    return s->yuva != NULL && (s32) (s->until - now) > 0;
}

/* NTSC 1.02 gmpause.c PauseData, slot is 99 outside pause.
 * Ignore the hidden camera overlay and uninitialised scene data. */
static int pause_owner(void)
{
    if (!report_pixels) return -1;
    int slot = *(volatile s32*)0x80479B24u;
    if ((unsigned)slot >= 4) return -1;
    u32 obj = *(volatile u32*)0x80479B10u;
    return in_mem1(obj) && !(*(volatile u32*)(obj + 0x14) & 16) ? slot : -1;
}
static Sprite report;
static void draw_report(void);
void melee_wii_hud_paint(void* frame)
{
    int paused = pause_owner() >= 0;
    if (!paused) report_visible = 0;
    if (!paused && s_hud_on == 0) {
        return;
    }
    u32 now = VIGetRetraceCount(), a = (u32) frame;
    Sprite faces[FACES_MAX];
    const Sprite* active[FACES_MAX + 10];
    int nfaces = 0, count = 0;
    u32* fb;
    if (!a || (a & 31u) || (a >= 0x14000000u && a < 0x80000000u)) {
        return;
    }
    if (a < 0x80000000u) {
        a |= 0x80000000u; /* (a physical address: its cached view) */
    }
    a &= ~0x40000000u;
    const u32 bytes = (u32) s_fbw * s_fbh * 2;
    if (!((a >= 0x80004000u && a <= 0x81800000u - bytes) ||
          (a >= 0x90000000u && a <= 0x94000000u - bytes))) {
        return;
    }
    fb = (u32*) a;
    if ((s32) (s_css_until - now) > 0 && s_face_made) {
        int n = s_face_count;
        for (int i = 0; i < n && i < FACES_MAX; i++) {
            Sprite* f = &faces[nfaces++];
            f->yuva = s_face_pix[s_faces[i].walter ? 1 : 0];
            f->w = f->h = FACE;
            f->x = s_faces[i].x;
            f->y = s_faces[i].y;
            active[count++] = f;
        }
    }
    for (int i = 0; i < 4; i++)
        if (live(&s_badge[i], now))
            active[count++] = &s_badge[i];
    for (int i = 0; i < 4; i++)
        if (live(&s_taunt[i], now))
            active[count++] = &s_taunt[i];
    if (live(&s_panel, now))
        active[count++] = &s_panel;
    if (paused) {
        draw_report();
        active[count++] = &report;
    }
    if (!count)
        return;
    for (int i = 0; i < count; ++i)
        sprite_cache(fb, active[i], 0);
    if (paused) {
        /* Texture-only XFB emulation fills RAM with a dummy colour. Writing
         * a sprite there replaces the entire displayed frame with purple.
         * Require actual image detail before drawing or accepting input. */
        if (report.x < 0 || report.y < 0) { report_visible = 0; return; }
        int detail = 0;
        for (int y = s_fbh / 4; y < 3 * s_fbh / 4 && !detail; y += 32) {
            const volatile u32 *row = fb + y * s_fbw / 2;
            for (int i = 0; i + 8 <= s_fbw / 2; i += 32) {
                DCInvalidateRange((void*)(row + i), 32);
                if (row[i] != row[0]) { detail = 1; break; }
            }
        }
        if (!detail) { report_visible = 0; return; }
        report_visible = 1;
    }
    for (int i = 0; i < count; ++i)
        blit(fb, active[i]);
    for (int i = 0; i < count; ++i)
        sprite_cache(fb, active[i], 1);
    __asm__ volatile("sync" ::: "memory");
}

void melee_wii_hud_mode(int fb_width, int xfb_height)
{
    if (fb_width >= 320 && fb_width <= 720 && xfb_height >= 200 && xfb_height <= 576) {
        s_fbw = fb_width & ~1;
        s_fbh = xfb_height;
    }
}

/* ---- the DEV tag (the game's thread) ------------------------------------ */

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static int in_box(float x, float y, float x0, float y0, float x1, float y1, float r)
{
    float dx, dy;
    if (x < x0 || x > x1 || y < y0 || y > y1) {
        return 0;
    }
    dx = x < x0 + r ? x0 + r - x : x > x1 - r ? x - (x1 - r) : 0.0f;
    dy = y < y0 + r ? y0 + r - y : y > y1 - r ? y - (y1 - r) : 0.0f;
    return dx * dx + dy * dy <= r * r;
}

static float seg_dist2(float x, float y, float ax, float ay, float bx, float by)
{
    const float vx = bx - ax, vy = by - ay;
    float t = clampf(((x - ax) * vx + (y - ay) * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
    return (x - ax - t * vx) * (x - ax - t * vx) + (y - ay - t * vy) * (y - ay - t * vy);
}

/* 1 inside the letter (Melee Unlocked's dev_at), at a point in letter units (-6..6, y down) */
/* GOAT in the same coordinate space as the DEV glyphs. */
static int extra_at(int n, float x, float y)
{
    static const u8 mask[4][7] = {
        {14,17,16,23,17,17,14}, {14,17,17,17,17,17,14},
        {14,17,17,31,17,17,17}, {31,4,4,4,4,4,4}
    };
    if ((unsigned)n >= 4 || x < -4 || x >= 4 || y < -5.25f || y >= 5.25f)
        return 0;
    unsigned row = (unsigned)((y + 5.25f) / 1.5f);
    unsigned col = (unsigned)((x + 4.0f) / 1.6f);
    return row < 7 && col < 5 && (mask[n][row] & (16u >> col));
}

static int dev_at(int letter, float x, float y)
{
    if(letter>=3)return extra_at(letter-3,x,y);
    if (letter == 0) {
        return (in_box(x, y, -4.2f, -5.2f, 4.2f, 5.2f, 3.6f) || in_box(x, y, -4.2f, -5.2f, 0.0f, 5.2f, 0.0f)) &&
               !(in_box(x, y, -1.9f, -3.0f, 2.0f, 3.0f, 1.6f) || in_box(x, y, -1.9f, -3.0f, 0.0f, 3.0f, 0.0f));
    }
    if (letter == 1) {
        return in_box(x, y, -4.2f, -5.2f, -1.9f, 5.2f, 0.3f) || in_box(x, y, -4.2f, -5.2f, 4.0f, -3.0f, 0.3f) ||
               in_box(x, y, -4.2f, -1.1f, 2.8f, 1.1f, 0.3f) || in_box(x, y, -4.2f, 3.0f, 4.0f, 5.2f, 0.3f);
    }
    return seg_dist2(x, y, -3.6f, -4.6f, 0.0f, 4.6f) <= 1.25f * 1.25f ||
           seg_dist2(x, y, 3.6f, -4.6f, 0.0f, 4.6f) <= 1.25f * 1.25f;
}

static int heart_at(float x, float y)
{
    const float u = x / 4.2f, v = -(y - 0.6f) / 4.2f;
    const float s = u * u + v * v - 1.0f;
    return s * s * s - u * u * v * v * v <= 0.0f;
}

static int gear_at(float x, float y)
{
    const float r = sqrtf(x * x + y * y);
    float a, tooth;
    if (r < 1.7f || r > 5.6f) {
        return 0;
    }
    if (r <= 4.2f) {
        return 1;
    }
    a = atan2f(y, x) * 8.0f / 6.2831853f;
    tooth = a - floorf(a);
    return tooth > 0.25f && tooth < 0.75f;
}

static u32 mix(u32 a, u32 b, float k)
{
    u32 out = 0;
    for (int sh = 16; sh >= 0; sh -= 8) {
        const float ca = (float) ((a >> sh) & 255), cb = (float) ((b >> sh) & 255);
        out |= (u32) (ca + (cb - ca) * k + 0.5f) << sh;
    }
    return out;
}

static u32 band_at(const u32* cols, float u)
{
    float f;
    int i;
    u -= floorf(u);
    f = u * 8.0f;
    i = (int) f;
    return mix(cols[i & 7], cols[(i + 1) & 7], f - (float) i);
}

/* A shape into a picture: `at` in its units (-6..6) over a box `half` pixels
 * a side from (cx, cy), turned by `angle`, 4x4 samples a pixel */
static void shape(u8* pix, int w, int h, float cx, float cy, float half, float angle, int letter,
                  int (*at)(float, float), u32 rgb, int alpha)
{
    const float c = cosf(angle), s = sinf(angle);
    int x0 = (int) floorf(cx - half * 1.42f), x1 = (int) ceilf(cx + half * 1.42f);
    int y0 = (int) floorf(cy - half * 1.42f), y1 = (int) ceilf(cy + half * 1.42f);
    for (int py = y0; py <= y1; py++) {
        for (int px = x0; px <= x1; px++) {
            int n = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    float dx = ((float) px + ((float) sx + 0.5f) / 4.0f - cx) / half * 6.0f;
                    float dy = ((float) py + ((float) sy + 0.5f) / 4.0f - cy) / half * 6.0f;
                    float ux = dx * c + dy * s, uy = -dx * s + dy * c;
                    if (ux < -6.0f || ux > 6.0f || uy < -6.0f || uy > 6.0f) {
                        continue;
                    }
                    n += at != NULL ? at(ux, uy) : dev_at(letter, ux, uy);
                }
            }
            if (n) {
                put(pix, w, h, px, py, rgb, n * alpha / 16);
            }
        }
    }
}

static u32 s_dev_frame, s_last_tag;
static int s_gear_on;

/* The tag, as Melee Unlocked draws it without its plate (owner 12-06): DEV in
 * a band of colours drifting across the letters; his with a turning gear in
 * about one match in ten, hers with a beating heart. Made 1.5 times Melee
 * Unlocked's size: a TV's 480 lines, not a PC's. */
static void badge_make(int slot, float x, float y, int style)
{
    static const u32 base[8] = { 0x7B4FD0, 0xA855FF, 0xFF5FD2, 0x5BC0FF, 0xA855FF, 0x7B4FD0, 0xA855FF, 0x7B4FD0 };
    static const u32 hers[8] = { 0x8B5CF6, 0xA855FF, 0xD27BFF, 0xFF8FD0, 0xD27BFF, 0xA855FF, 0x8B5CF6, 0x8B5CF6 };
    static const unsigned gold[8] = { 0x7B4FD0, 0xA17BFF, 0xFF5FD2, 0xFFC371, 0xFFE08A, 0xA17BFF, 0x7B4FD0, 0x7B4FD0 };
    static const unsigned soft[8] = { 0xF07C86, 0xFFCE8C, 0xF5F38E, 0x83E8B4, 0x7FCBFF, 0xB497FF, 0xFF7FDB, 0xF07C86 };

    static const u32 rainbow[8]={0xff4040,0xffac31,0xffef50,0x50ff82,0x3dd8ff,0x8777ff,0xff66e0,0xff4040};
    u32 animated[8];
    const float t = (float)s_dev_frame / 60.0f;
    const int letters=style == 4 ? 4 : 3;
    if(style==1){
        u32 *cols=animated;
        int i;
        const unsigned win = (unsigned) (t / 45.0f);
        unsigned long long hsh = (unsigned long long) win * 0x9E3779B97F4A7C15ull;
        const float in_win = t - (float) win * 45.0f;
        const unsigned* alt;
        float k = 0.0f;
        hsh ^= hsh >> 29; hsh *= 0xBF58476D1CE4E5B9ull; hsh ^= hsh >> 32;
        alt = hsh % 3 == 0 ? gold : hsh % 3 == 1 ? soft : base;
        if (hsh % 4 != 3 && in_win >= 37.0f)
            k = in_win < 38.5f ? (in_win - 37.0f) / 1.5f : in_win > 43.5f ? (45.0f - in_win) / 1.5f : 1.0f;
        for (i = 0; i < 8; i++) cols[i] = mix(base[i], alt[i], k);

    }
    const u32 *cols=style==1?animated:style==2?hers:rainbow;
    const float k=1.0f;

    const float side = 24.0f / 3.0f * 1.08f * 0.78f * k;
    const float h = side * 1.18f, lead = style == 2 || (style == 1 && s_gear_on) ? h * 0.72f : 0.0f, pad = h * 0.22f;
    const float w = lead + letters * side * 0.86f + pad * 2.0f;
    const float sx = (float) s_fbw / 640.0f, sy = (float) s_fbh / 480.0f;
    const float left_px = x * sx - w * 0.5f, cy_px = (y - 28.0f) * sy;
    if ((unsigned)slot >= 4 || (style != 1 && style != 2 && style != 4) ||
        !(x >= -80 && x <= 720 && y >= -80 && y <= 560))
        return;
    u8* pix = s_badge_pix[slot];
    Sprite* sp = &s_badge[slot];
    const float ox = floorf(left_px) - 2.0f, oy = floorf(cy_px) - (float) (BADGE_H / 2);
    sp->until = 0;
    __asm__ volatile("" ::: "memory");
    memset(pix, 0, BADGE_W * BADGE_H * 4);
    /* (in the picture: from its corner) */
    const float l = left_px - ox, cy = cy_px - oy;
    for (int pass = style<=2?1:0; pass < 2; pass++) {
        /* a dark shadow down and right first, as the tags' own letters have */
        const float d = pass == 0 ? 1.0f : 0.0f;
        const int alpha = pass == 0 ? 150 : 255;
        if (style == 2) {
            const float ph = t / 1.4f - floorf(t / 1.4f);
            const float beat = ph < 0.15f ? 1 + 0.25f * ph / 0.15f
                               : ph < 0.30f ? 1.25f - 0.25f * (ph - 0.15f) / 0.15f
                               : ph < 0.45f ? 1 + 0.15f * (ph - 0.30f) / 0.15f
                               : ph < 0.60f ? 1.15f - 0.15f * (ph - 0.45f) / 0.15f
                                            : 1.0f;
            shape(pix, BADGE_W, BADGE_H, l + h * 0.48f + d, cy + d, h * 0.42f * beat * 0.95f, 0.0f, 0, heart_at,
                  pass == 0 ? 0x1B1424 : 0xFF8FD0, alpha);
        } else if (style==1 && s_gear_on) {
            shape(pix, BADGE_W, BADGE_H, l + h * 0.48f + d, cy + d, h * 0.39f, t / 2.4f * 6.2831853f, 0, gear_at,
                  pass == 0 ? 0x1B1424 : band_at(cols, 0.05f - t / 4.0f), alpha);
        }
        for (int letter = 0; letter < letters; letter++) {
            const float at = lead + pad + side * 0.43f + (float) letter * side * 0.86f;
            const u32 c = band_at(cols, at / w * 0.5f - t / (style == 2 ? 5.0f : 4.0f));
            shape(pix, BADGE_W, BADGE_H, l + at + d, cy + d, side * 0.5f, 0.0f, letter + (style == 4 ? 3 : 0), NULL,
                  pass == 0 ? 0x1B1424 : c, alpha);
        }
    }
    sp->yuva = pix;
    sp->w = BADGE_W;
    sp->h = BADGE_H;
    sp->x = (int) ox;
    sp->y = (int) oy;
    __asm__ volatile("" ::: "memory");
    sp->until = VIGetRetraceCount() + 3;
}

/* The tag's "P" letters and their backing (the model's mesh's first part, and
 * those after the arrow): hidden under DEV, through the parts' own flags,
 * which the game never sets (Melee Unlocked's dev tag, 11-30 probe) */
static void hide_letters(int slot)
{
    u32 gobj = ((const u32*) NAMETAG_GOBJS)[slot], jobj, child, mesh, part;
    if (!in_mem1(gobj) || !in_mem1(jobj = *(u32*) (gobj + 0x28)) || !in_mem1(child = *(u32*) (jobj + 0x10)) ||
        !in_mem1(mesh = *(u32*) (child + 0x18)) || !in_mem1(part = *(u32*) (mesh + 0x4))) {
        return;
    }
    *(u32*) (mesh + 0x14) |= 1;
    /* Never follow a cyclic list indefinitely in the per-frame hook. */
    unsigned remaining = 16;
    for (part = *(u32*) (part + 0x4); in_mem1(part) && remaining; part = *(u32*) (part + 0x4), --remaining) {
        *(u32*) (part + 0x14) |= 1;
    }
}

static int s_tag_slot = -1;

static int first_human(void)
{
    for (int i = 0; i < 4; i++) {
        if (Player_GetPlayerSlotType(i) == 0) {
            return i;
        }
    }
    return -1;
}

/* (orig_image.py --redirect, in the tags' per-frame step, fn_802FCC44: these
 * two calls run only while the port's tag shows) */
void melee_wii_tag_coords(s32 slot, Vec* out)
{
    Player_LoadPlayerCoords(slot, out);
    s_tag_slot = -1;
    if ((s_hud_on & 1) && slot >= 0 && slot < 4 && so_wii_player_badge != NULL &&
        so_wii_player_badge(slot, slot == first_human()) > 0) {
        s_tag_slot = slot;
        hide_letters(slot);
    }
}

Vec* melee_wii_tag_screen(void* cobj, const Vec* in, Vec* out, int d)
{
    Vec* r = lbVector_WorldToScreen(cobj, in, out, d);
    int slot = s_tag_slot;
    s_tag_slot = -1;
    if (slot >= 0 && *(const volatile u8*) NAMETAG_HIDDEN == 0 && (ifAll_IsHUDHidden() & 0xFF) == 0) {
        u32 now = VIGetRetraceCount();
        if (now - s_last_tag > 60) {
            /* a new match's tags: his gear's roll, as Melee Unlocked's */
            u32 tb, h;
            __asm__ volatile("mftb %0" : "=r"(tb));
            h = tb * 2654435761u;
            h ^= h >> 15;
            s_gear_on = h % 10 == 0;
        }
        if (now != s_last_tag) {
            s_dev_frame++;
        }
        s_last_tag = now;
        badge_make(slot, out->x, out->y, so_wii_player_badge(slot, slot == first_human()));
    }
    return r;
}

/* ---- the network panel (the game's thread) ------------------------------ */

static const FontGlyph* glyph(const Font* f, unsigned code)
{
    for (int i = 0; i < f->count; i++) {
        if (f->glyphs[i].code == code) {
            return &f->glyphs[i];
        }
    }
    return NULL;
}

static void text(u8* pix, int w, int h, int x, int y, u32 rgb, const char* s)
{
    const Font* f = &font_small;
    for (; *s; s++) {
        const FontGlyph* g = glyph(f, (unsigned char) *s);
        if (g == NULL) {
            continue;
        }
        const u8* bits = f->data + g->offset;
        for (int gy = 0; gy < g->h; gy++) {
            for (int gx = 0; gx < g->w; gx++) {
                int a = bits[gy * g->w + gx];
                if (a) {
                    put(pix, w, h, x + g->left + gx + 1, y + g->top + gy + 1, 0x000000, a * 3 / 5);
                    put(pix, w, h, x + g->left + gx, y + g->top + gy, rgb, a);
                }
            }
        }
        x += g->advance;
    }
}

static volatile int holding;
/* Integer-only drawing. The VI callback must not use the game's FPU.
 * Render the panel only when the copy changes. During a hold, update just
 * the small meter. All geometry below is inside the 360 x 56 sprite. */
static void report_box(int x, int y, int w, int h, int r, u32 rgb, u8 alpha)
{
    u8 c[4];
    yuv(rgb, c);
    c[3] = alpha;
    for (int j = 0; j < h; ++j) {
        int dy = j < r ? r - j : j >= h - r ? j + 1 - h + r : 0;
        int inset = 0;
        while (inset < r && (r-inset)*(r-inset) + dy*dy > r*r)
            ++inset;
        u8 *dst = report_pixels + 4*((j+y)*REPORT_W + x + inset);
        for (int i = inset; i < w-inset; ++i, dst += 4)
            memcpy(dst, c, 4);
    }
}
static void draw_report(void)
{
    static const char *last;
    static int prev = -1;
    int ticks = holding;
    const char *status = ticks ? NULL : so_logsend_status();
    const char *msg = status ? status : "Hold X for 1 second to send logs";
    report = (Sprite){report_pixels, REPORT_W, REPORT_H,
        ((s_fbw - REPORT_W) / 2) & ~1, s_fbh - REPORT_H - 33, 1};
    if (last != msg) {
        last = msg;
        prev = -1;
        memset(report_pixels, 0, REPORT_W * REPORT_H * 4);
        report_box(0, 0, 360, 56, 22, 0x08101E, 215);
        report_box(1, 1, 358, 53, 21, 0xE0F3FC, 235);
        report_box(3, 3, 354, 49, 19, 0x101F36, 236);
        report_box(10, 8, 39, 39, 19, 0x060F1E, 255);
        report_box(11, 8, 37, 37, 18, 0x849CB3, 255);
        report_box(12, 8, 35, 34, 17, 0xE9F4FC, 255);
        report_box(16, 10, 27, 13, 6, 0xFFFFFF, 255);
        /* The X cap, always visible. */
        for (int i = 0; i < 16; ++i) {
            report_box(21+i, 17+i, 4, 1, 0, 0x152A44, 255);
            report_box(36-i, 17+i, 4, 1, 0, 0x152A44, 255);
        }
        text(report_pixels, REPORT_W, REPORT_H, 60, 6, 0xFFFFFF, msg);
        text(report_pixels, REPORT_W, REPORT_H, 60, 24, 0xACDFFC,
             status ? "Hold X for 1 second to send logs" : "Help Hero or Seimy fix the bugs.");
    }
    if (prev != ticks) {
        prev = ticks;
        report_box(60, 44, 276, 4, 1, 0x48637F, 255);
        if (ticks > 0)
            report_box(60, 44, 276*ticks/60, 4, 1, 0x68F3DD, 255);
    }
}

/* PAD and VI can be interrupts. Consume on the system watch thread. */
void melee_wii_report_poll(void)
{
    if (__atomic_load_n(&report_request, __ATOMIC_ACQUIRE) &&
        __atomic_exchange_n(&report_request, 0, __ATOMIC_ACQ_REL))
        so_logsend_manual();
}

#define GRAPH 160
static u16 s_ping_ms[GRAPH];
static u8 s_mark[GRAPH]; /* 1 a rollback that frame, 2 a wait */
static int s_graph_at;
static u32 s_last_loads, s_last_waits, s_rollbacks;
static s32 s_last_frame = -999;

/* ---- taunt emojis (the game's thread) ----------------------------------- */

void* Player_GetEntity(s32 slot);
float Player_800360D8(s32 slot);
void* Camera_80030A50(void);

#define TAUNT_RIGHT 264 /* ftCommon's AppealSR and AppealSL */
#define TAUNT_LEFT 265
#define TAUNT_FRAMES 180
#define TAUNT_HELD 4 /* seen this many frames: a rollback's wrong guess never shows one */

static u32 s_taunt_rand = 0x789123;
static u8 s_taunt_seen[4], s_taunt_left[4];
static s32 s_taunt_frame = -999;

static int taunting(int slot)
{
    u32 gobj = (u32) Player_GetEntity(slot), fp;
    if (!in_mem1(gobj) || !in_mem1(fp = *(const u32*) (gobj + 0x2C))) {
        return 0;
    }
    s32 state = *(const s32*) (fp + 0x10);
    return state == TAUNT_RIGHT || state == TAUNT_LEFT;
}

/* the emoji in its bubble: a rounded plate with a point under it */
static void taunt_make(int slot)
{
    u8* pix = s_taunt_pix[slot];
    const u8* art;
    s_taunt_rand = s_taunt_rand * 1664525u + 1013904223u + VIGetRetraceCount();
    art = TAUNT_YUVA[(s_taunt_rand >> 9) % TAUNT_ICONS];
    s_taunt[slot].until = 0;
    __asm__ volatile("" ::: "memory");
    memset(pix, 0, sizeof(s_taunt_pix[slot]));
    for (int y = 0; y < 31; y++) {
        int cut = y < 4 ? 4 - y : y > 26 ? y - 26 : 0;
        for (int x = cut; x < TAUNT_W - cut; x++) {
            int edge = y == 0 || y == 30 || x == cut || x == TAUNT_W - 1 - cut;
            put(pix, TAUNT_W, TAUNT_H, x, y, edge ? 0xFFFFFF : 0x14223C, edge ? 255 : 215);
        }
    }
    for (int y = 0; y < 5; y++) {
        for (int x = y - 5; x <= 4 - y; x++) {
            put(pix, TAUNT_W, TAUNT_H, TAUNT_W / 2 + x, 31 + y, 0xFFFFFF, 255);
        }
    }
    for (int y = 0; y < 24; y++) {
        for (int x = 0; x < 24; x++) {
            const u8* p = art + (y * 24 + x) * 4;
            u8* q = pix + ((y + 3) * TAUNT_W + x + 4) * 4;
            if (p[3] > 127) {
                memcpy(q, p, 3);
                q[3] = 255;
            }
        }
    }
    s_taunt[slot].yuva = pix;
    s_taunt[slot].w = TAUNT_W;
    s_taunt[slot].h = TAUNT_H;
}

static void taunt_frame(s32 frame)
{
    if (frame < s_taunt_frame - 15 || frame > s_taunt_frame + 120) {
        memset(s_taunt_seen, 0, sizeof(s_taunt_seen)); /* another game */
        memset(s_taunt_left, 0, sizeof(s_taunt_left));
    } else if (frame <= s_taunt_frame) {
        return; /* (a rollback's frames again) */
    }
    s_taunt_frame = frame;
    for (int i = 0; i < 4; i++) {
        Vec at, on;
        void* camera;
        if (Player_GetPlayerSlotType(i) == 3) { /* nobody there */
            continue;
        }
        if (!taunting(i)) {
            s_taunt_seen[i] = 0;
        } else if (s_taunt_seen[i] < TAUNT_HELD && ++s_taunt_seen[i] == TAUNT_HELD) {
            taunt_make(i);
            s_taunt_left[i] = TAUNT_FRAMES;
        }
        if (s_taunt_left[i] == 0) {
            continue;
        }
        s_taunt_left[i]--;
        camera = Camera_80030A50();
        if (!in_mem1((u32) camera) || !in_mem1(*(const u32*) ((u32) camera + 0x28)) ||
            (ifAll_IsHUDHidden() & 0xFF) != 0 || !in_mem1((u32) Player_GetEntity(i))) {
            continue;
        }
        Player_LoadPlayerCoords(i, &at);
        at.y += Player_800360D8(i);
        lbVector_WorldToScreen(*(void**) ((u32) camera + 0x28), &at, &on, 0);
        if (!(on.x > 0.0f && on.x < 640.0f && on.y > 0.0f && on.y < 480.0f)) {
            continue; /* (off the screen, or not a number) */
        }
        {
            int x = ((int) (on.x * (float) s_fbw / 640.0f) - TAUNT_W / 2) & ~1;
            int y = (int) (on.y * (float) s_fbh / 480.0f) - TAUNT_H - 26;
            s_taunt[i].x = x < 0 ? 0 : x > s_fbw - TAUNT_W ? s_fbw - TAUNT_W : x;
            s_taunt[i].y = y < 0 ? 0 : y;
            __asm__ volatile("" ::: "memory");
            s_taunt[i].until = VIGetRetraceCount() + 3;
        }
    }
}

void melee_wii_hud_net(s32 frame, u32 ping_us, u32 delay, u32 loads, u32 waited)
{
    if (s_hud_on & 8) {
        taunt_frame(frame);
    }
    if (!(s_hud_on & 4)) {
        return;
    }
    u32 ping = ping_us >= 999000 ? 999 : (ping_us + 500) / 1000;
    int fresh = loads < s_last_loads || waited < s_last_waits ||
                (frame < s_last_frame && (u32) s_last_frame - (u32) frame > 15) ||
                (frame > s_last_frame && (u32) frame - (u32) s_last_frame > 120);
    if (so_wii_net_overlay == NULL || !so_wii_net_overlay()) {
        return;
    }
    if (!fresh && frame <= s_last_frame) {
        return; /* (a rollback's frames again) */
    }
    if (fresh) {
        memset(s_ping_ms, 0, sizeof(s_ping_ms));
        memset(s_mark, 0, sizeof(s_mark));
        s_last_loads = loads;
        s_last_waits = waited;
        s_rollbacks = 0;
    }
    s_last_frame = frame;
    s_graph_at = (s_graph_at + 1) % GRAPH;
    s_ping_ms[s_graph_at] = (u16) (ping > 999 ? 999 : ping);
    s_mark[s_graph_at] = loads != s_last_loads ? 1 : waited != s_last_waits ? 2 : 0;
    s_rollbacks += loads - s_last_loads;
    s_last_loads = loads;
    s_last_waits = waited;
    if (frame % 8 == 0 || fresh) {
        char line[24];
        u8* pix = s_panel_pix;
        const u32 ping_col = ping < 60 ? 0x7CFC8A : ping < 120 ? 0xFFE066 : 0xFF6B6B;
        /* VI can interrupt this draw. Publish only the complete panel. */
        s_panel.until = 0;
        __asm__ volatile("" ::: "memory");
        u8 bg[4];
        yuv(0x0A0D18, bg);
        bg[3] = 170;
        panel_prepare(bg);
        for (int i = 0; i < PANEL_W * PANEL_H; i++)
            memcpy(pix + i * 4, bg, 4);
        snprintf(line, sizeof(line), "%u ms", (unsigned) ping);
        text(pix, PANEL_W, PANEL_H, 6, 2, ping_col, line);
        snprintf(line, sizeof(line), "Delay %u", (unsigned) (delay > 99 ? 99 : delay));
        text(pix, PANEL_W, PANEL_H, 90, 2, 0xFFFFFF, line);
        snprintf(line, sizeof(line), "RB %u%s", (unsigned) (s_rollbacks > 9999 ? 9999 : s_rollbacks),
                 s_rollbacks > 9999 ? "+" : "");
        text(pix, PANEL_W, PANEL_H, 6, 19, 0xFFFFFF, line);
        snprintf(line, sizeof(line), "Wait %u%s", (unsigned) (waited > 999 ? 999 : waited),
                 waited > 999 ? "+" : "");
        text(pix, PANEL_W, PANEL_H, 90, 19, waited ? 0xFFE066 : 0xFFFFFF, line);
        /* the graph: the ping of the last 160 frames (up to 200 ms), the
         * rollbacks red, the waits yellow */
        for (int i = 0; i < GRAPH; i++) {
            int at = (s_graph_at + 1 + i) % GRAPH, v = s_ping_ms[at], bar = v * 20 / 200;
            u32 col = v < 60 ? 0x5BD46A : v < 120 ? 0xE0C040 : 0xE05050;
            if (bar > 20) {
                bar = 20;
            }
            for (int yy = 0; yy < bar; yy++) {
                put(pix, PANEL_W, PANEL_H, 8 + i, PANEL_H - 4 - yy, col, 220);
            }
            if (s_mark[at]) {
                for (int yy = 0; yy < 4; yy++) {
                    put(pix, PANEL_W, PANEL_H, 8 + i, PANEL_H - 26 + yy, s_mark[at] == 1 ? 0xFF4040 : 0xFFE066, 255);
                }
            }
        }
        s_panel.yuva = pix;
        s_panel.w = PANEL_W;
        s_panel.h = PANEL_H;
        s_panel.x = (s_fbw * 6 / 100) & ~1; /* inside a TV's overscan */
        s_panel.y = s_fbh * 6 / 100;
    }
    __asm__ volatile("" ::: "memory");
    s_panel.until = VIGetRetraceCount() + 10;
}

/* ---- the character select screen's egg ---------------------------------- */

static void faces_make(void)
{
    for (int k = 0; k < 2; k++) {
        if (s_face_pix[k] == NULL && (s_face_pix[k] = (u8*) memalign(32, FACE * FACE * 4)) == NULL) {
            return;
        }
    }
    for (int k = 0; k < 2; k++) {
        const unsigned int* art = bailey_face_art(k);
        for (int i = 0; i < FACE * FACE; i++) {
            u8* p = s_face_pix[k] + i * 4;
            yuv(art[i] & 0xFFFFFF, p);
            p[3] = (u8) (art[i] >> 24);
        }
    }
    s_face_made = 1;
}

static u32 s_css_frames;

/* (mod_fighters.c's melee_wii_css_preload: each frame of the character select screen) */
void melee_wii_hud_css(void)
{
    if (!(s_hud_on & 2)) {
        return;
    }
    s_css_until = VIGetRetraceCount() + 3;
    if (s_face_wanted && !s_face_made) {
        faces_make();
    }
    s_css_frames++;
    for (int i = 0; i < s_face_count && i < FACES_MAX; i++) {
        s_faces[i].x += s_faces[i].vx;
        s_faces[i].y += s_faces[i].vy;
        if (s_faces[i].x <= 0 || s_faces[i].x + FACE >= s_fbw) {
            s_faces[i].vx = -s_faces[i].vx;
            s_faces[i].x = s_faces[i].x <= 0 ? 0 : s_fbw - FACE;
        }
        if (s_faces[i].y <= 0 || s_faces[i].y + FACE >= s_fbh) {
            s_faces[i].vy = -s_faces[i].vy;
            s_faces[i].y = s_faces[i].y <= 0 ? 0 : s_fbh - FACE;
        }
    }
}

static void send_face(int walter)
{
    u32 r = VIGetRetraceCount() * 2654435761u;
    int i = s_face_count < FACES_MAX ? s_face_count : s_face_next++ % FACES_MAX; /* then the oldest leaves */
    s_face_wanted = 1; /* (the pictures are made in the game's thread: melee_wii_hud_css) */
    s_faces[i].x = (s_fbw / 2 - FACE / 2) & ~1;
    s_faces[i].y = s_fbh / 2 - FACE / 2;
    s_faces[i].vx = (int) ((r >> 8) % 5) + 2;
    s_faces[i].vy = -((int) ((r >> 16) % 4) + 2);
    if (r & 0x80000000u) {
        s_faces[i].vx = -s_faces[i].vx;
    }
    s_faces[i].walter = walter;
    if (s_face_count < FACES_MAX) {
        s_face_count++;
    }
    OSReport("css: the code, %s\n", walter ? "Walter" : "Bailey");
}

/* The code from any controller (its D-pad or stick), while the character
 * select screen is up. The last A or B of it never reaches the game: it
 * stays hidden until it is let go. */
#define B_LEFT 0x0001
#define B_RIGHT 0x0002
#define B_DOWN 0x0004
#define B_UP 0x0008
#define B_A 0x0100
#define B_B 0x0200

static const u16 CODE[8] = { B_UP, B_UP, B_DOWN, B_DOWN, B_LEFT, B_RIGHT, B_LEFT, B_RIGHT };
static u16 s_prev[4], s_hide[4], s_first[4];
static u8 s_pos[4];
static u32 s_when[4];

void melee_wii_hud_pads(PADStatus* st)
{
    static int owner = -1, armed;
    static u32 start;
    int slot = report_visible ? pause_owner() : -1;
    if (slot != owner || slot < 0 || st[slot].err != PAD_ERR_NONE) {
        owner = slot;
        armed = holding = 0;
    } else if (!(st[slot].button & 0x0400)) {
        armed = 1;
        holding = 0;
    } else if (armed) {
        u32 now = VIGetRetraceCount();
        if (!holding) { start = now; holding = 1; }
        if (now - start < 60) holding = (int)(now - start) + 1;
        else {
            armed = holding = 0;
            __atomic_store_n(&report_request, 1, __ATOMIC_RELEASE);
        }
    }
    if (!(s_hud_on & 2)) {
        return;
    }
    u32 now = VIGetRetraceCount();
    if ((s32) (s_css_until - now) <= 0) {
        for (int i = 0; i < 4; i++) {
            s_pos[i] = 0;
            s_hide[i] = 0;
            s_prev[i] = 0xFFFF;
        }
        return;
    }
    for (int i = 0; i < 4; i++) {
        u16 held, press;
        if (st[i].err != PAD_ERR_NONE) {
            continue;
        }
        held = st[i].button & (B_LEFT | B_RIGHT | B_DOWN | B_UP | B_A | B_B);
        if (st[i].stickX > 56) {
            held |= B_RIGHT;
        } else if (st[i].stickX < -56) {
            held |= B_LEFT;
        }
        if (st[i].stickY > 56) {
            held |= B_UP;
        } else if (st[i].stickY < -56) {
            held |= B_DOWN;
        }
        press = s_prev[i] == 0xFFFF ? 0 : held & ~s_prev[i];
        s_prev[i] = held;
        s_hide[i] &= held;
        if (press) {
            if (s_pos[i] > 0 && now - s_when[i] > GAP_RETRACES) {
                s_pos[i] = 0;
            }
            s_when[i] = now;
            if (s_pos[i] < 8) {
                s_pos[i] = press == CODE[s_pos[i]] ? s_pos[i] + 1 : press == CODE[0] ? 1 : 0;
            } else if (s_pos[i] == 8 && (press == B_A || press == B_B)) {
                s_first[i] = press;
                s_pos[i] = 9;
                s_hide[i] |= press;
            } else if (s_pos[i] == 9 && (press == B_A || press == B_B) && press != s_first[i]) {
                send_face(s_first[i] == B_A); /* B A: Bailey; A B: Walter */
                s_hide[i] |= press;
                s_pos[i] = 0;
            } else {
                s_pos[i] = press == CODE[0] ? 1 : 0;
            }
        }
        st[i].button &= (u16) ~s_hide[i];
    }
}
