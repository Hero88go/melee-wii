#include <strings.h>
#include <dirent.h>
/* The program's start: the console's services (wiilib's platform layer over
 * libogc), then the game's own main (gm/gmmain.c, built as melee_main) */

#include "melee_wii.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>

#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include <wl/base/base.h>
#include <wl/platform/platform.h>
#include <wl/platform/stop.h>

/* libogc's sbrk takes MEM2 for newlib's malloc while this is set (its own
 * definition, weak, is 0) */
extern u32 MALLOC_MEM2;

int melee_main(void);

#ifdef MELEE_ORIG_CODE
/* launcher.c: what the player chose (Slippi's online mode, its codes), and
 * its start (wii/src/slippi/so_wii.c) */
void melee_wii_launch(void);
#endif

#ifdef MELEE_ORIG_CODE
/* The game as the decomp's MWCC build links it (wii/tools/orig_image.py): its
 * DOL's sections are where the GameCube has them; the port's main() clears
 * its zero-initialised ranges, has the SDK's entry points the port replaces
 * branch to the port's functions, and runs its static constructors */
typedef struct MeleePatch {
    u32 site;
    void* target;
} MeleePatch;
typedef struct MeleeTramp {
    u32 site;
    void* target;
    u32 size; /* the function's */
} MeleeTramp;
extern const MeleeTramp melee_tramp_table[];
extern const MeleePatch melee_call_table[];
extern const u32 melee_zero_table[][2];
/* the DOL's sections under the Wii's globals at 0x80003100: {address, size,
 * bytes}, copied there once libogc has started */
typedef struct MeleeLate {
    u32 address;
    u32 size;
    const void* bytes;
} MeleeLate;
extern const MeleeLate melee_late_table[];
extern void (*const __melee_ctors_start[])(void);
extern void (*const __melee_ctors_end[])(void);
extern u8 __melee_image_start[];
extern u8 __melee_image_end[];

/* Code the port puts in MEM1, in the game's reach (the island: MetroTRK's
 * code, which nothing calls; wii/tools/orig_image.py): the veneers below, and
 * Gecko codes' blocks (gecko.c) */
extern u32 __melee_island_start[];
extern u32 __melee_island_end[];
static u32* s_island = __melee_island_start;

/* MetroTRK's TRK_flush_cache, which Slippi's bootloader (its online boot
 * code at 80375380) calls by address after writing each code of the codeset
 * into the game: kept, a jump to the port's flush, and never given out (1.2.51:
 * the island's contents there ran instead, and moved by Player tags' veneers,
 * crashed real Wiis at the game's start) */
#define TRK_FLUSH_CACHE 0x80328F50u
#define TRK_FLUSH_KEPT 32u
static int s_trk_flush_made;

static void trk_flush_cache(void* address, u32 size)
{
    DCFlushRange(address, size);
    ICInvalidateRange(address, size);
}

static int trk_flush_in_island(void)
{
    return TRK_FLUSH_CACHE >= (u32) __melee_island_start &&
           TRK_FLUSH_CACHE + TRK_FLUSH_KEPT <= (u32) __melee_island_end;
}

static void trk_flush_make(void)
{
    s_trk_flush_made = 1;
    if (!trk_flush_in_island()) {
        return;
    }
    volatile u32* v = (volatile u32*) TRK_FLUSH_CACHE;
    u32 t = (u32) trk_flush_cache;
    v[0] = 0x3D800000 | (((t + 0x8000) >> 16) & 0xFFFF); /* lis r12, t@ha */
    v[1] = 0x398C0000 | (t & 0xFFFF);                    /* addi r12, r12, t@l */
    v[2] = 0x7D8903A6;                                   /* mtctr r12 */
    v[3] = 0x4E800420;                                   /* bctr */
    DCFlushRange((void*) TRK_FLUSH_CACHE, TRK_FLUSH_KEPT);
    ICInvalidateRange((void*) TRK_FLUSH_CACHE, TRK_FLUSH_KEPT);
}

/* the island's room before TRK_flush_cache from `from` (fused.c), 0 past it */
unsigned int melee_wii_island_before_kept(unsigned int from)
{
    return trk_flush_in_island() && from < TRK_FLUSH_CACHE ? TRK_FLUSH_CACHE - from : 0;
}

void* melee_wii_island_alloc(u32 size)
{
    u8* p = (u8*) s_island;
    if (!s_trk_flush_made) {
        trk_flush_make();
    }
    size = (size + 3) & ~3u;
    if (trk_flush_in_island() && (u32) p < TRK_FLUSH_CACHE + TRK_FLUSH_KEPT && (u32) p + size > TRK_FLUSH_CACHE) {
        p = (u8*) (TRK_FLUSH_CACHE + TRK_FLUSH_KEPT); /* (the room before it left for fused.c) */
    }
    if (p + size > (u8*) __melee_island_end) {
        return NULL;
    }
    s_island = (u32*) (p + size);
    return p;
}

/* Where the island's next block would go (fused.c: the code before it) */
u32* melee_wii_island_next(void)
{
    return s_island;
}

void melee_wii_watch_note(u32 addr, u32 len) __attribute__((weak)); /* diag_watch.c */

void melee_wii_put_branch(u32 site, void* target, u32 link)
{
    s32 disp = (s32) ((u32) target - site);
    if (disp < -0x2000000 || disp >= 0x2000000) {
        /* The port's code is in MEM2, out of a branch's reach: a veneer in
         * MEM1 jumps there; r12 is free at a call */
        u32* v = melee_wii_island_alloc(16);
        if (v == NULL) {
            melee_wii_fatal("Out of room for the veneers to the port's code");
        }
        u32 t = (u32) target;
        v[0] = 0x3D800000 | (((t + 0x8000) >> 16) & 0xFFFF); /* lis r12, t@ha */
        v[1] = 0x398C0000 | (t & 0xFFFF);                    /* addi r12, r12, t@l */
        v[2] = 0x7D8903A6;                                   /* mtctr r12 */
        v[3] = 0x4E800420;                                   /* bctr */
        DCFlushRange(v, 16);
        ICInvalidateRange(v, 16);
        disp = (s32) ((u32) v - site);
    }
    *(volatile u32*) site = 0x48000000 | ((u32) disp & 0x03FFFFFC) | link;
    if (melee_wii_watch_note != NULL) {
        melee_wii_watch_note(site, 4);
    }
}

