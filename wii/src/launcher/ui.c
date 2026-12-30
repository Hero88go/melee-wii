/* The launcher's screen (launcher_ui, for launcher.c): Melee or Slippi
 * Online, the settings (the online client's and Slippi's codes for Melee),
 * the game's information with a check of the disc image, and what Slippi
 * Online needs on its first start (its menu files, made from the disc). */

#include "../slippi/so_logsend.h"
#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../launcher.h"
#include "../slippi/so_platform.h"
#include "../slippi/so_wii.h"
#include "files.h"
#include "update.h"
#include "yougame.h"
#include "gfx.h"
#include "bailey.h"
#include "qr.h"
#include "../slippi/so_ygws.h"
#include "input.h"
#include "md5.h"
#include "mods.h"

/* wii/src/dvd.c, wii/src/launcher.c, wii/src/main.c, wii/src/slippi */
int melee_wii_gca_read(int chan, u16* buttons, s8 sticks[4], u8 triggers[2]); /* gcadapter.c */
int melee_wii_disc_open(char* path, int path_size, char* id, int* revision);
int melee_wii_game_check_bad(char* out, int size, int looks); /* game_check.c */
void melee_wii_game_check_all(int on);
int melee_wii_disc_read(unsigned int offset, void* buf, unsigned int len);
unsigned long long melee_wii_disc_size(void);
int launcher_slippi_folder(void);
void melee_wii_exit(void);
int so_link_detect(void);
const char* so_link_name(int link);
enum { SO_LINK_WIRED = 1, SO_LINK_WIFI = 2 }; /* (slippi/so_link.h's SoLink) */

/* The look */
#define BG_TOP 0x102842
#define BG_BOTTOM 0x0B192D
#define PANEL 0x1D3B57
#define PANEL_LIGHT 0x284B68
#define GOLD 0x83E4FF
#define GREEN 0x78EDCE
#define RED 0xFF9188
#define WHITE 0xF6FBFF
#define GREY 0xBBD3E6
#define DARK 0x0A2034

/* The NTSC 1.02 disc's MD5 (Nintendont's list, and Slippi's) */
#define GALE01_R2_MD5 "0e63d4223b01d9aba596259dc155a174"

static char s_disc_path[96], s_disc_id[8];
static int s_disc_revision, s_disc_state; /* melee_wii_disc_open's */
static int s_link = -1;
static char s_md5_result[64];

static int left(void)
{
    return (gfx_width() - 640) / 2;
}

/* ---- text that stays in its place ----------------------------------------
 * gfx_text draws a line as long as it is. What comes from the card (a
 * Slippi name, a file's path) or is too long for a line is cut or wrapped
 * here, so that nothing leaves its panel: the launcher's column is 640
 * pixels wide whatever the screen (centred on a 16:9 one). */

static const char* utf8_next(const char* p)
{
    p++;
    while (((unsigned char) *p & 0xC0) == 0x80) {
        p++;
    }
    return p;
}

/* `s` cut to max_w pixels with "...": at its end, or (keep_end: a path, whose
 * end says most) at its start */
static void fit_string(const Font* f, const char* s, int max_w, int keep_end, char* out, int size)
{
    int dots = gfx_text_width(f, "...");
    int len = (int) strlen(s);
    if (gfx_text_width(f, s) <= max_w || size < 8) {
        snprintf(out, size, "%s", s);
        return;
    }
    if (keep_end) {
        const char* start = s + len;
        while (start > s) {
            const char* prev = start - 1;
            while (prev > s && ((unsigned char) *prev & 0xC0) == 0x80) {
                prev--;
            }
            if (gfx_text_width(f, prev) + dots > max_w || (int) (s + len - prev) > size - 4) {
                break;
            }
            start = prev;
        }
        snprintf(out, size, "...%s", start);
    } else {
        int n = 0;
        while (s[n] != 0) {
            int next = (int) (utf8_next(s + n) - s);
            if (next > size - 4) {
                break;
            }
            memcpy(out, s, next);
            out[next] = 0;
            if (gfx_text_width(f, out) + dots > max_w) {
                break;
            }
            n = next;
        }
        memcpy(out, s, n);
        strcpy(out + n, "...");
    }
}

static void text_fit(const Font* f, int x, int y, unsigned int rgb, const char* s, int max_w, int keep_end)
{
    char buf[256];
    fit_string(f, s, max_w, keep_end, buf, sizeof(buf));
    gfx_text(f, x, y, rgb, buf);
}

/* Text wrapped at spaces (a word longer than a line is cut), each line at
 * most max_w pixels, `pitch` apart, at most max_lines: the last ends "..."
 * when there is more. Returns the lines drawn. */
static int text_wrapped(const Font* f, int x, int y, int pitch, unsigned int rgb, const char* text, int max_w,
                        int max_lines)
{
    char buf[256];
    const char* p = text;
    int lines = 0;
    while (*p != 0 && lines < max_lines) {
        int n = 0, last_space = -1, cut = 0;
        while (p[n] != 0 && p[n] != '\n') {
            int next = (int) (utf8_next(p + n) - p);
            if (next >= (int) sizeof(buf)) {
                cut = 1;
                break;
            }
            memcpy(buf, p, next);
            buf[next] = 0;
            if (gfx_text_width(f, buf) > max_w && n > 0) {
                if (last_space > 0) {
                    n = last_space;
                }
                cut = 1;
                break;
            }
            if (p[n] == ' ') {
                last_space = n;
            }
            n = next;
        }
        if (lines == max_lines - 1 && cut) {
            /* the last line there is room for: the rest of it, cut */
            const char* end = strchr(p, '\n');
            int rest = end != NULL ? (int) (end - p) : (int) strlen(p);
            if (rest >= (int) sizeof(buf)) {
                rest = sizeof(buf) - 1;
            }
            memcpy(buf, p, rest);
            buf[rest] = 0;
            text_fit(f, x, y, rgb, buf, max_w, 0);
            return lines + 1;
        }
        memcpy(buf, p, n);
        buf[n] = 0;
        gfx_text(f, x, y, rgb, buf);
        lines++;
        y += pitch;
        p += n;
        while (*p == ' ') {
            p++;
        }
        if (*p == '\n') {
            p++;
        }
    }
    return lines;
}

static void background(const char* title_right)
{
    int x = left();
    gfx_gradient_v(0, 0, gfx_width(), gfx_height(), BG_TOP, BG_BOTTOM);
    gfx_rect(0, 0, gfx_width(), 4, 0x54CFF6, 255);
    gfx_text(&font_title, x + 40, 20, WHITE, "Melee Unlocked");
    gfx_text(&font_small, x + 42, 59, GREY, "Wii   /   v" MELEE_WII_VERSION);
    if (title_right != NULL) {
        int w = gfx_text_width(&font_body_bold, title_right);
        gfx_round_rect(x + 568 - w, 26, w + 32, 36, 18, GOLD, 255);
        gfx_text(&font_body_bold, x + 584 - w, 33, DARK, title_right);
    }
    gfx_rect(x + 40, 80, 560, 1, 0x467292, 255);
}

static void footer(const char* hints)
{
    int x = left();
    gfx_rect(0, 444, gfx_width(), 36, DARK, 255);
    gfx_rect(0, 444, gfx_width(), 1, 0x467292, 255);
    gfx_text(&font_small, x + 40, 452, GREY, hints);
}

/* The Wii Remote's pointer, over everything; then the frame */
static void present(void)
{
    int px, py;
    if (input_pointer(&px, &py)) {
        int x = px * gfx_width() / 640, y = py;
        gfx_round_rect(x - 9, y - 9, 18, 18, 9, DARK, 200);
        gfx_round_rect(x - 7, y - 7, 14, 14, 7, WHITE, 255);
        gfx_round_rect(x - 4, y - 4, 8, 8, 4, GOLD, 255);
    }
    gfx_present();
}

/* The row of a list at (x0 + 40.., top + i * pitch, height h) the pointer is
 * on, or -1 */
static int pointed_row(int top, int pitch, int h, int count, int x_from, int x_to)
{
    int px, py;
    if (!input_pointer(&px, &py)) {
        return -1;
    }
    px = px * gfx_width() / 640;
    if (px < left() + x_from || px >= left() + x_to || py < top) {
        return -1;
    }
    if ((py - top) % pitch >= h || (py - top) / pitch >= count) {
        return -1;
    }
    return (py - top) / pitch;
}

/* ---- the main screen ----------------------------------------------------- */

enum { ITEM_MELEE, ITEM_ONLINE, ITEM_YOUGAME, ITEM_MOD, ITEM_SETTINGS, ITEM_INFO, ITEM_UPDATE, ITEM_VERSIONS, ITEM_EXIT, ITEM_COUNT };

/* the YouGame account this Wii plays as (yougame.json), read again after a sign-in */
static int s_yg_signed_in;
static char s_yg_name[48];

/* The modded images found (20XX), the one picked, and the main screen's
 * items (the mod's only when there is one) */
#define MAX_MODS 4
static ModDisc s_mods[MAX_MODS];
static int s_mod_count, s_mod_pick;
static int s_items[ITEM_COUNT], s_item_count;

/* Melee Unlocked's launcher, on the Wii (owner 12-11: "make the launcher like Melee Unlocked's"): its
 * left rail (the mark, the pages, Bailey at the bottom), its colours (launcher.cpp's C_*), and the page
 * on the right: the chosen entry, its button in the launcher's accent, the status cards. */
#define MU_RAIL_TOP 0x132F4B
#define MU_RAIL_BOT 0x09182C
#define MU_CONTENT_TOP 0xF8FDFF
#define MU_CONTENT_BOT 0xD2E9F5
#define MU_DIVIDER 0x69D4F4
#define MU_TEXT 0x102D49
#define MU_DIM 0x3C5D77
#define MU_FAINT 0x506F86
#define MU_NAV_ON 0xECFAFF
#define MU_CARD 0xFFFFFF
#define MU_CARD_BORDER 0xAECFDF
#define MU_ACC_HI 0x18B6E6
#define MU_ACC_LO 0x057FAF
#define MU_OK 0x009674
#define MU_WARN 0xC96B00
#define MU_BAD 0xC3384A
#define RAIL_W 176

