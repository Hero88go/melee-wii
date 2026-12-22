/* The SDK's VI on libogc's VIDEO: libogc programs the Wii's video encoder,
 * which the GameCube's VI library knows nothing of. GXRenderModeObj and
 * libogc's GXRModeObj are the same structure. */

#include "melee_wii.h"
#include "match_pacing.h"
#include "frame_budget.h"
#include "ogc_bridge.h"

#include <dolphin/gx/GXStruct.h>
#include <dolphin/os.h>
#include <dolphin/vi.h>

static BOOL s_initialized;
static volatile u32 s_retrace_count;
static volatile MatchCadence s_submit;
static volatile MatchRetraces s_vi;
static volatile FrameBudget budget;
static FrameSample preceding, misses[192];
static volatile unsigned recorded;
static volatile u32 missed_at, missed_open; /* the last miss: its refresh, and that its frame still runs */

/* The gameplay thread and retrace interrupt share a single time line. */
void melee_frame_phase(unsigned phase, unsigned frame, unsigned wait)
{
    if (!melee_pacing_active)
        return;
    BOOL enabled = OSDisableInterrupts();
    u32 tick;
    __asm__ volatile("mftb %0" : "=r"(tick));
    budget_charge(&budget, tick);
    /* (1.2.80) The phases of an interval always add up to one refresh: they say what ran, not how far over it
     * went. The game is done with a missed frame when it waits for a refresh or asks for the next inputs. */
    if (missed_open && (phase == FB_RETRACE || frame)) {
        misses[missed_open - 1].late = tick - missed_at;
        missed_open = 0;
    }
    budget.phase = phase;
    if (frame)
        budget.current.frame = frame;
    if (wait)
        budget.current.wait |= wait;
    OSRestoreInterrupts(enabled);
}

const FrameSample* melee_frame_miss(unsigned i)
{
    return i < recorded ? &misses[i] : NULL;
}

static VIRetraceCallback s_pre_retrace;

/* wii/src/gecko.c: the player's cheats, each frame (when there) */
void melee_wii_gecko_frame(void) __attribute__((weak));
/* wii/src/slippi/so_gamelog.c: the launcher's Diagnostics, while an online
 * game is recorded */
void so_gamelog_retrace(void) __attribute__((weak));
/* wii/src/diag_dirty.c, in test builds */
void melee_wii_diag_frame(void) __attribute__((weak));

/* The end of the GameCube's retrace handler (__VIRetraceHandler): it wakes the
 * threads waiting in its queue. The port's VIWaitForRetrace waits in libogc
 * and the game sleeps in that queue nowhere else, but a mod's code can: 20XX's
 * lag reduction sleeps in it until the frame's second poll of the
 * controllers, and puts a step of its own before the wake-up, in place of the
 * instruction there (a branch at 0x8034EB60 instead of "addi r3, r13,
 * retraceQueue"): with lag reduction on, when no poll came since the last
 * retrace, "not polled this frame" (and a timing value of its own); then the
 * frame's count of polls back to 0. Its poll callback counts them
 * (pad.c, SIRegisterPollingHandler). */
#define RETRACE_QUEUE ((OSThreadQueue*) 0x804D7428)
#define RETRACE_WAKE_SITE 0x8034EB60u
#define X20XX_LAG_STEP 0x80331584u
#define X20XX_LAG_ON 0x80228914u
#define X20XX_POLLS 0x804DA0D0u     /* r2 - 22800 */
#define X20XX_POLLED 0x804DA0D4u    /* r2 - 22796 */
#define X20XX_TIMING 0x80432A42u

static BOOL x20xx_lag_step(void)
{
    static const u32 start[4] = { 0x3DE08023, 0x81EF8914, 0x2C0F0000, 0x41A20030 };
    const volatile u32* site = (const volatile u32*) RETRACE_WAKE_SITE;
    const volatile u32* step = (const volatile u32*) X20XX_LAG_STEP;
    if (*site != (0x48000000u | ((X20XX_LAG_STEP - RETRACE_WAKE_SITE) & 0x03FFFFFCu))) {
        return FALSE;
    }
    for (int i = 0; i < 4; i++) {
        if (step[i] != start[i]) {
            return FALSE;
        }
    }
    return TRUE;
}

/* Slippi's "PD + half VB", applied offline by the launcher's Lag reduction
 * setting (slippi/so_wii.c): the same step as 20XX's, always on */
int melee_wii_lag_half_vb;

static void retrace_end(void)
{
    if (melee_wii_lag_half_vb || (x20xx_lag_step() && *(volatile u32*) X20XX_LAG_ON != 0)) {
        if (*(volatile s32*) X20XX_POLLS < 1) {
            *(volatile u32*) X20XX_POLLED = 0;
            *(volatile u16*) X20XX_TIMING = 0x95FC;
        }
        *(volatile s32*) X20XX_POLLS = 0;
    }
    OSWakeupThread(RETRACE_QUEUE);
}