#define put_branch melee_wii_put_branch

static u32 be32(const u8* p)
{
    return ((u32) p[0] << 24) | ((u32) p[1] << 16) | ((u32) p[2] << 8) | p[3];
}

/* tramp.S: an SDK function the game calls that the port doesn't have */
void melee_wii_sdk_missing(const char* name)
{
    melee_wii_fatal("The game called %s, which the port doesn't have.", name);
}

/* The game's memset, __fill_mem and memcpy (MSL, at the start of its .init:
 * 0x80003100-0x80003244, then TRK's copies of them to 0x80003298) are where a
 * Wii keeps its own globals: the memory and IOS versions libogc reads, and
 * words IOS writes while it runs (a Wii's at 0x800031A0 landed in
 * __fill_mem's loop: an illegal instruction at the game's first big memset).
 * The port leaves that memory to the Wii and runs the three from a copy in
 * the island, every call to them moved there (libc_relocate). */
#define WII_LOW_LO 0x80003100u
#define WII_LOW_HI 0x80003298u
#define LIBC_LO 0x80003100u
#define LIBC_HI 0x80003244u

static const u8* s_init_bytes; /* the game's (or a mod's) .init, as its DOL has it */
static u32* s_libc;            /* the three, in the island */

/* Copies a section of the game's image to its place, but for the Wii's
 * globals */
static void copy_section(u32 address, const u8* bytes, u32 size)
{
    u32 end = address + size;
    if (address == WII_LOW_LO) {
        s_init_bytes = bytes;
    }
    if (address < WII_LOW_HI && end > WII_LOW_LO) {
        if (address < WII_LOW_LO) {
            memcpy((void*) address, bytes, WII_LOW_LO - address);
        }
        if (end > WII_LOW_HI) {
            memcpy((void*) WII_LOW_HI, bytes + (WII_LOW_HI - address), end - WII_LOW_HI);
        }
        return;
    }
    memcpy((void*) address, bytes, size);
}

/* The game's image as it starts: the sections below 0x80003F00 (late: over
 * libogc's low memory until now), and its zero-initialized data */
static void image_copy(void)
{
    for (const MeleeLate* l = melee_late_table; l->size != 0; l++) {
        copy_section(l->address, l->bytes, l->size);
    }
    for (int i = 0; melee_zero_table[i][1] != 0; i++) {
        memset((void*) melee_zero_table[i][0], 0,
               melee_zero_table[i][1] - melee_zero_table[i][0]);
    }
}

/* The game's (and a mod's) branches to the three, over [lo, hi): to the copy */
static int libc_retarget(u32 lo, u32 hi)
{
    int n = 0;
    for (u32 a = lo; a < hi; a += 4) {
        u32 w = *(volatile u32*) a;
        s32 d;
        u32 t;
        if ((w & 0xFC000002) != 0x48000000) { /* b, bl (relative) */
            continue;
        }
        d = (s32) (w & 0x03FFFFFC);
        if (d & 0x02000000) {
            d -= 0x04000000;
        }
        t = a + (u32) d;
        if (t < LIBC_LO || t >= LIBC_HI) {
            continue;
        }
        d = (s32) ((u32) s_libc + (t - LIBC_LO) - a);
        *(volatile u32*) a = 0x48000000 | ((u32) d & 0x03FFFFFC) | (w & 1);
        n++;
    }
    return n;
}

static void libc_relocate(void)
{
    int n;
    if (s_init_bytes == NULL) {
        return;
    }
    s_libc = melee_wii_island_alloc(LIBC_HI - LIBC_LO);
    if (s_libc == NULL) {
        melee_wii_fatal("Out of room for the game's memset and memcpy");
    }
    /* (their branches are among themselves: the copy runs anywhere) */
    memcpy(s_libc, s_init_bytes, LIBC_HI - LIBC_LO);
    DCFlushRange(s_libc, LIBC_HI - LIBC_LO);
    ICInvalidateRange(s_libc, LIBC_HI - LIBC_LO);
    /* the rest of .init (a mod's code may be there), then the game's text */
    n = libc_retarget(WII_LOW_HI, 0x80005520u) + libc_retarget(0x80005940u, 0x803B7240u);
    melee_wii_libc_guard();
    WL_LOG_I("melee", "memset and memcpy at %p (%d calls moved there)", s_libc, n);
}

/* Code the game loads with its data (Slippi's SlippiCSS.dat) has its calls
 * to the three made when it loads, to their old places: one branch word at
 * each of their starts (three of the Wii's words: the system watch thread
 * puts them back if IOS writes them), and a fall-back in the exception
 * handler (stall.c) for whatever still runs there */
static const u32 s_libc_entries[] = { 0x80003100u, 0x80003130u, 0x800031F4u };

void melee_wii_libc_guard(void)
{
    if (s_libc == NULL) {
        return;
    }
    for (unsigned i = 0; i < sizeof(s_libc_entries) / sizeof(s_libc_entries[0]); i++) {
        u32 a = s_libc_entries[i];
        u32 want = 0x48000000u | (((u32) s_libc + (a - LIBC_LO) - a) & 0x03FFFFFCu);
        if (*(volatile u32*) a != want) {
            *(volatile u32*) a = want;
            DCFlushRange((void*) (a & ~31u), 32);
            ICInvalidateRange((void*) (a & ~31u), 32);
        }
    }
}