/* The launcher's pictures, from sd:/apps/melee-unlocked/art (MEM2 is short on a real Wii, Seimy 12-11: in the
 * program they took it from the game for good); freed before the game (launcher_art_free) */
typedef struct Art {
    unsigned int* px;
    int w, h;
} Art;
static Art s_mark, s_dog92, s_dog60;

static void art_load(Art* a, const char* name)
{
    char path[128];
    unsigned char hdr[4];
    FILE* f;
    if (a->px != NULL) {
        return;
    }
    snprintf(path, sizeof(path), "%s/art/%s", LAUNCHER_DIR, name);
    if ((f = fopen(path, "rb")) == NULL) {
        return;
    }
    if (fread(hdr, 1, 4, f) == 4) {
        int w = hdr[0] << 8 | hdr[1], h = hdr[2] << 8 | hdr[3];
        if (w > 0 && h > 0 && w <= 256 && h <= 256 && (a->px = (unsigned int*) malloc((size_t) (w * h * 4))) != NULL) {
            if (fread(a->px, 4, (size_t) (w * h), f) == (size_t) (w * h)) {
                a->w = w;
                a->h = h;
            } else {
                free(a->px);
                a->px = NULL;
            }
        }
    }
    fclose(f);
}

void launcher_art_free(void)
{
    Art* all[3] = { &s_mark, &s_dog92, &s_dog60 };
    for (int i = 0; i < 3; i++) {
        free(all[i]->px);
        all[i]->px = NULL;
    }
}
#define NAV_Y 128
#define NAV_PITCH 36
#define NAV_H 30

static void card_status(int x, int y, const char* label, int ok, const char* text)
{
    u32 color = ok > 0 ? MU_OK : ok == 0 ? MU_BAD : ok == -2 ? 0xA1B5C3 : MU_WARN;
    gfx_round_rect(x, y + 7, 8, 8, 4, color, 255);
    gfx_text(&font_body, x + 18, y, MU_DIM, label);
    text_fit(&font_body, x + 124, y, MU_TEXT, text, gfx_width() - x - 178, 0);
}

static int confirm_logs;
static void draw_main(int focus_index, const SlippiStatus* st)
{
    static const char* const titles[ITEM_COUNT] = {
        "Melee", "Online Play", "YouGame account", "20XX", "Settings", "Game info", "Check for updates",
        "Other versions", "Exit to the Homebrew Channel",
    };
    static const char* const navs[ITEM_COUNT] = {
        "Melee", "Online Play", "YouGame", "20XX", "Settings", "Game info", "Updates", "Versions", "Exit",
    };
    char sub[ITEM_COUNT][120];
    char line[128];
    const char* button;
    int x = 0, cx, focus_item = s_items[focus_index < s_item_count ? focus_index : 0];
    snprintf(sub[ITEM_MELEE], sizeof(sub[0]), "%s",
             s_disc_state == 0 ? "Play offline with up to four players."
             : s_disc_state == -1 ? "Save your Melee disc image here\n/apps/melee-unlocked/game.iso"
                                  : "Choose a valid NTSC 1.02 Melee disc image.");
    if (s_mod_count > 0) {
        const ModDisc* m = &s_mods[s_mod_pick];
        snprintf(sub[ITEM_MOD], sizeof(sub[0]), "%s%s  (%s)", s_mod_count > 1 ? "\xE2\x86\x90\xE2\x86\x92 " : "",
                 m->title, m->path);
    }
    if (st->have_account) {
        snprintf(sub[ITEM_ONLINE], sizeof(sub[0]), "Press Z in Online Play to switch between YouGame and Slippi.");
    } else {
        snprintf(sub[ITEM_ONLINE], sizeof(sub[0]), "Press A to play on YouGame.\nPress Left or Right to set up Slippi.");
    }
    if (s_yg_signed_in) {
        snprintf(sub[ITEM_YOUGAME], sizeof(sub[0]), "Signed in as %s.", s_yg_name[0] ? s_yg_name : "a YouGame account");
    } else {
        snprintf(sub[ITEM_YOUGAME], sizeof(sub[0]), update_net_state() == -1
                 ? "Your Wii isn't online: run the Connection Test in Wii Settings > Internet."
                 : "Sign in or create a free account on your phone.");
    }
    snprintf(sub[ITEM_SETTINGS], sizeof(sub[0]), "Adjust controls, input delay, replays and game options.");
    snprintf(sub[ITEM_INFO], sizeof(sub[0]), "Check your disc and files.");
    if (update_state() == UPDATE_AVAILABLE) {
        snprintf(sub[ITEM_UPDATE], sizeof(sub[0]), "Version %s is out (you have " MELEE_WII_VERSION ").", update_version());
    } else {
        snprintf(sub[ITEM_UPDATE], sizeof(sub[0]), "You have version " MELEE_WII_VERSION ".");
    }
    snprintf(sub[ITEM_VERSIONS], sizeof(sub[0]),
             "Play another Melee Unlocked version. This launcher stays installed.");
    snprintf(sub[ITEM_EXIT], sizeof(sub[0]), "Back to the Homebrew Channel.");

    /* the rail */
    art_load(&s_mark, "mu_mark.bin");
    art_load(&s_dog92, "bailey92.bin");
    art_load(&s_dog60, "bailey60.bin");
    /* (16:9, owner 12-11: the rail at the screen's edge as on a PC, the page over the rest of the width) */
    gfx_gradient_v(0, 0, x + RAIL_W, gfx_height(), MU_RAIL_TOP, MU_RAIL_BOT);
    gfx_gradient_v(x + RAIL_W, 0, gfx_width() - x - RAIL_W, gfx_height(), MU_CONTENT_TOP, MU_CONTENT_BOT);
    gfx_rect(x + RAIL_W - 2, 0, 2, gfx_height(), MU_DIVIDER, 255);
    gfx_rect(RAIL_W, 0, gfx_width() - RAIL_W, 4, 0x52C7EC, 255);
    gfx_rect(22, 119, RAIL_W - 44, 1, 0x406280, 255);
    if (s_mark.px != NULL) {
        gfx_image(s_mark.px, s_mark.w, s_mark.h, x + (RAIL_W - s_mark.w) / 2, 14, 1);
    } else {
        text_fit(&font_title, x + 20, 40, MU_TEXT, "Melee", RAIL_W - 30, 0);
    }
    for (int n = 0; n < s_item_count; n++) {
        int i = s_items[n], y = NAV_Y + n * NAV_PITCH;
        const char* name = i == ITEM_MOD && !s_mods[s_mod_pick].is_20xx ? "Modded Melee" : navs[i];
        if (n == focus_index) {
            gfx_round_rect(x + 10, y, RAIL_W - 20, NAV_H, 15, MU_ACC_HI, 255);
            gfx_round_rect(x + 12, y + 2, RAIL_W - 24, NAV_H - 4, 13, MU_NAV_ON, 255);
            gfx_round_rect(x + 18, y + 11, 8, 8, 4, MU_ACC_LO, 255);
        }
        text_fit(&font_body, x + 32, y + 4, n == focus_index ? MU_TEXT : 0xDCEFFC, name, RAIL_W - 40, 0);
        if (i == ITEM_UPDATE && update_state() == UPDATE_AVAILABLE) {
            gfx_round_rect(x + RAIL_W - 26, y + 11, 8, 8, 4, MU_WARN, 255);
        }
    }
    /* Bailey, at the rail's foot as in Melee Unlocked's */
    {
        /* (owner 12-11: "the original Bailey", Melee Unlocked's rail picture) */
        const int room = gfx_height() - 4 - (NAV_Y + s_item_count * NAV_PITCH);
        if (room >= 92 && s_dog92.px != NULL) {
            gfx_image(s_dog92.px, 92, 92, x + (RAIL_W - 92) / 2, gfx_height() - 92 - 4, 1);
        } else if (room >= 60 && s_dog60.px != NULL) {
            gfx_image(s_dog60.px, 60, 60, x + (RAIL_W - 60) / 2, gfx_height() - 60 - 4, 1);
        }
    }

    /* the page: the chosen entry */
    cx = RAIL_W + 26;
    text_fit(&font_title, cx, 21, MU_TEXT,
             focus_item == ITEM_MELEE ? (s_disc_state == 0 ? "Play Melee" : "Set up Melee") :
             focus_item == ITEM_MOD && !s_mods[s_mod_pick].is_20xx ? "Modded Melee" : titles[focus_item], gfx_width() - cx - 30, 0);
    text_wrapped(&font_body, cx, 62, 22, MU_DIM, sub[focus_item], gfx_width() - cx - 28, 3);
    button = focus_item == ITEM_MELEE && s_disc_state != 0 ? "Setup guide"
             : focus_item == ITEM_MELEE || focus_item == ITEM_MOD ? "Play"
             : focus_item == ITEM_ONLINE                       ? "Play online"
             : focus_item == ITEM_YOUGAME                      ? (s_yg_signed_in ? "Account" : "Sign in")
             : focus_item == ITEM_UPDATE                       ? (update_state() == UPDATE_AVAILABLE ? "Install" : "Check")
             : focus_item == ITEM_VERSIONS                     ? "Choose"
             : focus_item == ITEM_EXIT                         ? "Exit"
                                                               : "Open";
    {
        const int bw = gfx_width() - cx - 28, by = 137;
        /* Large Wii-style action with the familiar GameCube A button. */
        gfx_round_rect(cx, by + 3, bw, 48, 24, 0x97BCCC, 255);
        gfx_round_rect(cx, by, bw, 48, 24, 0x00618F, 255);
        gfx_round_rect(cx+2, by+2, bw-4, 44, 22, 0x007CA8, 255);
        gfx_round_rect(cx+6, by+3, bw-12, 22, 11, 0x008DBB, 255);
        gfx_round_rect(cx+20, by+3, bw-40, 2, 1, 0x6FDCFA, 225);
        int start = cx + (bw - gfx_text_width(&font_body_bold, button) - 40)/2;
        gfx_round_rect(start, by+9, 30, 30, 15, WHITE, 255);
        gfx_round_rect(start+2, by+11, 26, 26, 13, 0x008562, 255);
        gfx_text_centered(&font_body_bold, start+15, by+13, WHITE, "A");
        gfx_text(&font_body_bold, start+40, by+13, WHITE, button);
    }

    /* the status cards */
    {
        int cy = 202, cw = gfx_width() - cx - 28;
        char path[128];
        gfx_round_rect(cx - 1, cy - 1, cw + 2, 115, 18, MU_CARD_BORDER, 255);
        gfx_round_rect(cx, cy, cw, 113, 18, MU_CARD, 255);
        for (int i = 1; i < 4; i++)
            gfx_rect(cx+18, cy+3+26*i, cw-36, 1, 0xE1EFF6, 255);
        {
            /* (owner 12-11: plainer) "Melee 1.02 NTSC  ·  game.iso": the version, then the file's name */
            const char* file = strrchr(s_disc_path, '/');
            file = file != NULL ? file + 1 : s_disc_path;
            if (strcmp(s_disc_id, "GALE01") == 0) {
                snprintf(line, sizeof(line), "1.%02d NTSC  \xC2\xB7  ", s_disc_revision);
            } else {
                snprintf(line, sizeof(line), "%s  \xC2\xB7  ", s_disc_id);
            }
            fit_string(&font_body, file, gfx_width() - cx - 192 - gfx_text_width(&font_body, line), 1, path, sizeof(path));
            snprintf(line + strlen(line), sizeof(line) - strlen(line), "%s", path);
        }
        /* (1.2.84) a fighter's file that is not Melee 1.02's: desyncs. Found behind this menu, or in an earlier game */
        char bad[96];
        const int wrong = s_disc_state == 0 ? melee_wii_game_check_bad(bad, sizeof(bad), 0) : 0;
        if (wrong != 0) {
            snprintf(line, sizeof(line), "Bad copy, can desync: %s", bad);
        }
        card_status(cx + 14, cy + 5, "Game file", s_disc_state == 0 && s_disc_revision == 2 && wrong == 0 ? 1 : s_disc_state == 0 ? -1 : 0,
                    s_disc_state == 0 ? line : s_disc_state == -1 ? "Missing game.iso" : "Invalid disc image");
        if (st->have_account) {
            snprintf(line, sizeof(line), "%s (%s)", st->name, st->code);
        } else {
            snprintf(line, sizeof(line), "Not linked");
        }
        card_status(cx + 14, cy + 31, "Slippi", st->have_account ? 1 : -2, line);
        if (s_yg_signed_in) {
            snprintf(line, sizeof(line), "%s", s_yg_name[0] ? s_yg_name : "Signed in");
        }
        card_status(cx + 14, cy + 57, "YouGame", s_yg_signed_in ? 1 : -2,
                    s_yg_signed_in ? line : "Signed out");
        /* Keep the Wii connection test available from the account page. */
        if (update_net_state() == -1) {
            card_status(cx + 14, cy + 83, "Network", 0, "Check Wii Settings");
        } else if (update_net_state() == 1) {
            card_status(cx + 14, cy + 83, "Network", -1, "Connecting...");
        } else {
            card_status(cx + 14, cy + 83, "Network", s_link > 0 ? 1 : -1, s_link == SO_LINK_WIRED ? "Wired" : s_link == SO_LINK_WIFI ? "Wi-Fi" : "Checking...");
        }
    }
    {
        int w = gfx_width() - cx - 28;
        const char *status = so_logsend_status();
        u32 border = confirm_logs ? 0x0085BA : 0x78B8D4;
        gfx_round_rect(cx, 331, w, 60, 28, 0xAECCDD, 255);
        gfx_round_rect(cx, 328, w, 60, 28, border, 255);
        gfx_round_rect(cx+2, 330, w-4, 56, 26, confirm_logs ? 0xDCF6FF : 0xF9FDFF, 255);
        int mid = cx + w/2;
        if (!confirm_logs && !status) {
            int start = mid - 153;
            gfx_round_rect(start, 343, 30, 30, 15, 0xB53950, 255);
            gfx_text_centered(&font_body_bold, start+15, 347, WHITE, "B");
            gfx_text(&font_body_bold, start+42, 336, MU_TEXT, "SEND LOGS");
            gfx_text(&font_small, start+42, 360, MU_DIM, "so Hero or Seimy can fix the bugs.");
        } else {
            gfx_text_centered(&font_body_bold, mid, 336, MU_TEXT,
                confirm_logs ? "Send recent online logs via HTTPS?" : status);
            gfx_text_centered(&font_small, mid, 360, MU_DIM,
                confirm_logs ? "A   Send       B   Cancel" : "B   Send logs");
        }
    }
    gfx_text(&font_small, cx, 399, MU_FAINT, "Melee Unlocked for Wii   v" MELEE_WII_VERSION);
    gfx_text(&font_small, cx, 418, MU_FAINT, "Wii by wize-logic   /   YouGame by Hero88go & Seimy");
    gfx_rect(RAIL_W, 444, gfx_width()-RAIL_W, 36, 0x112C45, 255);
    gfx_text(&font_small, cx, 452, 0xE4F7FF, "A  Select    X / +  Settings    Z / -  Info    Y  Help");
}

