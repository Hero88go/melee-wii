/* (1.2.69) libogc's mutexes watched: see fix98 in the tools. A thread that waits on a mutex it already holds
 * puts itself in its own list of waiters, and the unlock walks that list forever (a silent stop online). */
#include <gccore.h>
#include <tuxedo/sync.h>
#include <tuxedo/ppc/intrinsics.h>
#include <wl/base/base.h>
#include <wl/platform/platform.h>

void __real_KMutexLock(KMutex* m);
void __real_KMutexUnlock(KMutex* m);

enum { MG_RELOCK = 1, MG_IRQ_LOCK, MG_FOREIGN_UNLOCK, MG_IRQ_UNLOCK, MG_RELOCK_UNLOCK };
typedef struct { u32 kind; KMutex* m; KThread* self; KThread* owner; u32 lr[5]; } MgNote;
#define MG_NOTES 16
static MgNote s_notes[MG_NOTES];
static volatile u32 s_written, s_read, s_counts[6];
static struct { KMutex* m; u32 extra; } s_relocks[8];
static volatile u32 s_irq_relocks; /* (fix98c) */
static volatile u32 s_irq_foreign; /* (1.2.72) */
u32 melee_wii_mutex_irq_foreign(void) { return s_irq_foreign; }
u32 melee_wii_mutex_irq_relocks(void) { return s_irq_relocks; }

static void note(u32 kind, KMutex* m)
{
    u32 level = IRQ_Disable();
    s_counts[kind]++;
    /* only what corrupts libogc's queues is logged: interrupts lock the online mutexes all the time (Slippi's
     * input code runs in the pads' interrupt), and those are counted */
    if ((kind == MG_RELOCK || kind == MG_FOREIGN_UNLOCK) && s_written - s_read < MG_NOTES) {
        MgNote* n = &s_notes[s_written % MG_NOTES];
        n->kind = kind;
        n->m = m;
        n->self = KThreadGetSelf();
        n->owner = m->owner;
        u32* sp = (u32*) __builtin_frame_address(0);
        for (int i = 0; i < 5; i++) {
            n->lr[i] = 0;
            if (sp == NULL || (u32) sp < 0x80000000u || (u32) sp >= 0x94000000u || ((u32) sp & 3)) {
                continue;
            }
            sp = (u32*) sp[0];
            if (sp == NULL || (u32) sp < 0x80000000u || (u32) sp >= 0x94000000u || ((u32) sp & 3)) {
                sp = NULL;
                continue;
            }
            n->lr[i] = sp[1];
        }
        s_written++;
    }
    IRQ_Restore(level);
}

void __wrap_KMutexLock(KMutex* m)
{
    KThread* self = KThreadGetSelf();
    if (PPCIsInExcpt()) {
        note(MG_IRQ_LOCK, m);
    }
    u32 level = IRQ_Disable();
    if (m->owner == self) {
        /* libogc would queue the thread behind itself: counted instead, its unlock skipped */
        int i, free_slot = -1;
        for (i = 0; i < 8; i++) {
            if (s_relocks[i].m == m) {
                break;
            }
            if (free_slot < 0 && s_relocks[i].extra == 0) {
                free_slot = i;
            }
        }
        if (i == 8 && free_slot >= 0) {
            i = free_slot;
            s_relocks[i].m = m;
        }
        if (i < 8) {
            s_relocks[i].extra++;
        }
        IRQ_Restore(level);
        if (PPCIsInExcpt()) {
            s_irq_relocks++; /* an interrupt over the holder (Slippi's input code over the network thread): expected */
        } else {
            note(MG_RELOCK, m);
        }
        return;
    }
    if (m->owner != NULL && PPCIsInExcpt()) {
        /* (1.2.72) in an interrupt, held by another thread: libogc cannot wait here, and its try corrupted the
         * scheduler (the interrupted thread queued behind a lock it never asked for) */
        IRQ_Restore(level);
        s_irq_foreign++;
        return;
    }
    IRQ_Restore(level);
    __real_KMutexLock(m);
}

void __wrap_KMutexUnlock(KMutex* m)
{
    KThread* self = KThreadGetSelf();
    if (PPCIsInExcpt()) {
        note(MG_IRQ_UNLOCK, m);
    }
    u32 level = IRQ_Disable();
    if (m->owner != self) {
        IRQ_Restore(level);
        note(MG_FOREIGN_UNLOCK, m); /* libogc would spin forever here */
        return;
    }
    for (int i = 0; i < 8; i++) {
        if (s_relocks[i].m == m && s_relocks[i].extra != 0) {
            s_relocks[i].extra--;
            IRQ_Restore(level);
            note(MG_RELOCK_UNLOCK, m);
            return;
        }
    }
    IRQ_Restore(level);
    __real_KMutexUnlock(m);
}

void melee_wii_mutex_guard_report(void)
{
    static const char* const what[] = { "", "locked again by the thread holding it", "locked in an interrupt",
                                         "unlocked by a thread not holding it", "unlocked in an interrupt",
                                         "unlocked (the extra lock's)" };
    while (s_read != s_written) {
        MgNote n = s_notes[s_read % MG_NOTES];
        s_read++;
        WL_LOG_W("melee", "mutex guard: %08x %s (thread %08x, holder %08x; %u/%u/%u/%u/%u so far): "
                 "called from %08x %08x %08x %08x %08x", (unsigned) (u32) n.m, what[n.kind < 6 ? n.kind : 0],
                 (unsigned) (u32) n.self, (unsigned) (u32) n.owner, (unsigned) s_counts[1], (unsigned) s_counts[2],
                 (unsigned) s_counts[3], (unsigned) s_counts[4], (unsigned) s_counts[5], (unsigned) n.lr[0],
                 (unsigned) n.lr[1], (unsigned) n.lr[2], (unsigned) n.lr[3], (unsigned) n.lr[4]);
    }
}
