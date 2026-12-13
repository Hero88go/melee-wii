/* Bailey (see bailey.h). Easter egg only: nothing here touches the settings
 * or the game. */
#include "bailey.h"

#include "bailey_art.h"
#include "font.h"
#include "gfx.h"
#include "input.h"
#include "../slippi/so_platform.h"

#define INTRO_SCALE 4
#define INTRO_FRAMES 180   /* 3 s at 60 Hz */
#define FACES_MAX 16
#define GAP_MS 1500        /* a longer pause between two presses starts the code over */

void bailey_intro(void)
{
    const int size = BAILEY_INTRO_SIZE * INTRO_SCALE;
    int x = gfx_width() / 5, y = 60, vx = 4, vy = 3, flash = 0;
    for (int frame = 0; frame < INTRO_FRAMES; frame++) {
        unsigned int in = input_poll();
        int hit_x = 0, hit_y = 0;
        if (in & (IN_A | IN_B | IN_START)) {
            break;
        }
        x += vx;
        y += vy;
        if (x <= 0 || x + size >= gfx_width()) {
            vx = -vx;
            x = x <= 0 ? 0 : gfx_width() - size;
            hit_x = 1;
        }
        if (y <= 0 || y + size >= gfx_height()) {
            vy = -vy;
            y = y <= 0 ? 0 : gfx_height() - size;
            hit_y = 1;
        }
        if (hit_x && hit_y) {
            flash = 20; /* a corner */
        }
        gfx_gradient_v(0, 0, gfx_width(), gfx_height(), 0x101830, 0x05070F);
        if (flash > 0) {
            gfx_rect(0, 0, gfx_width(), gfx_height(), 0xFFFFFF, flash * 6);
            flash--;
        }
        gfx_image(BAILEY_INTRO, BAILEY_INTRO_SIZE, BAILEY_INTRO_SIZE, x, y, INTRO_SCALE);
        gfx_present();
        gfx_wait_frame();
    }
}

static const unsigned int CODE[8] = { IN_UP, IN_UP, IN_DOWN, IN_DOWN, IN_LEFT, IN_RIGHT, IN_LEFT, IN_RIGHT };
static int s_pos;          /* presses of the code so far (8: the directions done; 9: one of B / A too) */
static unsigned int s_first; /* the first of the last two (IN_B or IN_A) */
static u32 s_last_ms;

static struct {
    int x, y, vx, vy;
    const unsigned int* art;
} s_faces[FACES_MAX];
static int s_count, s_next;

static void send_face(int walter)
{
    int i = s_count < FACES_MAX ? s_count++ : s_next++ % FACES_MAX; /* then the oldest leaves */
    s_faces[i].x = gfx_width() / 2 - BAILEY_FACE_SIZE / 2;
    s_faces[i].y = gfx_height() / 2 - BAILEY_FACE_SIZE / 2;
    s_faces[i].vx = (int) (so_time_ms() % 5) + 2;
    s_faces[i].vy = -((int) (so_time_ms() / 7 % 4) + 2);
    if (so_time_ms() & 1) {
        s_faces[i].vx = -s_faces[i].vx;
    }
    s_faces[i].art = walter ? WALTER_FACE : BAILEY_FACE;
}

unsigned int bailey_egg_feed(unsigned int in)
{
    const unsigned int watched = IN_UP | IN_DOWN | IN_LEFT | IN_RIGHT | IN_A | IN_B;
    unsigned int press = in & watched, taken = 0;
    u32 now = so_time_ms();
    if (press == 0) {
        return 0;
    }
    if (s_pos > 0 && now - s_last_ms > GAP_MS) {
        s_pos = 0;
    }
    s_last_ms = now;
    if (s_pos < 8) {
        s_pos = press == CODE[s_pos] ? s_pos + 1 : press == CODE[0] ? 1 : 0;
        return 0;
    }
    if (s_pos == 8 && (press == IN_B || press == IN_A)) {
        s_first = press;
        s_pos = 9;
        return press;
    }
    if (s_pos == 9 && (press == IN_B || press == IN_A) && press != s_first) {
        send_face(s_first == IN_A); /* B A: Bailey; A B: Walter */
        taken = press;
    }
    s_pos = press == CODE[0] ? 1 : 0;
    return taken;
}

/* The egg's faces for the game's character select (wii/src/hud.c) */
const unsigned int* bailey_intro_art(void)
{
    return BAILEY_INTRO;
}

const unsigned int* bailey_face_art(int walter)
{
    return walter ? WALTER_FACE : BAILEY_FACE;
}

void bailey_egg_draw(void)
{
    const int size = BAILEY_FACE_SIZE;
    for (int i = 0; i < s_count; i++) {
        s_faces[i].x += s_faces[i].vx;
        s_faces[i].y += s_faces[i].vy;
        if (s_faces[i].x <= 0 || s_faces[i].x + size >= gfx_width()) {
            s_faces[i].vx = -s_faces[i].vx;
            s_faces[i].x = s_faces[i].x <= 0 ? 0 : gfx_width() - size;
        }
        if (s_faces[i].y <= 0 || s_faces[i].y + size >= gfx_height()) {
            s_faces[i].vy = -s_faces[i].vy;
            s_faces[i].y = s_faces[i].y <= 0 ? 0 : gfx_height() - size;
        }
        gfx_image(s_faces[i].art, size, size, s_faces[i].x, s_faces[i].y, 1);
    }
}