/* ---- messages and progress ----------------------------------------------- */

static void message(const char* title, const char* text, unsigned int color)
{
    int x = left();
    for (;;) {
        unsigned int in = input_poll();
        background(NULL);
        gfx_round_rect(x + 60, 140, 520, 220, 16, PANEL, 245);
        text_fit(&font_body_bold, x + 84, 160, color, title, 472, 0);
        text_wrapped(&font_small, x + 84, 200, 24, WHITE, text, 470, 6);
        footer("A / B  back");
        present();
        if (in & (IN_A | IN_B | IN_START)) {
            return;
        }
    }
}

typedef struct Progress {
    const char* title;
} Progress;

static void draw_progress(const char* title, const char* what, int done, int total)
{
    int x = left();
    background(NULL);
    gfx_round_rect(x + 60, 170, 520, 150, 16, PANEL, 245);
    text_fit(&font_body_bold, x + 84, 190, WHITE, title, 472, 0);
    text_fit(&font_small, x + 84, 228, GREY, what, 472, 0);
    gfx_round_rect(x + 84, 266, 472, 20, 10, DARK, 255);
    if (total > 0 && done > 0) {
        gfx_round_rect(x + 84, 266, 472 * done / total < 20 ? 20 : 472 * done / total, 20, 10, GREEN, 255);
    }
    footer("Please wait");
    present();
}

static void prepare_progress(const char* name, int done, int total, void* ctx)
{
    char what[96];
    (void) ctx;
    snprintf(what, sizeof(what), "%s  (%d of %d)", name, done < total ? done + 1 : done, total);
    draw_progress("Making Slippi's menus", what, done, total);
}

/* ---- the update check ---------------------------------------------------- */

/* How long Check for updates waits for the update page's answer (B gives up sooner) */
#define UPDATE_WAIT_MS 30000

/* The update screen: nothing else on it, its lines centred */
static void update_centred(const Font* f, int y, unsigned int rgb, const char* text)
{
    char buf[160];
    fit_string(f, text, 600, 0, buf, sizeof(buf));
    gfx_text(f, (gfx_width() - gfx_text_width(f, buf)) / 2, y, rgb, buf);
}

static void update_screen(const char* title, unsigned int color, const char* line, const char* hint, int done,
                          int total)
{
    gfx_gradient_v(0, 0, gfx_width(), gfx_height(), BG_TOP, BG_BOTTOM);
    update_centred(&font_title, 170, color, title);
    if (line != NULL) {
        update_centred(&font_body, 222, WHITE, line);
    }
    if (total > 0) {
        int x = (gfx_width() - 472) / 2;
        gfx_round_rect(x, 262, 472, 20, 10, DARK, 255);
        if (done > 0) {
            gfx_round_rect(x, 262, 472 * done / total < 20 ? 20 : 472 * done / total, 20, 10, GREEN, 255);
        }
    }
    if (hint != NULL) {
        update_centred(&font_small, 320, GREY, hint);
    }
    gfx_present();
}

/* The online log's last `lines` lines, small, from `y` down (the sign-in's
 * screens: a photo of the TV says where it stopped, even when the log can't
 * be sent). Returns a checksum of what was drawn. */
static unsigned int draw_log_tail(int y, int lines)
{
    static char tail[2048];
    const char* starts[8];
    int n = so_log_tail(tail, sizeof(tail)), count = 0;
    unsigned int sum = 0;
    if (lines > 8) {
        lines = 8;
    }
    for (int i = n - 1; i >= 0 && count < lines; i--) {
        if (tail[i] == '\n') {
            tail[i] = '\0';
        }
        if ((i == 0 || tail[i - 1] == '\n') && tail[i] != '\0') {
            starts[count++] = &tail[i];
        }
    }
    for (int k = count - 1, row = 0; k >= 0; k--, row++) {
        char line[72];
        snprintf(line, sizeof(line), "%s", starts[k]);
        gfx_text(&font_small, 40, y + row * 18, GREY, line);
        for (const char* c = line; *c; c++) {
            sum = sum * 31 + (unsigned char) *c;
        }
    }
    return sum;
}

