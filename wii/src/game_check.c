/* (1.2.84) The player's copy of the game, checked as the game reads it.
 *
 * Online each side computes the match from its own copy. Wrong bytes in a fighter's data or animations (a damaged
 * copy, a drive that reads a sector wrong now and then, a changed file) move that fighter to another place than at the
 * opponent's the moment they are used: a desync with no rollback near it, at every use, and at worst a crash. Slippi
 * Dolphin checks its image; here nothing did.
 *
 * Every 16 KB block of the files a match is computed from is compared with Melee 1.02's (game_crc.h), and one that
 * differs is read again: a bad read is put right before the game sees it. One that stays wrong is the copy's own: said
 * in the log, and the launcher shows the file.
 *
 * The launcher also reads all the fighters' and items' files (some 55 MB) once for each copy of the game, behind its
 * menu, so that a damaged copy is known before a game is lost to it; what it found is kept in gamecheck.txt.
 *
 * The animations then stay in the game's audio memory (ar.c), one load for as long as the character is kept. Where
 * each block went is noted, and after a game, or at a desync, they are compared again: whether memory changed them is
 * in the log, and a changed one is put back from the disc. */

#include "melee_wii.h"
#include "ogc_bridge.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <dolphin/os.h>

#include <wl/base/base.h>

int32_t LWP_JoinThread(ogc_lwp_t thethread, void** value_ptr); /* ogc/lwp.h */

#include "game_check.h"
#include "game_crc.h"

#define BLOCK 0x4000u
#define TRIES 3

void so_log(const char* format, ...) __attribute__((weak));
#define SAY(...)                                                                                     \
    do {                                                                                             \
        if (so_log != NULL) {                                                                        \
            so_log(__VA_ARGS__);                                                                     \
        }                                                                                            \
    } while (0)

enum { FOUND = 1, WRONG = 2, NOTED = 4 };
static struct {
    u32 offset;
    u8 state;
} s_file[GAME_FILES];
static int s_ready, s_off;
static u32 s_blocks, s_repaired, s_wrong; /* (since the start) */
static volatile int s_note;               /* a file newly found wrong: gamecheck.txt is due */

static u32 crc(const u8* p, u32 n)
{
    static u32 table[256];
    u32 c = 0xFFFFFFFFu;
    if (table[1] == 0) {
        for (u32 i = 0; i < 256; i++) {
            u32 v = i;
            for (int k = 0; k < 8; k++) {
                v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            }
            table[i] = v;
        }
    }
    while (n--) {
        c = table[(c ^ *p++) & 0xFF] ^ (c >> 8);
    }
    return ~c;
}

/* Another image, or the first: its files found again at the next read */
void melee_wii_game_check_reset(int mod)
{
    s_ready = 0;
    s_off = mod; /* (a mod's own image, picked as one: nothing to compare) */
}

static int ready(void)
{
    if (s_ready) {
        return 1;
    }
    if (s_off || !melee_wii_disc_has_files()) {
        return 0;
    }
    for (int i = 0; i < GAME_FILES; i++) {
        u32 size = 0;
        s_file[i].state = 0;
        if (melee_wii_disc_file(s_known[i].name, &s_file[i].offset, &size) < 0) {
            continue;
        }
        if (size == s_known[i].size) {
            s_file[i].state = FOUND;
        } else {
            /* another file under its name: nothing in it to compare */
            s_file[i].state = WRONG;
            s_file[i].offset = 0;
        }
    }
    s_ready = 1;
    return 1;
}

static u32 block_len(int f, u32 k)
{
    u32 left = s_known[f].size - k * BLOCK;
    return left < BLOCK ? left : BLOCK;
}

/* ---- the blocks in the audio memory */

#define KEPT 1024 /* 16 MiB by 16 KB */
static struct {
    u32 aram;
    u16 len, file; /* len 0: none */
    u16 block;
    u16 turn;
} s_kept[KEPT];
static struct {
    u32 main;
    u16 file, block;
    int good;
} s_read[4]; /* the last blocks read, on their way there */
static u32 s_read_next;