/* Where code that runs at `pc` (in the three's old place) runs now, or 0 */
unsigned int melee_wii_libc_moved(unsigned int pc)
{
    if (s_libc == NULL || pc < LIBC_LO || pc >= LIBC_HI) {
        return 0;
    }
    return (u32) s_libc + (pc - LIBC_LO);
}

/* Gecko codes call the three by address (lis rX, 0x8000; ori or addi rX, rX,
 * low): those pairs, moved to the copy; how many */
int melee_wii_libc_fix_code(unsigned int* words, unsigned int count)
{
    int n = 0;
    if (s_libc == NULL) {
        return 0;
    }
    for (u32 i = 0; i + 1 < count; i++) {
        u32 w = words[i];
        u32 rx;
        if ((w & 0xFC1FFFFFu) != 0x3C008000u) { /* lis rX, 0x8000 */
            continue;
        }
        rx = (w >> 21) & 31;
        for (u32 j = 1; j <= 3 && i + j < count; j++) {
            u32 w2 = words[i + j], op = w2 >> 26, t, nt;
            if ((op != 24 && op != 14) || ((w2 >> 21) & 31) != rx || ((w2 >> 16) & 31) != rx) {
                continue;
            }
            t = 0x80000000u | (w2 & 0xFFFF);
            if ((op == 14 && (w2 & 0x8000)) || t < LIBC_LO || t >= LIBC_HI) {
                break;
            }
            nt = (u32) s_libc + (t - LIBC_LO);
            words[i] = (w & 0xFFFF0000u) | (op == 24 ? nt >> 16 : (nt + 0x8000) >> 16);
            words[i + j] = (w2 & 0xFFFF0000u) | (nt & 0xFFFF);
            n++;
            break;
        }
    }
    return n;
}

/* The game's own words where the port puts its branches (each trampoline's
 * 16 bytes, each call's word), kept at the start: a mod whose code is there
 * (20XX's in THPDec and MCC, which the port replaces) keeps it */
static u32* s_tramp_orig;
static u32* s_call_orig;
static int s_mod_loaded;

static void keep_originals(void)
{
    int n = 0, m = 0;
    for (const MeleeTramp* p = melee_tramp_table; p->site != 0; p++) {
        n++;
    }
    for (const MeleePatch* p = melee_call_table; p->site != 0; p++) {
        m++;
    }
    s_tramp_orig = malloc(n * 16 + 4);
    s_call_orig = malloc(m * 4 + 4);
    if (s_tramp_orig != NULL) {
        int i = 0;
        for (const MeleeTramp* p = melee_tramp_table; p->site != 0; p++, i++) {
            memcpy(&s_tramp_orig[i * 4], (const void*) p->site, p->size >= 16 ? 16 : 4);
        }
    }
    if (s_call_orig != NULL) {
        int i = 0;
        for (const MeleePatch* p = melee_call_table; p->site != 0; p++, i++) {
            s_call_orig[i] = *(const u32*) p->site;
        }
    }
}

/* After a mod's DOL: is the site still the game's own? */
static int site_vanilla(const u32* orig, u32 site, u32 bytes)
{
    return !s_mod_loaded || orig == NULL || memcmp(orig, (const void*) site, bytes) == 0;
}

/* hud.c: the DEV tag's two calls in the name tags' step. Patched only when
 * Settings' DEV tag is on (a tester and Seimy 12-11: a crash at every
 * game start on a real Wii since the build that added them) */
void melee_wii_tag_coords(void);
void melee_wii_tag_screen(void);

void melee_wii_dev_tag_patch(void)
{
    for (const MeleePatch* p = melee_call_table; p->site != 0; p++) {
        if (p->target == (void*) melee_wii_tag_coords || p->target == (void*) melee_wii_tag_screen) {
            put_branch(p->site, p->target, 1);
            DCFlushRange((void*) (p->site & ~31u), 32);
            ICInvalidateRange((void*) (p->site & ~31u), 32);
        }
    }
}

/* The port's changes to the game's code: the SDK functions it replaces jump
 * to its own, and the calls it takes over */
static void image_patch(void)
{
    int i = 0, kept = 0;
    libc_relocate();
    for (const MeleeTramp* p = melee_tramp_table; p->site != 0; p++, i++) {
        if (!site_vanilla(s_tramp_orig ? &s_tramp_orig[i * 4] : NULL, p->site, p->size >= 16 ? 16 : 4)) {
            kept++;
            continue;
        }
        if (p->size >= 16) {
            /* the jump in full at the function's start: lis r12; addi r12;
             * mtctr r12; bctr (r12 is free at a call) */
            volatile u32* v = (volatile u32*) p->site;
            u32 t = (u32) p->target;
            v[0] = 0x3D800000 | (((t + 0x8000) >> 16) & 0xFFFF);
            v[1] = 0x398C0000 | (t & 0xFFFF);
            v[2] = 0x7D8903A6;
            v[3] = 0x4E800420;
        } else {
            put_branch(p->site, p->target, 0);
        }
    }
    i = 0;
    for (const MeleePatch* p = melee_call_table; p->site != 0; p++, i++) {
        if (p->target == (void*) melee_wii_tag_coords || p->target == (void*) melee_wii_tag_screen) {
            continue; /* the DEV tag's: only when it is on (melee_wii_dev_tag_patch) */
        }
        if (!site_vanilla(s_call_orig ? &s_call_orig[i] : NULL, p->site, 4)) {
            kept++;
            continue;
        }
        put_branch(p->site, p->target, 1);
    }
    if (kept != 0) {
        WL_LOG_I("melee", "the mod's code is where %d of the port's branches go: kept", kept);
    }
    DCFlushRange(__melee_image_start, __melee_image_end - __melee_image_start);
    ICInvalidateRange(__melee_image_start, __melee_image_end - __melee_image_start);
}