/* update_screen with the log's last lines under it */
static unsigned int update_screen_log(const char* title, unsigned int color, const char* line, const char* hint)
{
    unsigned int sum;
    gfx_gradient_v(0, 0, gfx_width(), gfx_height(), BG_TOP, BG_BOTTOM);
    update_centred(&font_title, 130, color, title);
    if (line != NULL) {
        update_centred(&font_body, 180, WHITE, line);
    }
    if (hint != NULL) {
        update_centred(&font_small, 220, GREY, hint);
    }
    sum = draw_log_tail(260, 5);
    gfx_present();
    return sum;
}

static void update_outcome_log(const char* title, unsigned int color, const char* line, const char* hint)
{
    update_screen_log(title, color, line, hint);
    for (;;) {
        unsigned int in = input_poll();
        if (in & (IN_A | IN_B | IN_START)) {
            return;
        }
        gfx_wait_frame();
    }
}

static void update_progress(const char* what, int done, int total)
{
    char title[48];
    snprintf(title, sizeof(title), "Updating to %s", update_version());
    update_screen(title, WHITE, what, "Please wait", done, total > 0 ? total : 1);
}

/* An outcome on the update screen, until A, B or START: drawn once, then the
 * frames only waited for (a check still running keeps the CPU) */
static void update_outcome(const char* title, unsigned int color, const char* line, const char* hint)
{
    update_screen(title, color, line, hint, 0, 0);
    for (;;) {
        unsigned int in = input_poll();
        if (in & (IN_A | IN_B | IN_START)) {
            return;
        }
        gfx_wait_frame();
    }
}

/* The main menu's "Check for updates": "Checking for updates", its dots
 * going . .. ..., alone on the screen, until the check is done, B, or 30 s
 * (the check is then left to finish on its own, and the next press waits on
 * it, or starts another after a failure). Each outcome stays on the screen
 * until A (or B or START). A newer release is installed there and then; the
 * program then has to be started again.
 *
 * The check's thread runs below this one (update.c), so it has the CPU only
 * while this one waits for a frame: the screen is drawn again only when the
 * dots change, every 400 ms. Drawn every frame (the canvas converted for the
 * TV on the CPU), it left the check little of the CPU, the likely reason
 * GitHub's answer did not come within the 10 s this waited then. */
/* The release the check found, installed; then back to the Homebrew Channel (the new program starts from there) */
static void install_update(void)
{
    melee_wii_game_check_all(0); /* (the card is wanted for the update) */
    char error[128];
    if (update_install(update_progress, error, sizeof(error)) < 0) {
        update_outcome("The update failed", RED, error, "Press A to continue");
        return;
    }
    {
        int melee_wii_migrating(void);
        void melee_wii_run_own(void);
        if (melee_wii_migrating()) {
            so_log("update: moved to its own folder: starting it");
            gfx_shutdown();
            input_shutdown();
            melee_wii_run_own(); /* (returns only when it can't: the outcome screen below) */
        }
    }
    update_outcome("Updated", GREEN, "Start Melee for the Wii again from the Homebrew Channel.", "Press A to exit");
    gfx_shutdown();
    input_shutdown();
    melee_wii_exit();
}

static void check_for_updates(void)
{
    u32 start = so_time_ms();
    int drawn = -1;
    update_check_start();
    for (;;) {
        u32 elapsed = so_time_ms() - start;
        int state = update_state();
        static const char* const dots[3] = { ".", "..", "..." };
        const char* title = "Checking for updates";
        int step = (int) (elapsed / 400) % 3, x;
        unsigned int in = input_poll();
        if (state == UPDATE_AVAILABLE) {
            break;
        }
        if (state == UPDATE_NONE) {
            update_outcome("Up to date", GREEN, "You have the newest version, " MELEE_WII_VERSION ".",
                           "Press A to continue");
            return;
        }
        if (state == UPDATE_FAILED || elapsed >= UPDATE_WAIT_MS) {
            update_outcome("Could not check for updates", RED,
                           state == UPDATE_FAILED ? update_error() : "The update page did not answer in time.",
                           "Press A to continue");
            return;
        }
        if (in & IN_B) {
            return; /* (the check goes on; choosing it again waits on it) */
        }
        if (step == drawn) {
            gfx_wait_frame();
            continue;
        }
        drawn = step;
        /* placed as with "...", so the words stay put as the dots change */
        x = (gfx_width() - gfx_text_width(&font_title, title) - gfx_text_width(&font_title, "...")) / 2;
        gfx_gradient_v(0, 0, gfx_width(), gfx_height(), BG_TOP, BG_BOTTOM);
        gfx_text(&font_title, x, 170, WHITE, title);
        gfx_text(&font_title, x + gfx_text_width(&font_title, title), 170, WHITE, dots[step]);
        update_centred(&font_small, 320, GREY, "Press B to cancel");
        gfx_present();
    }
    install_update();
}

/* The main menu's "YouGame account": signed in, A signs in with another
 * account (B back); not signed in, the sign-in by code at once. The code
 * stays on the screen until it is approved (the screen then says whose
 * account it is), it fails, or B. */
static void yougame_account(void)
{
    char text[160], line[96];
    int last = -1;
    if (s_yg_signed_in) {
        snprintf(line, sizeof(line), "Signed in as %s.", s_yg_name[0] ? s_yg_name : "a YouGame account");
        update_screen("YouGame account", GREEN, line,
                      "A / B  back   X  sign out of YouGame   Y  remove Slippi account   Z / -  another account", 0, 0);
        for (;;) {
            unsigned int in = input_poll();
            /* (a tester 12-11: A here was "another account" and threw the
             * sign-in away; A only goes back now) */
            if (in & (IN_A | IN_B | IN_START | IN_HOME)) {
                return;
            }
            if (in & IN_X) { /* (Seimy 12-11: a way to clear the sign-ins) */
                yg_forget();
                s_yg_signed_in = 0;
                s_yg_name[0] = '\0';
                update_outcome("YouGame account", WHITE, "Signed out of YouGame on this Wii.", "Press A to continue");
                return;
            }
            if (in & IN_Y) {
                int gone = slippi_forget_account() == 0;
                update_outcome("Slippi account", WHITE,
                               gone ? "The Slippi account was removed from this Wii." : "There was no Slippi account on this Wii.",
                               "Press A to continue");
                return;
            }
            if (in & IN_Z) {
                yg_forget();
                s_yg_signed_in = 0;
                s_yg_name[0] = '\0';
                break;
            }
            gfx_wait_frame();
        }
    }
    u32 connecting_since = 0;
    yg_signin_start();
    for (;;) {
        int state = yg_signin_poll(text, sizeof(text));
        unsigned int in = input_poll();
        /* Seimy 12-11: stuck on "Connecting" after approving, with no error and so no log: after a minute
         * without the code or an answer, stop, say so and send the log */
        if (state == YG_CODE || state == YG_DONE || state == YG_FAILED) {
            connecting_since = 0;
        } else if (connecting_since == 0) {
            connecting_since = so_time_ms() ? so_time_ms() : 1;
        } else if (so_time_ms() - connecting_since > 60000) {
            connecting_since = 0;
            so_log("yg: the sign-in screen waited a minute on \"Connecting\" (state %d): stopped", state);
            yg_signin_cancel();
            so_logsend_trigger("YouGame sign-in stuck on Connecting");
            update_outcome_log("YouGame sign-in", RED, "YouGame didn't answer. Try again in a moment.",
                               "Press A to continue  (a photo of this screen helps)");
            return;
        }
        if (in & IN_B) {
            yg_signin_cancel();
            return;
        }
        if (state == YG_DONE) {
            s_yg_signed_in = yg_account(s_yg_name, sizeof(s_yg_name));
            snprintf(line, sizeof(line), "This Wii plays as %s.", s_yg_name[0] ? s_yg_name : "your YouGame account");
            update_outcome("Signed in to YouGame", GREEN, line, "Press A to continue");
            return;
        }
        if (state == YG_FAILED) {
            update_outcome_log("YouGame sign-in", RED, text, "Press A to continue  (a photo of this screen helps)");
            return;
        }
        if (state != last || state == YG_CODE) {
            /* "YouGame: go to <link> and enter <code>": the code on its own line, large */
            const char* code = state == YG_CODE ? strstr(text, " and enter ") : NULL;
            if (code != NULL) {
                char where[96];
                static const char lead[] = "YouGame: go to ";
                int skip = strncmp(text, lead, sizeof(lead) - 1) == 0 ? (int) sizeof(lead) - 1 : 0;
                int n = (int) (code - text) - skip;
                char link[128];
                static QrCode qr;
                so_ygws_signin_link(link, sizeof(link));
                gfx_gradient_v(0, 0, gfx_width(), gfx_height(), BG_TOP, BG_BOTTOM);
                if (link[0] != '\0' && qr_encode(&qr, link) == 0) {
                    /* (owner 12-11: easy for a player with no YouGame account yet) a QR code of the link with the
                     * code in it: the phone's camera opens it, sign-up included, and the player only approves */
                    const int scale = 5, quiet = 3, side = (qr.size + 2 * quiet) * scale;
                    const int qx = gfx_width() / 2 - side / 2, qy = 96;
                    snprintf(where, sizeof(where), "Scan with your phone, or go to %.*s", n > 0 ? n : 0, text + skip);
                    update_centred(&font_body, 40, WHITE, where);
                    update_centred(&font_body, 66, GREY, "and enter this code:");
                    gfx_rect(qx, qy, side, side, 0xFFFFFF, 255);
                    for (int r = 0; r < qr.size; r++) {
                        for (int c = 0; c < qr.size; c++) {
                            if (qr.m[r][c]) {
                                gfx_rect(qx + (quiet + c) * scale, qy + (quiet + r) * scale, scale, scale, 0x000000, 255);
                            }
                        }
                    }
                    update_centred(&font_title, qy + side + 14, GOLD, code + 11);
                    update_centred(&font_small, qy + side + 62, WHITE,
                                   "No YouGame account? The same page makes one free, then approve the code.");
                    update_centred(&font_small, qy + side + 84, GREY, "Waiting for you to approve it      B  cancel");
                } else {
                    snprintf(where, sizeof(where), "On your phone or PC go to %.*s", n > 0 ? n : 0, text + skip);
                    update_centred(&font_body, 150, WHITE, where);
                    update_centred(&font_body, 182, GREY, "and enter this code:");
                    update_centred(&font_title, 226, GOLD, code + 11);
                    update_centred(&font_small, 290, WHITE,
                                   "No YouGame account? The same page makes one free, then approve the code.");
                    update_centred(&font_small, 320, GREY, "Waiting for you to approve it      B  cancel");
                }
                gfx_present();
            } else {
                /* the log's last lines under it, redrawn when they change: what it is waiting for */
                static unsigned int drawn_sum;
                static u32 drawn_ms;
                if (state != last || so_time_ms() - drawn_ms > 500) {
                    unsigned int sum;
                    drawn_ms = so_time_ms();
                    if (state != last) {
                        drawn_sum = 0;
                    }
                    gfx_gradient_v(0, 0, gfx_width(), gfx_height(), BG_TOP, BG_BOTTOM);
                    update_centred(&font_title, 130, WHITE, "YouGame account");
                    update_centred(&font_body, 180, WHITE, "Connecting to YouGame...");
                    update_centred(&font_small, 220, GREY, "B  cancel");
                    sum = draw_log_tail(260, 5);
                    if (sum != drawn_sum || state != last) {
                        gfx_present();
                    }
                    drawn_sum = sum;
                }
            }
            last = state;
        }
        gfx_wait_frame();
    }
}

