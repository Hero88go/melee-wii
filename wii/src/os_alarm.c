/* The SDK's alarms on libogc's. libogc calls an alarm's function from the
 * decrementer's interrupt, as the SDK does. */

#include "melee_wii.h"
#include "ogc_bridge.h"

#include <time.h>

#include <dolphin/os.h>
#include <dolphin/os/OSAlarm.h>

#define MAX_ALARMS 32

typedef struct AlarmSlot {
    OSAlarm* alarm;
    ogc_syswd_t wd;
} AlarmSlot;

static AlarmSlot s_slots[MAX_ALARMS];

void OSInitAlarm(void) {}

void OSCreateAlarm(OSAlarm* alarm)
{
    alarm->handler = NULL;
    alarm->tag = 0;
}

/* The libogc alarm of an OSAlarm, made at its first use. One per address:
 * the game's alarms are static. */
static AlarmSlot* slot_of(OSAlarm* alarm, BOOL create)
{
    AlarmSlot* free_slot = NULL;
    for (int i = 0; i < MAX_ALARMS; i++) {
        if (s_slots[i].alarm == alarm) {
            return &s_slots[i];
        }
        if (s_slots[i].alarm == NULL && free_slot == NULL) {
            free_slot = &s_slots[i];
        }
    }
    if (!create || free_slot == NULL) {
        return NULL;
    }
    if (SYS_CreateAlarm(&free_slot->wd) < 0) {
        OSReport("OSSetAlarm: SYS_CreateAlarm failed\n");
        return NULL;
    }
    free_slot->alarm = alarm;
    return free_slot;
}

static void fire(ogc_syswd_t wd, void* arg)
{
    (void) wd;
    OSAlarm* alarm = arg;
    OSAlarmHandler handler = alarm->handler;
    if (alarm->period == 0) {
        alarm->handler = NULL;
    }
    if (handler != NULL) {
        handler(alarm, OSGetCurrentContext());
    }
}

static struct timespec to_timespec(OSTime ticks)
{
    struct timespec ts;
    u64 ns = (u64) ticks * 1000000000u / OS_TIMER_CLOCK;
    if (ticks <= 0) {
        ns = 1000; /* at once: libogc ignores a zero time */
    }
    ts.tv_sec = ns / 1000000000u;
    ts.tv_nsec = ns % 1000000000u;
    return ts;
}

void OSSetAlarm(OSAlarm* alarm, OSTime tick, OSAlarmHandler handler)
{
    BOOL enabled = OSDisableInterrupts();
    AlarmSlot* slot = slot_of(alarm, TRUE);
    alarm->handler = handler;
    alarm->period = 0;
    alarm->start = OSGetTime();
    alarm->fire = alarm->start + tick;
    if (slot != NULL) {
        struct timespec ts = to_timespec(tick);
        SYS_SetAlarm(slot->wd, &ts, fire, alarm);
    }
    OSRestoreInterrupts(enabled);
}

void OSSetPeriodicAlarm(OSAlarm* alarm, OSTime start, OSTime period,
                        OSAlarmHandler handler)
{
    BOOL enabled = OSDisableInterrupts();
    AlarmSlot* slot = slot_of(alarm, TRUE);
    alarm->handler = handler;
    alarm->period = period;
    alarm->start = start;
    if (slot != NULL) {
        /* The first at the next multiple of the period after start */
        OSTime now = OSGetTime();
        OSTime first = start;
        if (first <= now && period > 0) {
            first = start + ((now - start) / period + 1) * period;
        }
        alarm->fire = first;
        struct timespec ts_start = to_timespec(first - now);
        struct timespec ts_period = to_timespec(period);
        SYS_SetPeriodicAlarm(slot->wd, &ts_start, &ts_period, fire, alarm);
    }
    OSRestoreInterrupts(enabled);
}

/* The pad alarm's watch (12-15). Melee's frame loop waits for the raw pad queue, which only its 1/60 s alarm
 * fills (lb_0195.c). A queue empty for 100 ms in that loop is a stopped alarm: it is re-armed and one entry added,
 * and the log says how the libogc tick task stood (lwpc_alarm starts with KTickTask: next, fn, target, period). */
typedef struct TickTaskView {
    void* next;
    void* fn;
    u64 target;
    u64 period;
} TickTaskView;
static OSTime s_queue_seen;   /* the last call that found an entry, or the loop's first call */
static OSTime s_queue_call;   /* the last call */
static OSTime s_flag_seen;    /* (1.2.82) the first call that found Slippi's rollback flag on, of those in a row; 0: off */
static u32 s_revivals;

/* Slippi's online data (Slippi 3.7.0's Online.s, checked with its assembler): the game's pointer to it, and the
 * flags PreventPadAlarmDuringRollback (0x80019608) reads in the pads' renew */
#define ODB_POINTER 0x804D6CBCu
#define ODB_ROLLBACK_IS_ACTIVE 0xDF
#define ODB_SHOULD_FORCE_PAD_RENEW 0xACD
#define SCENE_CONTROLLER 0x80479D30u
#define SCENE_ONLINE_IN_GAME 0x0208