/* The launcher, for a modded game on its own disc (20XX): that disc's
 * executable instead of the game's, before the game starts. A mod's DOL is
 * the 1.02 DOL changed in place (its code in the game's unused regions), so
 * its sections are where the game's are; the port's changes go on top again
 * (a mod's changes to the SDK functions the port replaces are left out, as
 * Gecko codes' are). Returns 0, or < 0 for a DOL that doesn't fit. */
static void orig_ctors(void);
void melee_wii_watch_start(void);

int melee_wii_image_load_dol(const u8* dol, u32 size)
{
    if (size < 0x100) {
        return -1;
    }
    for (int i = 0; i < 18; i++) {
        u32 off = be32(dol + i * 4), addr = be32(dol + 0x48 + i * 4), len = be32(dol + 0x90 + i * 4);
        if (len == 0) {
            continue;
        }
        if (off + len > size || addr < 0x80003100 || addr + len > (u32) __melee_image_end) {
            WL_LOG_E("melee", "the DOL's section %d (%08x, %u bytes) is outside the game's image",
                     i, (unsigned) addr, (unsigned) len);
            return -2;
        }
    }
    image_copy();
    s_mod_loaded = 1;
    for (int i = 0; i < 18; i++) {
        u32 off = be32(dol + i * 4), addr = be32(dol + 0x48 + i * 4), len = be32(dol + 0x90 + i * 4);
        if (len == 0) {
            continue;
        }
        copy_section(addr, dol + off, len);
    }
    trk_flush_make(); /* (the DOL brought TRK's own back, longer than the room kept for the jump) */
    image_patch();
    orig_ctors(); /* (the data they set up is the DOL's now) */
    return 0;
}

static void orig_boot(void)
{
    image_copy();
    keep_originals();
    image_patch();

    /* The paired singles and their quantized loads, as the GameCube's start
     * (__OSPSInit) leaves them: HID2's PSE and LSQE, every GQR 0 */
    u32 hid2;
    __asm__ volatile("mfspr %0, 920" : "=r"(hid2));
    hid2 |= 0xA0000000;
    __asm__ volatile("mtspr 920, %0" ::"r"(hid2));
    __asm__ volatile("mtspr 912, %0\n\tmtspr 913, %0\n\tmtspr 914, %0\n\t"
                     "mtspr 915, %0\n\tmtspr 916, %0\n\tmtspr 917, %0\n\t"
                     "mtspr 918, %0\n\tmtspr 919, %0\n\tisync" ::"r"(0));
}

static void orig_ctors(void)
{

    for (void (*const* f)(void) = __melee_ctors_start; f < __melee_ctors_end; f++) {
        if (*f != NULL) {
            (*f)();
        }
    }
}
#else
/* The game's zero-initialized data, laid out as on the GameCube
 * (wii/tools/data_layout.py): outside the .bss that libogc's start clears */
extern u8 __melee_bss_start[];
extern u8 __melee_bss_end[];

/* MSL/trigf.c's table, which MWCC's start-up code fills (the static
 * constructors in .ctors) */
void __sinit_trigf_c(void);
#endif

/* The boot's log, line by line: the log's own thread writes once a second,
 * so a boot that stops would lose its last lines. Until the game's first
 * scenes, the main thread's lines are written at once (with its interrupts
 * on: the write takes a lock). */
static lwp_t s_main_thread = LWP_THREAD_NULL;
static volatile int s_log_sync = 1;

void melee_wii_log_point(void)
{
    u32 msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    if (s_log_sync && (msr & 0x8000) && LWP_GetSelf() == s_main_thread) {
        u64 start = gettime();
        u32 ms;
        wl_platform_log_flush();
        ms = diff_msec(start, gettime());
        if (ms > 250) {
            /* a slow card (or IOS busy): the game is not held up by its
             * lines again; the log's own thread writes them */
            s_log_sync = 0;
            WL_LOG_W("melee", "log: a write to the card took %u ms: the start's lines are written once a second", (unsigned) ms);
        }
    }
}

void melee_wii_log_sync_end(void)
{
    melee_wii_log_point();
    s_log_sync = 0;
}

void melee_wii_exit(void)
{
    wl_platform_exit(WL_EXIT_LOADER);
}

/* Leaving (the reset or power button, the game's OSResetSystem, a stop
 * screen): what the game set going is stopped first, before the platform's
 * own steps (the log written out, the card unmounted) and the jump back to
 * the loader. Left alone, the audio interface's DMA plays its last 5 ms over
 * and over and the DSP goes on running AX while the Homebrew Channel loads;
 * a disc read would go on from the SD card as it is unmounted; rollback's
 * page table would still be mapping MEM1; and Slippi's socket open in IOS.
 * The loader's stub (0x80001800, "STUBHAXX", where libogc's exit jumps) is
 * put back as it was at the start, should anything have written over it. */
#define LOADER_STUB 0x80001800u
#define LOADER_STUB_SIZE 0x1800u /* up to the game's image, 0x80003100 */
static u8 s_loader_stub[LOADER_STUB_SIZE] __attribute__((aligned(32)));
static int s_have_loader_stub;

void AIStopDMA(void);
void melee_wii_dvd_stop(void);
void melee_wii_gca_stop(void); /* gcadapter.c */
int melee_wii_gca_used(void);
int mu_lan_active(void) __attribute__((weak));
void so_socket_close(void) __attribute__((weak));

static void keep_loader_stub(void)
{
    if (memcmp((const void*) (LOADER_STUB + 4), "STUBHAXX", 8) == 0) {
        memcpy(s_loader_stub, (const void*) LOADER_STUB, LOADER_STUB_SIZE);
        s_have_loader_stub = 1;
    }
}