/* (launcher_mod_start) 20XX's stage files, checked the first time */
static void mod_progress(const char* name, int done, int total)
{
    char what[96];
    snprintf(what, sizeof(what), "%s  (%d of %d)", name, done + 1, total);
    draw_progress("Checking your 20XX image", what, done, total);
}

/* This QR is always the same public URL. Account data stays on the drive. */
static void slippi_setup(void)
{
    static QrCode qr;
    static const char url[] = "https://slippi.gg/online/enable";
    int valid = qr_encode(&qr, url) == 0;
    const int scale = 5, quiet = 4, side = (qr.size + 2 * quiet) * scale;
    const int x = (gfx_width() - side) / 2;
    for (;;) {
        if (input_poll() & (IN_A | IN_B | IN_Y | IN_START))
            return;
        gfx_gradient_v(0, 0, gfx_width(), gfx_height(), BG_TOP, BG_BOTTOM);
        update_centred(&font_title, 28, WHITE, "Set up Slippi");
        update_centred(&font_body, 78, GOLD, url);
        if (valid) {
            gfx_rect(x, 112, side, side, 0xFFFFFF, 255);
            for (int r = 0; r < qr.size; r++)
                for (int c = 0; c < qr.size; c++)
                    if (qr.m[r][c])
                        gfx_rect(x + (quiet + c) * scale, 112 + (quiet + r) * scale, scale, scale, 0, 255);
        }
        update_centred(&font_body, 310, WHITE, "Sign in on the web and download user.json.");
        update_centred(&font_small, 346, WHITE, "Turn off the Wii. Save user.json to your SD or USB drive in");
        update_centred(&font_body_bold, 368, GOLD, "/apps/melee-unlocked/slippi/");
        update_centred(&font_small, 400, WHITE, "Keep it private. Restart Melee and press Z in Online Play.");
        footer("A / B  back");
        present();
    }
}

/* What online play needs before it starts; 0 when it can. YouGame signs
 * in by itself (a code on the TV): no Slippi account. */
static int online_ready_for(int provider)
{
    SlippiStatus st;
    char error[256];
    if (s_disc_state != 0) {
        message("No Melee disc image",
                "Put your NTSC 1.02 dump on the SD card or a USB drive as /apps/melee-unlocked/game.iso.",
                RED);
        return -1;
    }
    slippi_status(&st);
    if (provider == 0 && (launcher_slippi_folder() < 0 || !st.have_account)) {
        slippi_setup();
        return -1;
    }
#if 0 /* Wi-Fi plays again (2026-11-10) */
    if (s_link != SO_LINK_WIRED) {
        message("Slippi Online needs a wired connection",
                "On Wi-Fi the Wii's connection stops for a moment every 10 seconds, which makes online "
                "games stutter, so Slippi Online plays only over a LAN cable. Plug in a USB LAN adapter "
                "(one with the ASIX AX88772 chip, such as Nintendo's) and choose a wired connection in "
                "Wii Settings, Internet.",
                RED);
        return -1;
    }
#endif
    slippi_status(&st);
    if (!st.have_codeset || st.missing_shipped) {
        snprintf(error, sizeof(error), "Copy /apps/melee-unlocked/slippi from the release zip to the %s again.",
                 melee_wii_drive_name());
        message("Slippi's files are missing", error, RED);
        return -1;
    }
    if (st.need_prepare) {
        if (slippi_prepare(prepare_progress, NULL, error, sizeof(error)) < 0) {
            message("Could not make Slippi's menus", error, RED);
            return -1;
        }
    }
    return 0;
}

/* ---- settings ------------------------------------------------------------ */

enum { NEED_NONE, NEED_20XX }; /* a settings row's prerequisite */

typedef struct Row {
    const char* section;
    const char* label;
    const char* const* values;
    int count;
    int* value;
    const char* help;
    int need; /* NEED_*: the row shows only when its prerequisite is met */
} Row;

/* Whether a settings row's prerequisite is met, re-checked every frame */
static int row_shown(const Row* r, int have_20xx)
{
    switch (r->need) {
    case NEED_20XX:
        return have_20xx;
    default:
        return 1;
    }
}

static const char* const ON_OFF[] = { "Off", "On" };
static const char* const GAME_FROM[] = { "SD card", "USB drive" };
/* config.ini's input_delay= (slippi/so_config.c), and how it shows: Manual's
 * number is picked on the online character select screen (an old 1-9 is
 * Manual too) */
static const char* const DELAY_KEYS[] = { "auto", "manual", "1", "2", "3", "4", "5", "6", "7", "8", "9" };
static const char* const DELAY[] = { "Auto", "1", "2", "3", "4" };
/* the row's value (Auto, 1-4) and input_delay's key (DELAY_KEYS: 0 auto, 1 manual, 2.. "1"..) */
static int delay_row_of_key(int key)
{
    return key >= 2 && key <= 5 ? key - 1 : 0; /* (Manual, from the character screen, shows as Auto) */
}
static const char* const FIX[] = { "Off", "UCF 0.84", "UCF 0.84 (stealth)" };
static const char* const LAG[] = { "Off", "PD", "PD + half VB" };
static const char* const MODS[] = { "Off", "Stealth", "Tournament", "Friendlies" };
static const char* const STAGES[] = { "Off", "Pok\xC3\xA9mon Stadium", "All" };
static const char* const GAMEPLAY[] = { "Off", "Ledge grab limit", "Wobbling limit", "Both" };
static const char* const BUTTONS[REMAP_VALUES] = { "A", "B", "X", "Y", "Z", "L", "R", "D-pad Up", "Nothing" };
static const char* const REMAP_PORT[] = { "All", "Port 1", "Port 2", "Port 3", "Port 4" };
static const char* const SCREEN[] = { "Original 73:60", "Widescreen 16:9", "16:9, 4:3 inside", "Auto" };