/* libogc 3.1 counts no retraces: the count is kept here, before the game's
 * own pre-retrace callback */
static void pre_retrace(u32 count)
{
    (void) count;
    s_retrace_count++;
    if (melee_pacing_active) {
        u32 now;
        __asm__ volatile("mftb %0" : "=r"(now));
        budget_charge(&budget, now);
        if (s_vi.samples && s_vi.submitted == s_submit.count &&
            recorded < sizeof(misses) / sizeof(misses[0])) {
            /* HSD selects the next XFB at the START of the interval.
             * Report the work leading up to that decision, not work
             * performed after the missed deadline. The first interval
             * has only a partial lead-in from pacing_start. */
            preceding.interval = s_vi.samples;
            preceding.late = 0;
            misses[recorded++] = preceding;
            if (!missed_open) {
                missed_at = now;
                missed_open = recorded;
            }
        }
        preceding = budget.current;
        budget_reset_interval(&budget);
        retrace_record(&s_vi, now, s_submit.count);
    }
    if (melee_wii_gecko_frame != NULL) {
        melee_wii_gecko_frame();
    }
    if (melee_wii_diag_frame != NULL) {
        melee_wii_diag_frame();
    }
    if (so_gamelog_retrace != NULL) {
        so_gamelog_retrace();
    }
    if (s_pre_retrace != NULL) {
        s_pre_retrace(s_retrace_count);
    }
    retrace_end();
}

void VIInit(void)
{
    if (s_initialized) {
        return;
    }
    s_initialized = TRUE;
    VIDEO_Init();
    VIDEO_SetPreRetraceCallback(pre_retrace);
}

/* The Wii's 16:9 setting: the picture over 704 pixels of the line, centred
 * (a 16:9 TV's clean aperture; the interface widens the 640-pixel frame
 * buffer to it), as Wii programs show 16:9; the game's own modes are 640.
 * The game's object is left as it is. */
/* The colour the Wii's video encoder puts on the composite signal follows the
 * mode's TV format, and the game's modes are all NTSC: on a Wii set to PAL
 * (50 Hz or 60 Hz in Wii Settings) the TV gets NTSC colour, which a PAL TV
 * cannot decode, and shows the game in black and white. The picture stays
 * the game's 60 Hz, 525 lines (the game, its timing and Slippi's netplay are
 * the NTSC release's); only the colour follows the Wii's setting, as PAL Wii
 * games' 60 Hz mode does: EURGB60 (PAL 60) on a PAL Wii, PAL-M on a
 * Brazilian one. Progressive scan goes over component, which has no colour
 * carrier, and stays as it is. */
#define CONF_VIDEO_PAL 1
#define CONF_VIDEO_MPAL 2

static u32 tv_mode_for_wii(u32 tv_mode)
{
    u32 type = tv_mode & 3;
    if ((tv_mode >> 2) != VI_NTSC || type == VI_PROGRESSIVE) {
        return tv_mode;
    }
    switch (CONF_GetVideo()) {
    case CONF_VIDEO_PAL:
        return VI_TVMODE(VI_EURGB60, type);
    case CONF_VIDEO_MPAL:
        return VI_TVMODE(VI_MPAL, type);
    default:
        return tv_mode;
    }
}

/* wii/src/hud.c: the DEV tag, the character select's egg, the network panel */
void melee_wii_hud_paint(void* fb) __attribute__((weak));
void melee_wii_hud_mode(int fb_width, int xfb_height) __attribute__((weak));

void VIConfigure(GXRenderModeObj* rm)
{
    GXRenderModeObj mode = *rm;
    if (melee_wii_hud_mode != NULL) {
        melee_wii_hud_mode(rm->fbWidth, rm->xfbHeight);
    }
    mode.viTVmode = tv_mode_for_wii(mode.viTVmode);
    if (CONF_GetAspectRatio() == 1) {
        mode.viWidth = 704;
        mode.viXOrigin = (720 - 704) / 2;
    }
    VIDEO_Configure(&mode);
    { void wl_platform_note_video_ready(void); wl_platform_note_video_ready(); }
}

void VIFlush(void)
{
    VIDEO_Flush();
}

volatile int melee_pacing_active;
volatile MatchCadence melee_audio_cadence;

int melee_wii_match_active(void)
{
    return melee_pacing_active;
}