/* Tests (sd:/apps/melee-unlocked/exittest): a loader's stub as the Homebrew Channel
 * leaves one, here a branch to itself, and the reset button's exit 20 s on,
 * from the watcher's thread as the button's: where the CPU ends up (Dolphin's
 * debugger, dolphin_run.py --backtrace) shows whether the exit gets to it */
static u32 s_exit_test;

int melee_wii_home_held(void); /* classic.c */

static void exit_test_tick(void* user)
{
    melee_wii_stall_tick(user);
    if (melee_wii_home_held()) {
        /* a Wii Remote's HOME held for a second: as the reset button */
        WL_LOG_I("melee", "HOME held: leaving");
        wl_platform_exit(WL_EXIT_LOADER);
    }
    if (s_exit_test != 0 && ++s_exit_test == 1250) {
        WL_LOG_I("melee", "exittest: leaving as the reset button does");
        wl_platform_exit(WL_EXIT_LOADER);
    }
}

static void exit_test_stub(void)
{
    *(volatile u32*) LOADER_STUB = 0x48000000u; /* b . */
    memcpy((void*) (LOADER_STUB + 4), "STUBHAXX", 8);
    DCFlushRange((void*) LOADER_STUB, 32);
    ICInvalidateRange((void*) LOADER_STUB, 32);
    keep_loader_stub();
    s_exit_test = 1;
}

static void before_exit(void)
{
    volatile u16* dsp_control = (volatile u16*) 0xCC00500A;
    AIStopDMA();
    /* the DSP halted (its interrupt bits, which a 1 clears, left alone) */
    *dsp_control = (u16) ((*dsp_control & ~0x00A8u) | 0x0004u);
    melee_wii_mmu_track_stop();
    if (so_socket_close != NULL) {
        so_socket_close();
    }
    melee_wii_wc24_resume();
    melee_wii_gca_stop();
    melee_wii_dvd_stop();
    if (s_have_loader_stub && memcmp((const void*) LOADER_STUB, s_loader_stub, LOADER_STUB_SIZE) != 0) {
        WL_LOG_W("melee", "the loader's stub was written over: put back");
        memcpy((void*) LOADER_STUB, s_loader_stub, LOADER_STUB_SIZE);
        DCFlushRange((void*) LOADER_STUB, LOADER_STUB_SIZE);
        ICInvalidateRange((void*) LOADER_STUB, LOADER_STUB_SIZE);
    }
}

/* ---- another version's program (owner 12-11: the launcher's Versions) --------------------------
 * A DOL (another release's apps/melee-unlocked/boot.dol, read into memory) started in place of this one,
 * this one's launcher staying installed: the system shut down as for leaving to the loader, then a
 * small copier, put where no DOL loads (0x80003400, under the game's image), puts the DOL's
 * sections in place, clears its bss and jumps to its entry. The loader's stub at 0x80001800 is kept,
 * so that program's own exit goes back to the Homebrew Channel. */
#define RUN_STUB_AT 0x80003400u
#define RUN_STUB_SIZE 0x400u
#define RUN_STUB_ROOM 0x800u /* the copier and its stack, up to 0x80003c00 */

/* The copier: position independent (no calls, no globals; only relative branches), copied to
 * RUN_STUB_AT and run there with interrupts off */
__attribute__((noinline, optimize("O2", "no-tree-loop-distribute-patterns"))) static void
run_stub(const volatile u32* dol)
{
    for (u32 i = 0; i < 18; i++) {
        u32 off = dol[i], addr = dol[18 + i], size = dol[36 + i];
        const volatile u8* src = (const volatile u8*) dol + off;
        volatile u8* dst = (volatile u8*) addr;
        if (size == 0) {
            continue;
        }
        for (u32 k = 0; k < size; k++) {
            dst[k] = src[k];
        }
        for (u32 k = 0; k < size + 32; k += 32) {
            __asm__ volatile("dcbst 0,%0; sync; icbi 0,%0" : : "r"(addr + k) : "memory");
        }
    }
    {
        volatile u8* bss = (volatile u8*) dol[54];
        u32 size = dol[55];
        for (u32 k = 0; k < size; k++) {
            bss[k] = 0;
        }
        for (u32 k = 0; k < size + 32; k += 32) {
            __asm__ volatile("dcbst 0,%0" : : "r"(dol[54] + k) : "memory");
        }
    }
    __asm__ volatile("sync; isync; mtctr %0; bctr" : : "r"(dol[56]) : "memory");
    for (;;) {
    }
}

static int run_overlaps(u32 a, u32 alen, u32 b, u32 blen)
{
    return alen != 0 && blen != 0 && a < b + blen && b < a + alen;
}

static int run_mapped(u32 addr, u32 size)
{
    return (addr >= 0x80003100u && addr + size <= 0x81800000u) || (addr >= 0x90000000u && addr + size <= 0x93300000u);
}

/* The DOL's sections and bss against [at, at+len): 1 when any is over it */
static int run_hits(const u32* h, u32 at, u32 len)
{
    for (int i = 0; i < 18; i++) {
        if (run_overlaps(h[18 + i], h[36 + i], at, len)) {
            return 1;
        }
    }
    return run_overlaps(h[54], h[55], at, len);
}