static void settings_rows(LauncherSettings* s)
{
    int rumble = slippi_get_rumble(), delay = delay_row_of_key(slippi_get_choice("input_delay", DELAY_KEYS, 11));
    const int saved_delay = delay;
    int focus = 0, top = 0, focus_row = 0;
    Row rows[] = {
        { "Launcher", "Auto update", ON_OFF, 2, &s->auto_update,
          "Install a newer version by itself when the launcher starts." },
        { NULL, "Game from", GAME_FROM, 2, &s->game_from,
          "Where your Melee image is looked for first: /games (or a folder in it) or /apps/melee-unlocked." },
        { NULL, "Wii Menu channel", ON_OFF, 2, &s->channel,
          "Keep the Melee Unlocked channel on the Wii Menu: added or updated when the launcher starts." },
        { "Slippi Online", "Rumble", ON_OFF, 2, &rumble,
          "Controller rumble in online games." },
        { NULL, "Delay frames", DELAY, 5, &delay,
          "Auto uses 1 frame on wired links up to 20 ms and 2 frames otherwise." },
        { NULL, "Early inputs", ON_OFF, 2, &s->early_inputs,
          "Use opponents' mid-frame inputs (Slippi 3.7, Melee Unlocked): fewer rollbacks." },
        { NULL, "Network overlay", ON_OFF, 2, &s->net_overlay,
          "Ping, delay frames, rollbacks and a ping graph in a corner of online games." },
        { "In game", "Player tags", ON_OFF, 2, &s->dev_tag,
          "Animated DEV and rainbow GOAT tags for recognized players." },
        { NULL, "Taunt emojis", ON_OFF, 2, &s->taunt_emoji,
          "An emoji over a fighter that taunts in online games. Only you see it." },
        { NULL, "Fast polling", ON_OFF, 2, &s->fast_poll,
          "Experimental 2 ms GameCube polling. Keeps predictions separate. Off for half VB." },
        { NULL, "Bailey code", ON_OFF, 2, &s->css_code,
          "The character select's Up Up Down Down Left Right Left Right, B A code." },
        /* (no row for config.ini's delay_adjust=1, the delay following the ping during a
         * game too: slippi/so_exi.c has it, off and untested; a line in config.ini turns it on) */
        { "Buttons", "Z presses", BUTTONS, REMAP_VALUES, &s->remap[REMAP_Z],
          "What Z does in the game. For Z jump pick X or Y, and set that button to Z to swap them." },
        { NULL, "X presses", BUTTONS, REMAP_VALUES, &s->remap[REMAP_X],
          "What X does in the game." },
        { NULL, "Y presses", BUTTONS, REMAP_VALUES, &s->remap[REMAP_Y],
          "What Y does in the game." },
        { NULL, "L presses", BUTTONS, REMAP_VALUES, &s->remap[REMAP_L],
          "What L does in the game. L or R set to another button no longer light shields." },
        { NULL, "R presses", BUTTONS, REMAP_VALUES, &s->remap[REMAP_R],
          "What R does in the game. L or R set to another button no longer light shields." },
        { NULL, "A presses", BUTTONS, REMAP_VALUES, &s->remap[REMAP_A],
          "What A does in the game, its menus too." },
        { NULL, "B presses", BUTTONS, REMAP_VALUES, &s->remap[REMAP_B],
          "What B does in the game, its menus too." },
        { NULL, "D-pad Up presses", BUTTONS, REMAP_VALUES, &s->remap[REMAP_UP],
          "What D-pad Up (taunt) does in the game." },
        { NULL, "Buttons are for", REMAP_PORT, 5, &s->remap_port,
          "The controllers that use the buttons above." },
        { "Melee (offline)", "Controller fix", FIX, 3, &s->controller_fix,
          "UCF 0.84 for offline play. Online always has it." },
        { NULL, "Lag reduction", LAG, 3, &s->lag_reduction,
          "Steady input timing; half VB shows frames sooner." },
        { NULL, "PAL balance", ON_OFF, 2, &s->pal, "The PAL version's character balance." },
        { NULL, "Convenience", MODS, 4, &s->mods,
          "Slippi's Stealth, Tournament or Friendlies codes." },
        { NULL, "Frozen stages", STAGES, 3, &s->stages, "No stage transformations or hazards." },
        { NULL, "Gameplay", GAMEPLAY, 4, &s->gameplay, "Ledge grab and wobbling limits." },
        { NULL, "Screen", SCREEN, 4, &s->screen,
          "Auto follows Wii Settings. On a 4:3 TV, pick Original." },
        { NULL, "Safety", ON_OFF, 2, &s->safety, "Slippi's safety codes." },
        { NULL, "Cheats", ON_OFF, 2, &s->cheats,
          "Your Gecko codes: /apps/melee-unlocked/codes/GALE01.gct." },
        { "Slippi", "Replays", ON_OFF, 2, &s->replays,
          "Save online games as .slp files." },
        { NULL, "Console mirroring", ON_OFF, 2, &s->console,
          "Let Slippi Launcher watch this Wii." },
        { NULL, "Record Melee's games", ON_OFF, 2, &s->offline_record,
          "Replays and mirroring for Melee too. Unlocks everything." },
        { "Launcher", "Skip this screen", ON_OFF, 2, &s->skip,
          "Start the last choice right away. Hold B at startup to come back." },
        { NULL, "Diagnostics", ON_OFF, 2, &s->diagnostics,
          "Log each online game's timing to /apps/melee-unlocked/logs/diag." },
        /* only with a 20XX image */
        { "20XX", "20XX menu", ON_OFF, 2, &s->xx_menu,
          "20XX's music and looks in Slippi Online, under Extra.", NEED_20XX },
    };
    const int nrows = (int) (sizeof(rows) / sizeof(rows[0]));
    int vis[sizeof(rows) / sizeof(rows[0])];
    int have_20xx = 0;
    for (int i = 0; i < s_mod_count; i++) {
        have_20xx |= s_mods[i].is_20xx;
    }
    const int visible = 8;
    for (;;) {
        unsigned int in = input_poll();
        int x = left();
        /* rebuild the visible rows from their prerequisites each frame, keeping
         * the cursor on the same row -- rows appear and disappear live */
        int count = 0;
        focus = 0;
        for (int i = 0; i < nrows; i++) {
            if (row_shown(&rows[i], have_20xx)) {
                if (i == focus_row) {
                    focus = count;
                }
                vis[count++] = i;
            }
        }
        int pointed = pointed_row(112, 36, 32, count - top < visible ? count - top : visible, 196, 600);
        if (in & (IN_B | IN_START)) {
            break;
        }
        if (pointed >= 0) {
            focus = top + pointed;
        }
        if (in & IN_UP) {
            focus = (focus + count - 1) % count;
        }
        if (in & IN_DOWN) {
            focus = (focus + 1) % count;
        }
        focus_row = vis[focus];
        if (in & (IN_LEFT | IN_RIGHT | IN_A)) {
            Row* r = &rows[vis[focus]];
            int step = (in & IN_LEFT) ? r->count - 1 : 1;
            *r->value = (*r->value + step) % r->count;
        }
        if (focus < top) {
            top = focus;
        }
        if (focus >= top + visible) {
            top = focus - visible + 1;
        }
        background("Settings");
        for (int i = top; i < count && i < top + visible; i++) {
            int y = 112 + (i - top) * 36;
            const Row* r = &rows[vis[i]];
            const char* section = r->section;
            if (section == NULL && i == top) {
                /* scrolled: the top row still says which group it is in (Seimy 12-11: Early inputs
                 * looked like an offline setting, "Slippi Online" scrolled away above it) */
                for (int k = vis[i]; k >= 0 && section == NULL; k--) {
                    section = rows[k].section;
                }
            }
            if (section != NULL) {
                gfx_text(&font_small, x + 44, y + 7, GOLD, section);
            }
            if (i == focus) {
                gfx_round_rect(x + 196, y, 404, 32, 16, GOLD, 255);
            } else {
                gfx_round_rect(x + 196, y, 404, 32, 16, PANEL, 235);
            }
            gfx_text(&font_body, x + 210, y + 3, i == focus ? DARK : WHITE, r->label);
            {
                char value[48];
                snprintf(value, sizeof(value), "\xE2\x86\x90 %s \xE2\x86\x92", r->values[*r->value]);
                int w = gfx_text_width(&font_body_bold, value);
                gfx_text(&font_body_bold, x + 588 - w, y + 3, i == focus ? DARK : GREEN, value);
            }
        }
        gfx_round_rect(x + 40, 400, 560, 42, 10, PANEL_LIGHT, 230);
        if (gfx_text_width(&font_small, rows[vis[focus]].help) <= 536) {
            gfx_text(&font_small, x + 52, 412, WHITE, rows[vis[focus]].help);
        } else {
            text_wrapped(&font_small, x + 52, 403, 18, WHITE, rows[vis[focus]].help, 536, 2);
        }
        footer("\xE2\x86\x91\xE2\x86\x93  setting      \xE2\x86\x90\xE2\x86\x92 / A  change      B  done");
        present();
    }
    slippi_set_rumble(rumble);
    if (delay != saved_delay) {
        slippi_set_choice("input_delay", DELAY_KEYS, delay == 0 ? 0 : delay + 1);
    }
    if (slippi_get_connection() != 0) {
        slippi_set_connection(0); /* (the old Wi-Fi/Wired choice: the connection is Wii Settings' now) */
    }
}

/* A change is on the card as the page is left: a Wii switched off, or left through Exit, before the next game kept
 * the old choice. */
static void settings(LauncherSettings* s)
{
    LauncherSettings before = *s;
    settings_rows(s);
    if (memcmp(&before, s, sizeof(before)) != 0) {
        launcher_settings_save(s, LAUNCHER_SETTINGS);
    }
}

/* ---- game info ----------------------------------------------------------- */

static void verify_disc(void)
{
    static unsigned char buf[256 * 1024] __attribute__((aligned(32)));
    unsigned long long size = melee_wii_disc_size(), done = 0;
    md5_state_t md5;
    md5_byte_t digest[16];
    char hex[33], what[96];
    md5_init(&md5);
    while (done < size) {
        unsigned int n = size - done < sizeof(buf) ? (unsigned int) (size - done) : sizeof(buf);
        if (melee_wii_disc_read((unsigned int) done, buf, n) < 0) {
            snprintf(s_md5_result, sizeof(s_md5_result), "could not read the image");
            return;
        }
        md5_append(&md5, buf, (int) n);
        done += n;
        if ((done / n) % 16 == 0 || done == size) {
            snprintf(what, sizeof(what), "%llu of %llu MB", done >> 20, size >> 20);
            draw_progress("Checking the disc image (MD5)", what, (int) (done >> 20), (int) (size >> 20));
            if (input_poll() & IN_B) {
                s_md5_result[0] = 0;
                return;
            }
        }
    }
    md5_finish(&md5, digest);
    for (int i = 0; i < 16; i++) {
        snprintf(hex + i * 2, 3, "%02x", digest[i]);
    }
    snprintf(s_md5_result, sizeof(s_md5_result), "%s %s", hex,
             strcmp(hex, GALE01_R2_MD5) == 0 ? "(Melee 1.02: good)" : "(not a 1:1 Melee 1.02)");
}