/* ar.c: `length` bytes from `main` to the audio memory at `aram` (interrupts off) */
void melee_wii_game_check_aram(u32 main, u32 aram, u32 length)
{
    u32 slot = aram / BLOCK, to = (aram + length - 1) / BLOCK;
    if (length == 0 || to >= KEPT) {
        return;
    }
    for (u32 i = slot != 0 ? slot - 1 : 0; i <= to; i++) {
        if (s_kept[i].len != 0 && s_kept[i].aram < aram + length && aram < s_kept[i].aram + s_kept[i].len) {
            s_kept[i].len = 0; /* written over */
            s_kept[i].turn++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (s_read[i].good && ((s_read[i].main ^ main) & 0x3FFFFFFFu) == 0) {
            u32 n = block_len(s_read[i].file, s_read[i].block);
            s_read[i].good = 0;
            if (length >= n && length < n + 32) {
                s_kept[slot].aram = aram;
                s_kept[slot].file = s_read[i].file;
                s_kept[slot].block = s_read[i].block;
                s_kept[slot].turn++;
                s_kept[slot].len = (u16) n;
            }
            return;
        }
    }
}

static volatile int s_look; /* 1 after a game, 2 at a desync */
static struct {
    int why; /* 0: none under way */
    u32 at, blocks, changed, back;
    char first[48];
} s_pass;

int melee_wii_game_check_due(void)
{
    return s_look != 0 || s_pass.why != 0 || s_note;
}

/* slippi/so_exi.c. The disc's thread does it (melee_wii_game_check_run) */
void melee_wii_game_check_look(int why)
{
    if (s_look < why) {
        s_look = why;
    }
    melee_wii_dvd_wake();
}

static void look_at(u32 i)
{
    static u8 again[BLOCK] __attribute__((aligned(32)));
    u8* aram = melee_wii_aram();
    u32 at = s_kept[i].aram, n = s_kept[i].len, want;
    u16 turn = s_kept[i].turn;
    int f = s_kept[i].file, k = s_kept[i].block;
    if (n == 0 || aram == NULL) {
        return;
    }
    want = s_crc[s_known[f].first + k];
    s_pass.blocks++;
#ifdef GAME_CHECK_TEST /* tests: memory that changed */
    if (s_pass.blocks % 40 == 3) {
        aram[at + n / 2] ^= 0x10;
    }
#endif
    if (crc(aram + at, n) != want && s_kept[i].turn == turn && s_kept[i].len == n) {
        if (s_pass.changed++ == 0) {
            snprintf(s_pass.first, sizeof(s_pass.first), "%s +0x%x", s_known[f].name, (unsigned) (k * BLOCK));
        }
        if (melee_wii_disc_read(s_file[f].offset + k * BLOCK, again, n) == 0 && crc(again, n) == want) {
            BOOL enabled = OSDisableInterrupts();
            if (s_kept[i].turn == turn && s_kept[i].len == n) {
                memcpy(aram + at, again, n);
                DCFlushRange(aram + at, n);
                s_pass.back++;
            }
            OSRestoreInterrupts(enabled);
        }
    }
    usleep(500); /* (this thread is above the game's) */
}

static void look_end(void)
{
    char bad[96];
    int n = melee_wii_game_check_bad(bad, sizeof(bad), 1);
    if (s_pass.changed != 0) {
        SAY("game files: %u of %u blocks of the fighters' animations CHANGED in memory (first %s); %u put back",
            (unsigned) s_pass.changed, (unsigned) s_pass.blocks, s_pass.first, (unsigned) s_pass.back);
    }
    SAY("game files%s: %u blocks read, %u read again and then right, %u not Melee 1.02's%s%s; in memory %u blocks of "
        "animations, %u changed", s_pass.why == 2 ? " (at the desync)" : "", (unsigned) s_blocks,
        (unsigned) s_repaired, (unsigned) s_wrong, n != 0 ? ": " : "", bad, (unsigned) s_pass.blocks,
        (unsigned) s_pass.changed);
    s_pass.why = 0;
}

/* ---- the reads */

/* dvd.c, after a read of the game's image, before the game has it */
void melee_wii_game_check(u32 offset, void* dst, u32 len, int (*again)(u32 offset, void* dst, u32 len))
{
    int f;
    u32 rel, k;
    if (!ready()) {
        return;
    }
    for (f = 0; f < GAME_FILES; f++) {
        if ((s_file[f].state & FOUND) && offset >= s_file[f].offset && offset < s_file[f].offset + s_known[f].size) {
            break;
        }
    }
    if (f == GAME_FILES) {
        return;
    }
    rel = offset - s_file[f].offset;
    for (k = (rel + BLOCK - 1) / BLOCK; k * BLOCK < s_known[f].size && k * BLOCK + block_len(f, k) <= rel + len; k++) {
        u8* p = (u8*) dst + (k * BLOCK - rel);
        u32 n = block_len(f, k), want = s_crc[s_known[f].first + k], got, was;
#ifdef GAME_CHECK_TEST /* tests: a read that comes back wrong, once */
        static u32 reads;
        if (++reads % 7 == 0) {
            p[n / 2] ^= 0x10;
        }
#endif
        got = was = crc(p, n);
        int tries = 0, same = 1;
        s_blocks++;
        while (got != want && tries < TRIES && !(s_file[f].state & WRONG)) {
            if (tries++ != 0) {
                usleep(20000);
            }
            if (again(offset + (k * BLOCK - rel), p, n) != 0) {
                continue;
            }
            got = crc(p, n);
            same &= got == was;
        }
        if (got == want) {
            u32 i = s_read_next++ % 4;
            if (tries != 0) {
                s_repaired++;
                if (s_repaired <= 6) { /* (the count is in the line after each game) */
                    SAY("game files: %s +0x%x was read wrong, then right (%d more reads): put right", s_known[f].name,
                        (unsigned) (k * BLOCK), tries);
                }
            }
            s_read[i].good = 0;
            s_read[i].main = (u32) p;
            s_read[i].file = (u16) f;
            s_read[i].block = (u16) k;
            s_read[i].good = 1;
            continue;
        }
        s_wrong++;
        if (!(s_file[f].state & WRONG)) {
            s_file[f].state |= WRONG;
            s_note |= !s_known[f].look;
            SAY("game files: %s +0x%x is not Melee 1.02's (%s): %s", s_known[f].name, (unsigned) (k * BLOCK),
                same ? "the same at each read" : "another at each read: the drive",
                s_known[f].look ? "a changed look" : "a damaged or changed copy, online games can desync");
        }
    }
}

/* The files found wrong, by name ("PlFxAJ.dat, PlCo.dat"): how many (looks too, or not) */
int melee_wii_game_check_bad(char* out, int size, int looks)
{
    int n = 0, at = 0;
    out[0] = '\0';
    for (int i = 0; i < GAME_FILES; i++) {
        if ((s_file[i].state & WRONG) && (looks || !s_known[i].look)) {
            if (at < size - 20) {
                at += snprintf(out + at, size - at, "%s%s", n != 0 ? ", " : "", s_known[i].name);
            }
            n++;
        }
    }
    return n;
}

const char* melee_wii_app_dir(void);

/* ---- gamecheck.txt: "2 size time created next", then a line for each bad file */

static u32 s_next = 0; /* the files before this one are checked, for this copy */

static void list_path(char* out, int size)
{
    snprintf(out, size, "%s/gamecheck.txt", melee_wii_app_dir());
}

static void list_write(void)
{
    char path[80];
    u32 st[3];
    FILE* f;
    if (melee_wii_disc_stamp(st) < 0) {
        return;
    }
    list_path(path, sizeof(path));
    f = fopen(path, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f, "2 %u %u %u %u\n", (unsigned) st[0], (unsigned) st[1], (unsigned) st[2], (unsigned) s_next);
    for (int i = 0; i < GAME_FILES; i++) {
        if ((s_file[i].state & WRONG) && !s_known[i].look) {
            fprintf(f, "%s\n", s_known[i].name);
        }
    }
    fclose(f);
}

/* The disc's thread, with no read waiting */
void melee_wii_game_check_run(void)
{
    if (s_note) {
        s_note = 0;
        list_write();
    }
    if (s_look != 0) {
        memset(&s_pass, 0, sizeof(s_pass));
        s_pass.why = s_look;
        s_look = 0;
    }
    /* as far as it gets before the game wants the disc (its music comes from there, in the middle of a game) */
    while (s_pass.why != 0 && s_look == 0 && !melee_wii_dvd_waiting()) {
        if (s_pass.at == KEPT) {
            look_end();
        } else {
            look_at(s_pass.at++);
        }
    }
}

/* ---- the launcher's own look at the whole copy */

static ogc_lwp_t s_all;
static volatile int s_all_stop, s_all_on;

/* 1: right; 0: wrong (noted by the read); -1: stopped */
static int read_file(int i)
{
    static u8 buf[BLOCK] __attribute__((aligned(32)));
    if (!(s_file[i].state & FOUND)) {
        return !(s_file[i].state & WRONG);
    }
    for (u32 k = 0; k * BLOCK < s_known[i].size && !(s_file[i].state & WRONG); k++) {
        if (s_all_stop) {
            return -1;
        }
        if (melee_wii_disc_read(s_file[i].offset + k * BLOCK, buf, block_len(i, k)) < 0) {
            return 1; /* (a drive that does not answer: said by the reads themselves) */
        }
    }
    return !(s_file[i].state & WRONG);
}

static void* all_main(void* arg)
{
    char path[80], line[64], bad[96];
    unsigned have[5] = { 0 };
    u32 st[3], first;
    FILE* f;
    int listed = 0, still = 0, n;
    (void) arg;
    if (melee_wii_disc_stamp(st) < 0) {
        return NULL;
    }
    list_path(path, sizeof(path));
    f = fopen(path, "r");
    if (f != NULL) {
        if (fgets(line, sizeof(line), f) != NULL) {
            sscanf(line, "%u %u %u %u %u", &have[0], &have[1], &have[2], &have[3], &have[4]);
        }
        while (fgets(line, sizeof(line), f) != NULL && !s_all_stop) {
            line[strcspn(line, "\r\n")] = '\0';
            for (int i = 0; i < GAME_FILES; i++) {
                /* found wrong before: looked at first, at each start (copied again, it is right now) */
                if (strcmp(line, s_known[i].name) == 0) {
                    listed++;
                    still += read_file(i) == 0;
                }
            }
        }
        fclose(f);
    }
    if (s_all_stop) {
        return NULL; /* (the list stays as it is) */
    }
    s_next = have[0] == 2 && have[1] == st[0] && have[2] == st[1] && have[3] == st[2] && still == listed ? have[4] : 0;
    first = s_next;
    for (; s_next < GAME_FILES && !s_all_stop; s_next++) {
        if (!s_known[s_next].look && read_file((int) s_next) < 0) {
            break;
        }
    }
    s_note = 0; /* (written here) */
    if (s_next != first || still != listed) {
        list_write();
    }
    n = melee_wii_game_check_bad(bad, sizeof(bad), 0);
    if (n != 0) {
        SAY("game files: %d of the fighters' and items' files are not Melee 1.02's: %s: copy the game again", n, bad);
    } else if (s_next == GAME_FILES) {
        SAY("game files: the fighters' and items' files are all Melee 1.02's%s", first == GAME_FILES ? " (checked before)" : "");
    } else {
        SAY("game files: checked %u of %u so far, all right; the rest at the next start", (unsigned) s_next,
            (unsigned) GAME_FILES);
    }
    return NULL;
}

/* The menu is up: behind it, below its thread. Stopped as it is left; the next start goes on from there */
void melee_wii_game_check_all(int on)
{
    if (on && !s_all_on && ready()) {
        s_all_stop = 0;
        s_all_on = LWP_CreateThread(&s_all, all_main, NULL, NULL, 16 * 1024, 30) == 0;
    } else if (!on && s_all_on) {
        s_all_stop = 1;
        LWP_JoinThread(s_all, NULL);
        s_all_on = 0;
    }
}