/* Returns only when the DOL can't be started (`why` says why) */
int melee_wii_run_dol(const u8* dol, u32 len, char* why, int why_size)
{
    const u32* h = (const u32*) dol;
    u8* copy = NULL;
    u32 level;
    if (len < 0x100) {
        snprintf(why, why_size, "The program file is too small");
        return -1;
    }
    for (int i = 0; i < 18; i++) {
        if (h[36 + i] != 0 && (h[i] + h[36 + i] > len || !run_mapped(h[18 + i], h[36 + i]))) {
            snprintf(why, why_size, "The program file's section %d is not one a Wii can load", i);
            return -1;
        }
    }
    if ((h[55] != 0 && !run_mapped(h[54], h[55])) || h[56] < 0x80003100u || h[56] >= 0x81800000u ||
        run_hits(h, RUN_STUB_AT, RUN_STUB_ROOM))
    {
        snprintf(why, why_size, "The program file loads where this launcher can't start it");
        return -1;
    }
    /* the file where none of its sections goes */
    if (run_hits(h, (u32) dol, len)) {
        for (int tries = 0; tries < 4 && copy == NULL; tries++) {
            u8* p = (u8*) memalign(32, len);
            if (p != NULL && run_hits(h, (u32) p, len)) {
                continue; /* (kept, so the next one lands elsewhere) */
            }
            copy = p;
        }
        if (copy == NULL) {
            snprintf(why, why_size, "No room in memory to start it");
            return -1;
        }
        memcpy(copy, dol, len);
        dol = copy;
    }
    DCFlushRange((void*) dol, len);
    WL_LOG_I("melee", "starting another version's program (%u bytes, entry %08x)", (unsigned) len,
             (unsigned) ((const u32*) dol)[56]);
    /* as leaving to the loader (system_wii.c wl_platform_exit), without the jump */
    before_exit();
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    wl_platform_log_flush();
    wl_platform_log_shutdown();
    _fcloseall_r(_REENT);
    wl_platform_fs_unmount(WL_DEVICE_SD);
    wl_platform_fs_unmount(WL_DEVICE_USB);
    if (melee_wii_gca_used() && (mu_lan_active == NULL || !mu_lan_active())) {
        USB_Deinitialize(); /* (IOS stays as it is for the next program, which opens the adapter again) */
    }
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    level = IRQ_Disable();
    (void) level;
    memcpy((void*) RUN_STUB_AT, (const void*) run_stub, RUN_STUB_SIZE);
    DCFlushRange((void*) RUN_STUB_AT, RUN_STUB_SIZE);
    ICInvalidateRange((void*) RUN_STUB_AT, RUN_STUB_SIZE);
    /* on a stack of its own, in the copier's place too (the thread's own may be under a section) */
    __asm__ volatile("mr 3,%0; lis 1,0x8000; ori 1,1,0x3bf0; mtctr %1; bctrl" : : "r"(dol), "r"(RUN_STUB_AT) : "r3", "memory");
    for (;;) {
    }
}

void melee_wii_fatal(const char* fmt, ...)
{
    char msg[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    wl_platform_stop_screen("Super Smash Bros. Melee\n\n%s", msg);
}

/* MSL/trigf.c's table, which MWCC's start-up code fills (the static
 * constructors in .ctors) */
void __sinit_trigf_c(void);

/* The GPU's command FIFO reset, as libogc's GX_AbortFrame does it, before the
 * game's GXInit, which takes the GPU as a GameCube's start leaves it: on a
 * Wii, the program before (the Homebrew Channel draws with GX) may not */
static void gx_reset(void)
{
    volatile u32* pi = (volatile u32*) 0xCC003000u;
    u64 start;
    pi[6] = 1;
    start = gettime();
    while (gettime() - start < 50) {
    }
    pi[6] = 0;
    start = gettime();
    while (gettime() - start < 5) {
    }
}

/* The port's own folder: apps/melee-unlocked on the drive the Homebrew Channel
 * started it from (argv[0]: "usb:/apps/melee-unlocked/boot.dol"), else on the SD card,
 * else on a USB drive that has it (a loader that passes no path). Its
 * settings, Slippi's folder and account, saves, codes and logs are there. */
static char s_drive[8] = "sd:/";
static char s_app_dir[48] = "sd:/apps/melee-unlocked";
static char s_slippi_dir[64] = "sd:/apps/melee-unlocked/slippi";
static char s_settings[72] = "sd:/apps/melee-unlocked/settings.ini";

const char* melee_wii_drive_root(void)
{
    return s_drive;
}

const char* melee_wii_app_dir(void)
{
    return s_app_dir;
}

const char* melee_wii_slippi_dir(void)
{
    return s_slippi_dir;
}

const char* melee_wii_settings_path(void)
{
    return s_settings;
}

/* For the player: "SD card" or "USB drive" */
const char* melee_wii_drive_name(void)
{
    return strncmp(s_drive, "usb:", 4) == 0 ? "USB drive" : "SD card";
}

static int s_from_legacy; /* started from apps/melee (MU 1.2.43 and before shared Wize's folder) */
static int s_migrating;   /* this start installs Melee Unlocked into its own folder, then runs it */
static char s_legacy_dir[32];

int melee_wii_migrating(void)
{
    return s_migrating;
}

static void pick_app_dir(int argc, char** argv)
{
    const char* path = argc > 0 && argv != NULL && argv[0] != NULL ? argv[0] : "";
    /* (tests: Dolphin passes no path; sd:/apps/melee/legacytest stands in for a start from there) */
    if (path[0] == '\0' && wl_platform_fs_exists("sd:/apps/melee/legacytest")) {
        path = "sd:/apps/melee/boot.dol";
    }
    if (strstr(path, "/apps/melee/") != NULL) {
        s_from_legacy = 1;
        snprintf(s_legacy_dir, sizeof(s_legacy_dir), "%sapps/melee", strncmp(path, "usb:", 4) == 0 ? "usb:/" : "sd:/");
    }
    int from_usb = strncmp(path, "usb:", 4) == 0;
    if (!from_usb && (strncmp(path, "sd:", 3) == 0 || wl_platform_fs_exists("sd:/apps/melee-unlocked/boot.dol"))) {
        return;
    }
    if (wl_platform_fs_mount(WL_DEVICE_USB) != WL_OK ||
        (!from_usb && !wl_platform_fs_exists("usb:/apps/melee-unlocked/boot.dol"))) {
        return;
    }
    snprintf(s_drive, sizeof(s_drive), "usb:/");
    snprintf(s_app_dir, sizeof(s_app_dir), "%sapps/melee-unlocked", s_drive);
    snprintf(s_slippi_dir, sizeof(s_slippi_dir), "%s/slippi", s_app_dir);
    snprintf(s_settings, sizeof(s_settings), "%s/settings.ini", s_app_dir);
}

int melee_wii_run_dol(const u8* dol, u32 len, char* why, int why_size);

/* ---- the old folder (owner 12-13: "do it all for them so they don't have to unplug, just update") -----
 * MU 1.2.43 and before lived in apps/melee, Wize's folder, and their updater can only write there. The
 * old feed now gives them this build in apps/melee. Started from there it copies the player's accounts,
 * settings and saves to apps/melee-unlocked (never over a file that is there), installs the current
 * release into it with the normal checked updater, and from then on starts it straight away. The game
 * image stays where it is: dvd.c also looks in apps/melee. */
static int copy_small(const char* from, const char* to)
{
    FILE *in, *out;
    char buf[4096];
    size_t n;
    int ok = 1;
    if (wl_platform_fs_exists(to) || (in = fopen(from, "rb")) == NULL) {
        return 0;
    }
    if ((out = fopen(to, "wb")) == NULL) {
        fclose(in);
        return 0;
    }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = 0;
            break;
        }
    }
    fclose(in);
    if (fclose(out) != 0 || !ok) {
        remove(to);
        return 0;
    }
    return 1;
}