static void game_info(void)
{
    for (;;) {
        unsigned int in = input_poll();
        int x = left();
        char line[160];
        SlippiStatus st;
        if (in & (IN_B | IN_START)) {
            return;
        }
        if ((in & IN_A) && s_disc_state == 0) {
            verify_disc();
            continue;
        }
        slippi_status(&st);
        background("Game info");
        gfx_round_rect(x + 40, 112, 560, 324, 14, PANEL, 235);
        snprintf(line, sizeof(line), "%s", s_disc_state == -1 ? "none found" : s_disc_path);
        gfx_text(&font_small, x + 60, 126, GREY, "Disc image");
        text_fit(&font_small, x + 200, 126, WHITE, line, 390, 1);
        snprintf(line, sizeof(line), "%s, revision %d (%s)", s_disc_id, s_disc_revision,
                 s_disc_revision == 2 ? "1.02, as Slippi needs" : "Slippi needs 1.02");
        gfx_text(&font_small, x + 60, 150, GREY, "Game");
        gfx_text(&font_small, x + 200, 150, s_disc_state == 0 ? WHITE : RED,
                 s_disc_state == 0 ? line : "not Melee");
        snprintf(line, sizeof(line), "%llu MB", melee_wii_disc_size() >> 20);
        gfx_text(&font_small, x + 60, 174, GREY, "Size");
        gfx_text(&font_small, x + 200, 174, WHITE, line);
        gfx_text(&font_small, x + 60, 198, GREY, "MD5");
        {
            /* the digest, and under it what it says of the image */
            char md5[sizeof(s_md5_result)];
            char* verdict;
            snprintf(md5, sizeof(md5), "%s", s_md5_result[0] ? s_md5_result : "A to check (about a minute)");
            verdict = strlen(md5) > 33 && md5[32] == ' ' ? md5 + 32 : NULL; /* (after the 32 digits) */
            if (verdict != NULL) {
                *verdict++ = 0;
                text_fit(&font_small, x + 200, 216, GREY, verdict, 390, 0);
            }
            text_fit(&font_small, x + 200, 198, s_md5_result[0] ? WHITE : GREY, md5, 390, 0);
        }

        gfx_text(&font_small, x + 60, 238, GREY, "Slippi account");
        if (st.have_account) {
            snprintf(line, sizeof(line), "%s (%s)", st.name, st.code);
        } else {
            snprintf(line, sizeof(line), "Link at slippi.gg/online/enable (%s)", melee_wii_drive_name());
        }
        text_fit(&font_small, x + 200, 238, st.have_account ? WHITE : RED, line, 390, 0);
        gfx_text(&font_small, x + 60, 262, GREY, "Online code");
        gfx_text(&font_small, x + 200, 262, st.have_codeset ? WHITE : RED,
                 st.have_codeset ? "netplay.gct" : "missing");
        gfx_text(&font_small, x + 60, 286, GREY, "Slippi's menus");
        gfx_text(&font_small, x + 200, 286, st.files_ready ? WHITE : GOLD,
                 st.files_ready ? "ready" : st.need_prepare ? "made at the first online start"
                                                          : "missing");
        gfx_text(&font_small, x + 60, 310, GREY, "Connection");
        gfx_text(&font_small, x + 200, 310, WHITE, s_link >= 0 ? so_link_name(s_link) : "...");
        gfx_text(&font_small, x + 60, 350, GREY,
                 "Play Unranked or Direct on YouGame or Slippi.");
        gfx_text(&font_small, x + 60, 372, GREY,
                 "Unofficial: not made or supported by Project Slippi or Nintendo.");
        footer("A  check the disc image      B  back");
        present();
    }
}

/* ---- the launcher -------------------------------------------------------- */

/* With "skip this screen": B held on a GameCube controller (looked at for a
 * moment, no screen yet) shows it all the same. With no GameCube controller
 * plugged in (a Wii without the ports), a Wii Remote's or its Classic
 * Controller's B does (input_remote_b_held). */
static int b_held(void)
{
    u32 connected = 0;
    PAD_Init();
    for (int i = 0; i < 20; i++) {
        connected |= PAD_ScanPads();
        for (int c = 0; c < 4; c++) {
            u16 b = 0;
            s8 sticks[4];
            u8 triggers[2];
            if (melee_wii_gca_read(c, &b, sticks, triggers)) { /* a Wii U's adapter */
                connected = 1;
            }
            if ((PAD_ButtonsHeld(c) | b) & PAD_BUTTON_B) {
                return 1;
            }
        }
        usleep(16000);
    }
    return connected == 0 && input_remote_b_held();
}

/* One prerequisite on the Help page: its name, whether it is met, and how to
 * meet it. Advances *y to the next row. */
static void help_item(int x, int* y, const char* label, int met, const char* how)
{
    gfx_text(&font_body, x + 60, *y, GOLD, label);
    gfx_text(&font_small, x + 470, *y + 4, met ? GREEN : GOLD, met ? "have it" : "need it");
    text_wrapped(&font_small, x + 60, *y + 24, 18, GREY, how, 500, 2);
    *y += 76;
}

/* The prerequisites and how to meet them -- Y on the main menu, at any time,
 * whether or not they are met, so a hidden item can still be understood. */
static void help_page(void)
{
    for (;;) {
        unsigned int in = input_poll();
        int x = left();
        SlippiStatus st;
        int have_20xx = 0, y = 124;
        char how[128];
        if (in & IN_A) {
            slippi_setup();
            continue;
        }
        if (in & (IN_B | IN_Y | IN_START)) {
            return;
        }
        slippi_status(&st);
        for (int i = 0; i < s_mod_count; i++) {
            have_20xx |= s_mods[i].is_20xx;
        }
        background("Help");
        gfx_round_rect(x + 40, 112, 560, 324, 14, PANEL, 235);
        help_item(x, &y, "Melee disc image", s_disc_state == 0,
                  "Your NTSC 1.02 dump, as /apps/melee-unlocked/game.iso.");
        snprintf(how, sizeof(how), "slippi.gg/online/enable  >  /apps/melee-unlocked/slippi (%s)",
                 melee_wii_drive_name());
        help_item(x, &y, "Slippi account", st.have_account, how);
        snprintf(how, sizeof(how), "From the release zip, in /apps/melee-unlocked/slippi on the %s.",
                 melee_wii_drive_name());
        help_item(x, &y, "Slippi's files", st.have_codeset && !st.missing_shipped, how);
        help_item(x, &y, "20XX image", have_20xx,
                  "A 20XX Hack Pack image on the SD card or a USB drive.");
        footer("A  Slippi setup      B / Y  back");
        present();
    }
}

/* Whether a main-menu item's prerequisites are met, so it is shown and can be
 * chosen. Re-checked every frame, so items appear and disappear live. */
/* ---- other versions (owner 12-11) ---------------------------------------------------------------
 * wize's original port and every earlier release (update.c), one started in place of this program
 * for this run: this launcher stays installed. Auto update is off while that one runs (an earlier
 * release of ours would install the newest over it at its start) and on again at this launcher's
 * next start: a file of its own says so (an earlier release rewrites settings.ini with its keys) */
static void versions_marker(char* path, int size)
{
    snprintf(path, size, "%s/versions_auto_update.txt", LAUNCHER_DIR);
}

static void versions_restore_auto_update(LauncherSettings* s)
{
    char path[96];
    FILE* f;
    versions_marker(path, sizeof(path));
    f = fopen(path, "rb");
    if (f == NULL) {
        return;
    }
    fclose(f);
    remove(path);
    if (!s->auto_update) {
        s->auto_update = 1;
        launcher_settings_save(s, LAUNCHER_SETTINGS);
        so_log("versions: back from another version: Auto update on again");
    }
}

static const char* s_versions_title = "";

static void versions_progress(const char* what, int done, int total)
{
    update_screen(s_versions_title, WHITE, what, "Please wait", done, total > 0 ? total : 1);
}

static void versions_page(LauncherSettings* s)
{
    const UpdateVersion* list = NULL;
    char error[128];
    int count, focus = 0, top = 0;
    const int visible = 7;
    if (update_net_state() != 2) {
        update_screen("Other versions", WHITE, "Waiting for the internet connection", "Please wait", 0, 0);
        update_wait(10000);
    }
    if (update_net_state() != 2) {
        update_outcome("Not online", RED, "Wii Settings > Internet > Connection Test, then try again.",
                       "Press A to continue");
        return;
    }
    update_screen("Other versions", WHITE, "Getting the list", "Please wait", 0, 0);
    count = update_versions_fetch(&list, error, sizeof(error));
    if (count <= 0) {
        update_outcome("Could not get the list", RED, error, "Press A to continue");
        return;
    }
    for (;;) {
        unsigned int in = input_poll();
        int x = left();
        int pointed = pointed_row(112, 36, 32, count - top < visible ? count - top : visible, 40, 600);
        if (in & (IN_B | IN_START)) {
            return;
        }
        if (pointed >= 0) {
            focus = top + pointed;
        }
        if (in & IN_UP) {
            focus = (focus + count - 1) % count;
        }
        if (in & IN_DOWN) {
            focus = (focus + 1) % count;
        }
        if (focus < top) {
            top = focus;
        }
        if (focus >= top + visible) {
            top = focus - visible + 1;
        }
        if (in & IN_A) {
            const UpdateVersion* v = &list[focus];
            char line[160];
            int go = 0, had_auto = s->auto_update;
            snprintf(line, sizeof(line), "This launcher (" MELEE_WII_VERSION ") stays installed: the next start from "
                                         "the Homebrew Channel is this one again.");
            update_screen(v->label, WHITE, line, "A: start it    B: back", 0, 0);
            for (;;) {
                unsigned int k = input_poll();
                if (k & IN_A) {
                    go = 1;
                    break;
                }
                if (k & (IN_B | IN_START)) {
                    break;
                }
                gfx_wait_frame();
            }
            if (!go) {
                continue;
            }
            if (had_auto) {
                char path[96];
                FILE* f;
                versions_marker(path, sizeof(path));
                f = fopen(path, "wb");
                if (f != NULL) {
                    fputs("1\n", f);
                    fclose(f);
                }
                s->auto_update = 0;
                launcher_settings_save(s, LAUNCHER_SETTINGS);
            }
            s_versions_title = v->label;
            update_run_version(v, versions_progress, error, sizeof(error)); /* (returns only when it can't) */
            if (had_auto) {
                char path[96];
                versions_marker(path, sizeof(path));
                remove(path);
                s->auto_update = 1;
                launcher_settings_save(s, LAUNCHER_SETTINGS);
            }
            update_outcome("Could not start it", RED, error, "Press A to continue");
            continue;
        }
        background("Other versions");
        text_fit(&font_small, x + 44, 84, GREY,
                 "Starts the version you pick, this time only. This launcher stays installed.", 556, 0);
        for (int i = top; i < count && i < top + visible; i++) {
            int y = 112 + (i - top) * 36;
            char ver[32];
            if (i == focus) {
                gfx_round_rect(x + 40, y, 560, 32, 16, GOLD, 255);
            } else {
                gfx_round_rect(x + 40, y, 560, 32, 16, PANEL, 235);
            }
            text_fit(&font_body, x + 54, y + 3, i == focus ? DARK : WHITE, list[i].label, 420, 0);
            snprintf(ver, sizeof(ver), "%s", list[i].version);
            gfx_text(&font_body_bold, x + 588 - gfx_text_width(&font_body_bold, ver), y + 3,
                     i == focus ? DARK : GREEN, ver);
        }
        gfx_round_rect(x + 40, 400, 560, 42, 10, PANEL_LIGHT, 230);
        text_wrapped(&font_small, x + 52, 403, 18, WHITE, list[focus].note, 536, 2);
        footer("A: start    B: back");
        present();
    }
}