u8 melee_wii_pad_queue_watch(u8 count, OSAlarm* alarm, OSTime period, OSAlarmHandler handler)
{
    OSTime now = OSGetTime();
    /* a call long after the last one: the loop starts again (a load, another scene): start counting from here */
    if (count != 0 || s_queue_call == 0 || now - s_queue_call > OSMillisecondsToTicks(50) || period <= 0) {
        s_queue_seen = now;
    }
    s_queue_call = now;
    u32 scene = *(volatile u32*) SCENE_CONTROLLER;
    const int online = (((scene << 8) | (scene >> 24)) & 0xFFFF) == SCENE_ONLINE_IN_GAME;
    u32 odb = *(volatile u32*) ODB_POINTER;
    volatile u8* o = (online && odb >= 0x80000000u && odb < 0x94000000u) ? (volatile u8*) odb : NULL;
    /* (1.2.82) A stall of the opponent's empties the queue for longer than this watch's time, and the input that ends
     * it can start a rollback: the flag is then new, not stuck, and turning it off dropped that rollback (players'
     * logs: "empty 100 ms ... rollback flag cleared", one of them before a desync). The loop leaves at once for a
     * rollback, so only a flag on in every call for the whole time is a stuck one. */
    if (count != 0 || o == NULL || o[ODB_ROLLBACK_IS_ACTIVE] != 1) {
        s_flag_seen = 0;
    } else if (s_flag_seen == 0) {
        s_flag_seen = now;
    }
    if (count != 0 || now - s_queue_seen < OSMillisecondsToTicks(100) || handler == NULL) {
        return count;
    }
    const int stuck = s_flag_seen != 0 && now - s_flag_seen >= OSMillisecondsToTicks(100);
    AlarmSlot* slot = slot_of(alarm, FALSE);
    const TickTaskView* t = slot != NULL ? (const TickTaskView*) slot->wd : NULL;
    const int scheduled = t != NULL && t->fn != NULL;
    s_revivals++;
    OSReport("pad queue: empty %u ms in the frame loop (%s); rollback flag %d, force renew %d; pad alarm %s; "
             "%s (%u)\n",
             (unsigned) OSTicksToMilliseconds(now - s_queue_seen), online ? "online" : "offline",
             o != NULL ? o[ODB_ROLLBACK_IS_ACTIVE] : -1, o != NULL ? o[ODB_SHOULD_FORCE_PAD_RENEW] : -1,
             t == NULL ? "none" : scheduled ? "scheduled" : "NOT scheduled",
             stuck ? "rollback flag cleared, renew asked" : (!online && slot != NULL && !scheduled) ? "alarm re-armed, pads renewed" : "noted",
             (unsigned) s_revivals);
    BOOL enabled = OSDisableInterrupts();   /* as the renew's own callers: an interrupt */
    if (stuck) {
        /* a rollback never lasts while the frame loop waits for pads: the flag was left on, and every retrace's
         * renew is skipped for it (PreventPadAlarmDuringRollback). Off, and Slippi's own skipped-renew request set
         * (its main loop renews then): never a renew of ours in an online match (Slippi's input code is not
         * reentrant; a renew from here stalled the match in the 12-15 tests). */
        o[ODB_ROLLBACK_IS_ACTIVE] = 0;
        o[ODB_SHOULD_FORCE_PAD_RENEW] = 1;
        s_flag_seen = 0;
    }
    if (!online && slot != NULL && !scheduled) {   /* the game's own alarm, stopped: on again, one renew now */
        OSCancelAlarm(alarm);
        OSSetPeriodicAlarm(alarm, now, period, handler);
        handler(alarm, NULL);
    }
    OSRestoreInterrupts(enabled);
    s_queue_seen = now;
    return count;
}

/* gm_801A4D34's call to lb_80019894 (cmake/Wii.cmake --redirect): the count, then the watch */
u8 lb_80019894(void);
void fn_800195FC(void);
#define PAD_ALARM ((OSAlarm*) 0x80432A40)
#define PAD_PERIOD (*(volatile OSTime*) 0x80432A30)
u8 melee_wii_pad_queue_loop(void)
{
    void so_rollback_idle(int waiting) __attribute__((weak));
    void so_exi_loop_turn(void) __attribute__((weak));
    if (so_exi_loop_turn != NULL) {
        so_exi_loop_turn(); /* (1.2.83) before the count: a retrace that waited fills the queue now */
    }
    int so_exi_deferred_wait(void) __attribute__((weak));
    void so_exi_loop_idle(int idle) __attribute__((weak));
    if (so_exi_deferred_wait != NULL && so_exi_deferred_wait()) {
        /* (1.2.88) a controller read put off (vi.c) until the opponent's input is here: made now, by Slippi's own request
         * for one (ForceEngineOnRollback, right after this call) */
        u32 odb = *(volatile u32*) ODB_POINTER;
        if (odb >= 0x80000000u && odb < 0x94000000u) {
            ((volatile u8*) odb)[ODB_SHOULD_FORCE_PAD_RENEW] = 1;
        }
    }
    u8 count = lb_80019894();
    if (so_exi_loop_idle != NULL) {
        so_exi_loop_idle(count == 0);
    }
    void so_frame_loop_waits(void) __attribute__((weak));
    if (count == 0 && so_frame_loop_waits != NULL) {
        so_frame_loop_waits(); /* (1.2.86) a search's TLS handshake runs in the time left over */
    }
    if (so_rollback_idle != NULL) {
        so_rollback_idle(count == 0); /* (fix104) the next savestate's checks, while there is nothing to play */
    }
    return melee_wii_pad_queue_watch(count, PAD_ALARM, PAD_PERIOD, (OSAlarmHandler) fn_800195FC);
}

void OSCancelAlarm(OSAlarm* alarm)
{
    BOOL enabled = OSDisableInterrupts();
    AlarmSlot* slot = slot_of(alarm, FALSE);
    if (slot != NULL) {
        SYS_CancelAlarm(slot->wd);
    }
    alarm->handler = NULL;
    OSRestoreInterrupts(enabled);
}