static int copy_folder(const char* sub)
{
    char from[96], to[96], a[192], b[192];
    int n = 0;
    snprintf(from, sizeof from, "%s/%s", s_legacy_dir, sub);
    snprintf(to, sizeof to, "%s/%s", s_app_dir, sub);
    DIR* dir = opendir(from);
    if (dir == NULL) {
        return 0;
    }
    wl_platform_fs_mkdir(to);
    struct dirent* e;
    while ((e = readdir(dir)) != NULL) {
        size_t len = strlen(e->d_name);
        if (e->d_name[0] == '.' || len < 5 || len > 90 || (strcasecmp(e->d_name + len - 4, ".gci") != 0 &&
                                                            strcasecmp(e->d_name + len - 4, ".raw") != 0)) {
            continue;
        }
        snprintf(a, sizeof a, "%s/%s", from, e->d_name);
        snprintf(b, sizeof b, "%s/%s", to, e->d_name);
        n += copy_small(a, b);
    }
    closedir(dir);
    return n;
}

/* The installed Melee Unlocked, run in place of this start. Returns only when it can't. */
void melee_wii_run_own(void)
{
    char path[96], why[96];
    snprintf(path, sizeof path, "%s/boot.dol", s_app_dir);
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return;
    }
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    u8* dol = len > 0x100 && len < 16 * 1024 * 1024 ? memalign(32, (size_t) len) : NULL;
    if (dol != NULL && fseek(f, 0, SEEK_SET) == 0 && fread(dol, 1, (size_t) len, f) == (size_t) len) {
        fclose(f);
        WL_LOG_I("melee", "old folder: starting %s", path);
        wl_platform_log_flush();
        melee_wii_run_dol(dol, (u32) len, why, sizeof why);
        WL_LOG_W("melee", "old folder: could not start it (%s)", why);
        free(dol);
        return;
    }
    fclose(f);
    free(dol);
}

static void legacy_move(void)
{
    char a[96], b[96], own[96];
    if (!s_from_legacy) {
        return;
    }
    snprintf(own, sizeof own, "%s/boot.dol", s_app_dir);
    if (wl_platform_fs_exists(own)) {
        melee_wii_run_own(); /* (the old tile keeps working: it starts the real one) */
        return;
    }
    wl_platform_fs_mkdir(s_app_dir);
    snprintf(a, sizeof a, "%s/slippi", s_app_dir);
    wl_platform_fs_mkdir(a);
    int n = 0;
    static const char* const files[] = { "slippi/user.json", "slippi/yougame.json", "settings.ini" };
    for (unsigned i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(a, sizeof a, "%s/%s", s_legacy_dir, files[i]);
        snprintf(b, sizeof b, "%s/%s", s_app_dir, files[i]);
        n += copy_small(a, b);
    }
    n += copy_folder("card") + copy_folder("cardslippi");
    s_migrating = 1;
    WL_LOG_I("melee", "old folder %s: %d files copied to %s; installing Melee Unlocked there", s_legacy_dir, n, s_app_dir);
}

void melee_wii_aram_reserve(void); /* ar.c */
void so_platform_set_root(const char* root); /* slippi/so_platform_ogc.c */

/* The Slippi files (user.json, yougame.json) in the folder picked above from the launcher's first screen on, not
 * only once a game starts: the launcher's YouGame sign-in on a USB install went to the SD card (owner 12-15). A
 * sign-in an earlier version left there is moved over once. */
static void use_slippi_dir(void)
{
    if (strncmp(s_drive, "usb:", 4) == 0) {
        char b[96];
        snprintf(b, sizeof b, "%s/yougame.json", s_slippi_dir);
        wl_platform_fs_mkdir(s_slippi_dir);
        if (copy_small("sd:/apps/melee-unlocked/slippi/yougame.json", b)) {
            WL_LOG_I("melee", "YouGame sign-in from the SD card copied to %s", b);
        }
    }
    so_platform_set_root(s_slippi_dir);
}