void melee_wii_pacing_start(void)
{
    melee_pacing_active = 0;
    recorded = 0;
    missed_open = 0;
    budget = (FrameBudget){0};
    u32 tick;
    __asm__ volatile("mftb %0" : "=r"(tick));
    budget.last = tick;
    s_submit = (MatchCadence){0};
    s_vi = (MatchRetraces){0};
    melee_audio_cadence = (MatchCadence){0};
    melee_pacing_active = 1;
}

void melee_wii_pacing_finish(u32* out)
{
    melee_pacing_active = 0;
    out[0] = s_submit.count;
    out[1] = s_submit.late;
    out[2] = s_submit.worst;
    out[3] = melee_audio_cadence.count;
    out[4] = melee_audio_cadence.late;
    out[5] = melee_audio_cadence.worst;
    out[6] = s_vi.samples ? s_vi.samples - 1 : 0;
    out[7] = s_vi.ticks ? (u32)(((u64)out[6] * 60750000000ULL + s_vi.ticks / 2) / s_vi.ticks) : 0;
    out[8] = s_vi.late;
    out[9] = s_vi.empty;
    out[10] = s_vi.multiple;
    out[11] = s_vi.longest;
    u64 steady_ticks = s_vi.ticks - s_vi.startup_ticks;
    out[12] = out[6] > 120 && steady_ticks ?
        (u32)(((u64)(out[6] - 120) * 60750000000ULL + steady_ticks / 2) / steady_ticks) : 0;
    out[13] = s_vi.startup_empty;
    out[14] = s_vi.startup_short;
    out[15] = s_vi.short_intervals - s_vi.startup_short;
    out[16] = s_vi.steady_late;
}

void VISetNextFrameBuffer(void* fb)
{
    if (melee_wii_hud_paint != NULL) {
        unsigned interrupted = budget.phase;
        melee_frame_phase(FB_HUD, 0, 0);
        melee_wii_hud_paint(fb);
        melee_frame_phase(interrupted, 0, 0);
    }
    cadence_sample(&s_submit, 20);
    VIDEO_SetNextFramebuffer(fb);
    melee_wii_stall_frame();
}

void VISetBlack(BOOL black)
{
    VIDEO_SetBlack(black != FALSE);
}

void VIWaitForRetrace(void)
{
    melee_wii_wait_begin(MELEE_WII_WAIT_RETRACE, NULL, __builtin_frame_address(0));
    melee_frame_phase(FB_RETRACE, 0, 0);
    VIDEO_WaitVSync();
    melee_frame_phase(FB_OTHER, 0, 0);
    melee_wii_wait_end();
}

u32 VIGetRetraceCount(void)
{
    return s_retrace_count;
}

u32 VIGetNextField(void)
{
    return VIDEO_GetNextField();
}

u32 VIGetTvFormat(void)
{
    /* The game is the NTSC release and always runs at its 60 Hz
     * (VIConfigure only changes the colour for a PAL or Brazilian Wii).
     * The Wii's own mode said VI_PAL on a 50 Hz Wii before the game's first
     * VIConfigure, and HSD's frame counter took 50 frames for a second. */
    return VI_NTSC;
}

u32 VIGetDTVStatus(void)
{
    return VIDEO_HaveComponentCable();
}

/* The boot's question (gm_801A4510 asks "Enable progressive scan display?"
 * with a component cable, when progressive scan was chosen before or B is
 * held), answered by the Wii's own setting, as Wii games go by it: with the
 * Wii set to 480p and a component cable, the game is put in 480p as its
 * "Yes" does it (gm_Scene_ProgScan_OnFrame) and boots on without asking. B
 * held at the start still asks. (wii/tools/orig_image.py --redirect: this
 * call only) */
#define GAME_PROGRESSIVE 0x8046B0F8u /* gmMainLib_8046B0F0.progressive */
#define LAUNCH_BUTTONS 0x804D6B30u   /* db_gameLaunchButtonState */
#define LAUNCH_B 0x0200u

void gmMainLib_8015F500(void);

u32 melee_wii_boot_dtv_status(void)
{
    u32 cable = VIDEO_HaveComponentCable();
    if (cable && CONF_GetProgressiveScan() > 0 && !(*(volatile u16*) LAUNCH_BUTTONS & LAUNCH_B)) {
        *(volatile u8*) GAME_PROGRESSIVE = 1;
        gmMainLib_8015F500();
        OSSetProgressiveMode(1);
        return 0;
    }
    return cable;
}

VIRetraceCallback VISetPreRetraceCallback(VIRetraceCallback cb)
{
    BOOL enabled = OSDisableInterrupts();
    VIRetraceCallback old = s_pre_retrace;
    s_pre_retrace = cb;
    OSRestoreInterrupts(enabled);
    return old;
}

VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback cb)
{
    return (VIRetraceCallback) VIDEO_SetPostRetraceCallback(
        (ogc_VIRetraceCallback) cb);
}