static int item_shown(int i, const SlippiStatus* st)
{
    switch (i) {
    case ITEM_ONLINE:
        /* YouGame needs no Slippi account: the entry is there with the codeset */
        return s_disc_state == 0 && st->have_codeset && !st->missing_shipped;
    case ITEM_YOUGAME:
        /* with Online Play */
        return s_disc_state == 0 && st->have_codeset && !st->missing_shipped;
    case ITEM_MOD:
        return s_mod_count > 0; /* a mod (20XX) image */
    default:
        /* Melee stays visible with no disc so its "add a disc" message can
         * guide first-time setup; Settings, Game info, Exit: always */
        return 1;
    }
}

int launcher_ui(LauncherSettings* s)
{
    SlippiStatus st;
    s_disc_state = melee_wii_disc_open(s_disc_path, sizeof(s_disc_path), s_disc_id, &s_disc_revision);
    s_mod_count = mods_scan(s_mods, MAX_MODS);
    if (s_disc_state == 0 && s_disc_revision == 2) {
        melee_wii_game_check_all(1);
    }
    s_mod_pick = 0;
    s_yg_signed_in = yg_account(s_yg_name, sizeof(s_yg_name));
    /* Seimy 12-10: look for a newer release at start, in the background
     * (below the launcher's priority: the menu is not held up). Nothing is
     * installed by itself: Check for updates' line says a newer one is out,
     * and choosing it installs it. */
    update_note_last_crash(); /* (the last run's crash report: the check sends it once online) */
    update_check_start();
    for (int i = 0; i < s_mod_count; i++) {
        if (strcmp(s_mods[i].path, s->mod_path) == 0) {
            s_mod_pick = i;
        }
    }
    /* the item the cursor starts on (the last choice); the visible item list is
     * rebuilt from the prerequisites every frame in the loop below */
    int focus_item = s->mode == LAUNCH_ONLINE ? ITEM_ONLINE : s->mode == LAUNCH_MOD ? ITEM_MOD : ITEM_MELEE;
    /* Online Play opens on the service last used (Z keeps it, settings.ini's
     * provider); Slippi's without its account is YouGame's */
    if (s->provider == 0 && launcher_slippi_folder() < 0) {
        s->provider = 1;
    }
    versions_restore_auto_update(s);
    {
        void launcher_channel_ensure(int enabled);
        launcher_channel_ensure(s->channel); /* (1.2.73) the Wii Menu channel, installed or updated */
    }
    s_item_count = 0;
    int skip = s->skip && s_disc_state == 0 && !b_held();
    if (skip && s->auto_update) {
        /* (a tester 12-11: with Skip on, the menu never showed, so Auto update never ran and his Wii
         * stayed on an old version) the start's check, a few seconds; a newer release shows the menu,
         * which installs it */
        for (int waited = 0; update_state() == UPDATE_CHECKING && waited < 4000; waited += 50) {
            so_sleep_us(50000);
        }
        if (update_state() == UPDATE_AVAILABLE) {
            so_log("update: %s is out: the menu, to install it", update_version());
            skip = 0;
        }
    }
    if (skip && s->mode == LAUNCH_MOD) {
        if (s_mod_count > 0 && strcmp(s_mods[s_mod_pick].path, s->mod_path) == 0) {
            return -1; /* the same mod, as last time */
        }
        skip = 0;
    }
    if (skip && s->mode != LAUNCH_ONLINE) {
        return -1; /* nothing changed */
    }
    if (skip) {
        /* straight to Slippi Online when it has all it needs; when its menus
         * are still to be made (or something is missing), on screen */
        slippi_status(&st);
        if ((s->provider || launcher_slippi_folder() == 0) && st.have_codeset && !st.missing_shipped &&
            !st.need_prepare /* (wired-only, until 2026-11-10: && so_link_detect() == SO_LINK_WIRED) */) {
            return -1;
        }
    }
    s_link = so_link_detect();
    gfx_init();
    input_init();
    if (skip && online_ready_for(s->provider) == 0) {
        draw_progress(s->provider ? "Starting Online Play (YouGame)" : "Starting Online Play (Slippi)", " ", 0, 0);
        gfx_shutdown();
        input_hand_over();
        return -1;
    }
    slippi_status(&st);
    bailey_intro(); /* Bailey bouncing, as the launcher opens */
    for (;;) {
        unsigned int in = input_poll();
        int pointed, item, focus = 0;
        /* Auto update (owner 12-11; Settings, on): a newer release the start's check found is installed at
         * once, once a start (a failed one is left to "Updates") */
        {
            static int auto_tried;
            int melee_wii_migrating(void);
            if (!auto_tried && (s->auto_update || melee_wii_migrating()) && update_state() == UPDATE_AVAILABLE) {
                auto_tried = 1;
                so_log("update: auto update to %s", update_version());
                install_update();
            }
        }
        update_commit_sent();
        in &= ~bailey_egg_feed(in); /* the code's last B / A is the egg's, not the menu's */
        if (confirm_logs) {
            if (in & IN_B) confirm_logs = 0;
            else if (in & IN_A) {
                confirm_logs = 0;
                so_logsend_manual();
            }
            in &= IN_HOME;
        } else if (in & IN_B) {
            confirm_logs = 1;
            in &= IN_HOME;
        }
        /* rebuild the visible items from their prerequisites each frame, keeping
         * the cursor on the same item -- items appear and disappear live */
        s_item_count = 0;
        for (int i = 0; i < ITEM_COUNT; i++) {
            if (item_shown(i, &st)) {
                if (i == focus_item) {
                    focus = s_item_count;
                }
                s_items[s_item_count++] = i;
            }
        }
        pointed = pointed_row(NAV_Y, NAV_PITCH, NAV_H, s_item_count, 10 - left(), RAIL_W - 10 - left());
        if (pointed >= 0) {
            focus = pointed;
        }
        if (in & IN_UP) {
            focus = (focus + s_item_count - 1) % s_item_count;
        }
        if (in & IN_DOWN) {
            focus = (focus + 1) % s_item_count;
        }
        item = s_items[focus];
        focus_item = item;
        if (item == ITEM_ONLINE && (in & (IN_LEFT | IN_RIGHT))) {
            slippi_setup();
            continue;
        }
        if (item == ITEM_MOD && s_mod_count > 1 && (in & (IN_LEFT | IN_RIGHT))) {
            s_mod_pick = (s_mod_pick + ((in & IN_LEFT) ? s_mod_count - 1 : 1)) % s_mod_count;
        }
        if (in & IN_X) {
            settings(s);
            continue;
        }
        if (in & IN_Z) {
            game_info();
            slippi_status(&st);
            continue;
        }
        if (in & IN_Y) {
            help_page();
            continue;
        }
        if (in & (IN_A | IN_START)) {
            if (item == ITEM_MELEE) {
                if (s_disc_state != 0) {
                    message("No Melee disc image",
                            "Put your NTSC 1.02 dump on the SD card or a USB drive as /apps/melee-unlocked/game.iso.",
                            RED);
                    continue;
                }
                s->mode = LAUNCH_MELEE;
                break;
            }
            if (item == ITEM_ONLINE) {
                if (s->provider == 0 && launcher_slippi_folder() < 0) {
                    s->provider = 1; /* no Slippi account: YouGame first */
                }
                if (online_ready_for(s->provider) == 0) {
                    s->mode = LAUNCH_ONLINE;
                    break;
                }
                slippi_status(&st);
                continue;
            }
            if (item == ITEM_MOD) {
                s->mode = LAUNCH_MOD;
                snprintf(s->mod_path, sizeof(s->mod_path), "%s", s_mods[s_mod_pick].path);
                break;
            }
            if (item == ITEM_SETTINGS) {
                settings(s);
                continue;
            }
            if (item == ITEM_INFO) {
                game_info();
                slippi_status(&st);
                continue;
            }
            if (item == ITEM_UPDATE) {
                check_for_updates();
                continue;
            }
            if (item == ITEM_YOUGAME) {
                yougame_account();
                continue;
            }
            if (item == ITEM_VERSIONS) {
                versions_page(s);
                continue;
            }
            if (item == ITEM_EXIT) {
                gfx_shutdown();
                input_shutdown();
                melee_wii_exit();
            }
        }
        if (in & IN_HOME) {
            gfx_shutdown();
            input_shutdown();
            melee_wii_exit();
        }
        draw_main(focus, &st);
        bailey_egg_draw();
        present();
    }
    draw_progress(s->mode == LAUNCH_ONLINE ? (s->provider ? "Starting Online Play (YouGame)" : "Starting Online Play (Slippi)")
                  : s->mode == LAUNCH_MOD ? "Starting 20XX" : "Starting Melee", " ", 0, 0);
    /* a Check for updates still running done first: it brings the network
     * up, which the online client does too */
    update_wait(8000);
    yg_signin_cancel(); /* (a sign-in left unfinished: Online Play asks again) */
    launcher_mod_start(s, mod_progress);
    gfx_shutdown();
    input_hand_over();
    return 0;
}