/* (1.2.68) libogc's MEM1 heap stops 8 KiB short of the data after it: a guard zone (stall.c checks it) */
extern char __Arena1Hi[];
#define MELEE_WII_GUARD_BYTES 0x2000u
void* __myArena1Hi = (void*) (__Arena1Hi - MELEE_WII_GUARD_BYTES);
void melee_wii_guard_fill(void)
{
    volatile u32* g = (volatile u32*) (__Arena1Hi - MELEE_WII_GUARD_BYTES);
    for (u32 i = 0; i < MELEE_WII_GUARD_BYTES / 4; i++) {
        g[i] = 0xA55AC33Cu ^ i;
    }
}
void melee_wii_guard_check(void)
{
    volatile u32* g = (volatile u32*) (__Arena1Hi - MELEE_WII_GUARD_BYTES);
    u32 first = 0, last = 0, bad = 0;
    for (u32 i = 0; i < MELEE_WII_GUARD_BYTES / 4; i++) {
        if (g[i] != (0xA55AC33Cu ^ i)) {
            if (bad == 0) {
                first = i;
            }
            last = i;
            bad++;
        }
    }
    if (bad != 0) {
        static u32 s_reports;
        if (s_reports++ < 8) {
            WL_LOG_W("melee", "memory guard: %u words written past the MEM1 heap's top, at %08x..%08x (the heap ends %08x): "
                     "%08x %08x %08x %08x %08x %08x %08x %08x", (unsigned) bad, (unsigned) (u32) &g[first],
                     (unsigned) (u32) &g[last] + 3, (unsigned) (u32) g, (unsigned) g[first], (unsigned) g[first + 1],
                     (unsigned) g[first + 2], (unsigned) g[first + 3], (unsigned) g[first + 4], (unsigned) g[first + 5],
                     (unsigned) g[first + 6], (unsigned) g[first + 7]);
        }
        melee_wii_guard_fill();
    }
}

void gfx_starting(void); /* launcher/gfx.c */
void gfx_starting_end(void);

int main(int argc, char** argv)
{
    melee_wii_guard_fill();
    melee_wii_reserve_arena();

#ifndef MELEE_ORIG_CODE
    memset(__melee_bss_start, 0, __melee_bss_end - __melee_bss_start);
    DCFlushRange(__melee_bss_start, __melee_bss_end - __melee_bss_start);
    __sinit_trigf_c();
#endif

    /* newlib's malloc in MEM2: MEM1 is the game's arena, as on the GameCube */
    MALLOC_MEM2 = 1;

    keep_loader_stub();
    wl_platform_fs_ios_init(NULL);
    wl_platform_system_init();
    wl_platform_set_exit_hook(before_exit);
    melee_wii_aram_reserve(); /* (ar.c: the game's 16 MiB of ARAM, before anything else takes MEM2) */
    gfx_starting();
    wl_platform_fs_mount(WL_DEVICE_SD);
    pick_app_dir(argc, argv);
    use_slippi_dir();
    if (argc > 1 && argv != NULL && argv[1] != NULL && argv[1][0] != '\0') {
        /* (dvd.c) a loader's GameCube image for this game, e.g. RiftWii's */
        void melee_wii_disc_prefer_path(const char* path);
        melee_wii_disc_prefer_path(argv[1]);
    }
    {
        char logs[64];
        snprintf(logs, sizeof(logs), "%s/logs", s_app_dir);
        wl_platform_log_init(logs);
    }
    legacy_move();
    s_main_thread = LWP_GetSelf();
    if (wl_platform_fs_exists("sd:/apps/melee-unlocked/exittest")) {
        exit_test_stub();
    }
    wl_platform_system_watch_start(16, exit_test_tick, NULL);
    melee_wii_crash_install();
    /* WiiConnect24's background sends and downloads held off while the game
     * runs (wifi.c) */
    melee_wii_wc24_suspend();

    WL_LOG_I("melee", "Super Smash Bros. Melee for the Wii");
    {
        void melee_wii_fp_fingerprint(void) __attribute__((weak));
        if (melee_wii_fp_fingerprint != NULL) {
            melee_wii_fp_fingerprint();
        }
    }

#ifdef MELEE_ORIG_CODE
    /* (nothing above touches the game's image) */
    orig_boot();
    WL_LOG_I("melee", "the game's image is ready");
    melee_wii_watch_start(); /* (test builds: diag_watch.c) */
    {
        /* tests: the rollback's page tracking (mmu_track.c) */
        void melee_wii_mmu_selftest(void);
        if (wl_platform_fs_exists("sd:/apps/melee-unlocked/mmutest")) {
            melee_wii_mmu_selftest();
        }
    }
    melee_wii_log_point();
    orig_ctors();
    melee_wii_fpscr();
    melee_wii_launch(); /* (it may load a mod's DOL in the game's place) */
    gfx_starting_end(); /* (the screen was skipped: its memory is the game's from here) */
    WL_LOG_I("melee", "starting the game");
    melee_wii_log_point();
#endif
    gx_reset();
    melee_wii_stall_start();
#ifdef MELEE_ORIG_CODE
    if (wl_platform_fs_exists("sd:/apps/melee-unlocked/lowmemtest")) {
        /* tests: the Wii's globals' memory written over, as IOS does, with
         * traps, after the game's code there (memcpy, the rest of
         * __fill_mem) */
        for (u32 a = 0x80003160u; a < WII_LOW_HI; a += 4) {
            *(volatile u32*) a = 0x7FE00008u;
        }
        DCFlushRange((void*) 0x80003160u, WII_LOW_HI - 0x80003160u);
        ICInvalidateRange((void*) 0x80003160u, WII_LOW_HI - 0x80003160u);
        WL_LOG_I("melee", "lowmemtest: traps at 80003160-%08x", (unsigned) WII_LOW_HI);
    }
#endif
    WL_LOG_I("melee", "%s", melee_wii_wc24_status());
    melee_main();
    melee_wii_exit();
}
