/* Online Play as Melee Unlocked's online menu (sourceport/game/shim/
 * mu_online_pages.inc, mu_menu_label.c): two pages, YouGame's and Slippi's,
 * Z turning between them, and Unranked's slider (left / right) choosing
 * whose Unranked it searches: "Unranked", "Both Unranked", "Slippi Unranked".
 *
 * Slippi's codeset draws the screen: main menu kind 8, options 0-4 (Ranked,
 * Unranked, Direct, Teams, Party), whose rows the game lays out by how many
 * are unlocked (mn_80229938). As Melee Unlocked's pages:
 *   YouGame: Ranked, Unranked, Doubles, Friends, Squad Strike (options 0-4,
 *            Doubles on option 2 and Friends on 3);
 *   Slippi:  Slippi Unranked, Slippi Direct, Slippi Teams, Slippi Party
 *            (options 1-4, Ranked's option 0 locked: four rows; Unranked's
 *            label on option 1 and Direct's on 2).
 * A row's press is its option's (Friends and Slippi Direct are Direct,
 * whichever option shows them): the hovered option is set to it before the
 * screen's own code sees the A. Rows the Wii can't play yet (YouGame's
 * Ranked, Doubles and Squad Strike, Slippi's Teams and Party) say so in the
 * description box, and the A is kept from the screen (the cooldown).
 *
 * - The labels and the heading ("YouGame" / "Slippi" for "Online Play") are
 *   Melee Unlocked's own art (in Slippi's letters), written into the game's
 *   loaded MnMaAll.usd.
 * - The rows each page shows: the Wii's boot codes' lock at mn_80229938
 *   (their "li r0, 0x19" mask), 0 on YouGame's page, 1 on Slippi's.
 * - Z: the other page (so_client_switch_provider), the screen rebuilt as the
 *   game's own menus change (mn_80229894, as Melee Unlocked's pages_flip),
 *   from the screen's proc (its gobj found and made the current one).
 * - The description box: the row's own words (Friends, Doubles, Squad
 *   Strike) or the game's, then "  Z: Slippi" or "  Z: YouGame" (the
 *   description's creation, mn_80229A7C, is redirected here:
 *   cmake/Wii.cmake); in their place a notice until the cursor moves, or
 *   "Searching YouGame and Slippi." on Both Unranked (pages_describe).
 * - Unranked's slider (YouGame | Both | Slippi) and, on YouGame's page,
 *   Ranked's (Ranked | Ranked Doubles): left / right (d-pad, stick) or
 *   L / R, with the Rules menu's value arrows on the hovered row; Unranked's
 *   and Ranked Doubles' labels 192 texels wide on a widened quad, Squad
 *   Strike's quad widened and raised (Melee Unlocked's mu_menu_label.c).
 *
 * Each frame of the main menu: mod_menu.c's melee_wii_menu_frame calls
 * melee_wii_online_switch_frame first; pad.c's scene hook, before the main
 * menu's scene, melee_wii_online_scene. */

#ifdef MELEE_ORIG_CODE

#include "melee_wii.h"

#include <stdio.h>
#include <string.h>

#include <dolphin/gx/GXEnum.h>
#include <dolphin/os.h>

#include "launcher.h"
#include "online_pages_art.h"
#include "slippi/so_provider.h"
#include "slippi/so_wii.h"

/* ---- the game's (1.02) --------------------------------------------------- */

void GXInvalidateTexAll(void);
void DCFlushRange(void* addr, u32 len);
void ICInvalidateRange(void* addr, u32 len);
void lbAudioAx_80024030(int sound); /* 0 back, 1 forward, 2 move */
void mn_80229A7C(void* data, int menu_kind, int selection); /* the hovered row's description */
void mn_80229894(s32 menu, u16 selection, s32 state);     /* a main menu screen built */
u8* so_files_data(const char* name, u32* size);            /* slippi/so_files.c: Slippi's menu files */

/* sysdolphin/baselib/sislib.h's, only the fields used here (the game's text) */
typedef struct SisBuffer {
    u8* end;
    u8* data;
    u32 size;
    u32 count;
} SisBuffer;
typedef struct SisText SisText; /* HSD_Text */
#define TEXT_SIS(t) (*(u8**) ((u8*) (t) + 0x5C))          /* .sis_buffer */
#define TEXT_X60(t) (*(u8**) ((u8*) (t) + 0x60))          /* .x60: position in it */
#define TEXT_ALLOC(t) (*(SisBuffer**) ((u8*) (t) + 0x64)) /* .alloc_data */
s32 HSD_SisLib_803A67EC(u8* out, u8* text); /* ASCII to SIS */
void* HSD_SisLib_Alloc(s32 size);
void HSD_SisLib_Free(void* p);

#define MAIN_MENU_KIND (*(volatile u8*) 0x804A04F0)       /* mn_804A04F0.cur_menu */
#define MAIN_MENU_HOVERED (*(volatile u16*) 0x804A04F2)   /* mn_804A04F0.hovered_selection */
#define MAIN_MENU_ENTERING (*(volatile u8*) 0x804A0501)   /* mn_804A04F0.entering_menu */
#define MAIN_MENU_COOLDOWN (*(volatile u16*) 0x804D6BC8)  /* mn_804D6BC8.cooldown */
#define MN_ARCHIVE (*(u8* volatile*) 0x804D6BB8)           /* mn_804D6BB8: MnMaAll's HSD_Archive */
#define MN_KINDS 0x803EB6B0u                               /* mn_803EB6B0: MenuKindData, 0x14 each */
#define CURRENT_PROC_GOBJ (*(void* volatile*) 0x804D781C)  /* HSD_GObj_CurrentInvokedProcGObj */
#define PLINK_HEADS (*(u8*** volatile) 0x804D782C)         /* HSD_GObjPLinkHead */
#define PLINK_MAX (*(volatile u8*) 0x804CE380)              /* HSD_GObjLibInitData.p_link_max */
#define MENU_KIND_ONLINE 8
#define STATE_ENTER_TO 1 /* MENU_STATE_ENTER_TO: the panel slides in, as a submenu */
#define STATE_EXIT_TO 3  /* MENU_STATE_EXIT_TO: as going back */
/* HSD_PadCopyStatus[4] (sysdolphin/baselib/controller.h, 0x44 each) */
#define PAD_TRIGGERED(pad) (*(volatile u32*) (0x804C20BCu + (pad) * 0x44u + 0x8))  /* .trigger */
#define PAD_REPEATED(pad) (*(volatile u32*) (0x804C20BCu + (pad) * 0x44u + 0xC))  /* .repeat */
#define PAD_ERR(pad) (*(volatile s8*) (0x804C20BCu + (pad) * 0x44u + 0x41))       /* .err: 0 connected */
#define PAD_LEFT 0x1u
#define PAD_RIGHT 0x2u
#define PAD_Z 0x10u
#define PAD_R 0x20u
#define PAD_L 0x40u
#define PAD_A 0x100u
#define PAD_START 0x1000u
#define PAD_DOWN 0x4u
#define PAD_UP 0x8u
#define PAD_B 0x200u
#define PAD_STICK_UP 0x10000u
#define PAD_STICK_DOWN 0x20000u
#define PAD_STICK_LEFT 0x40000u
#define PAD_STICK_RIGHT 0x80000u
/* Unranked's slider, as Melee Unlocked's: left / right on the d-pad or the
 * stick (repeating while held, as the menu's own moves) or L / R (presses) */
#define SLIDER_LEFT (PAD_LEFT | PAD_STICK_LEFT)
#define SLIDER_RIGHT (PAD_RIGHT | PAD_STICK_RIGHT)

/* Slippi's MnMaAll.usd (as so_files.c makes it from the disc and its
 * patch): where the options' labels and the heading are, file offsets */
#define FILE_HEADER 0x20u
#define OFF_HEADING 0x67F80u /* "Online Play", 168x28 I4 */
enum { OPT_RANKED, OPT_UNRANKED, OPT_DIRECT, OPT_TEAMS, OPT_PARTY, OPTS };
static const u32 OPT_OFF[OPTS] = { 0xF2640u, 0xF3C40u, 0x6EC0u, 0x16C0u, 0x20u };

/* Each page: what each option shows (its label) and does (the option whose
 * press and description it has) */
enum { SHOW_RANKED, SHOW_UNRANKED, SHOW_DOUBLES, SHOW_FRIENDS, SHOW_SQUAD, SHOW_SLP_DIRECT, SHOW_SLP_TEAMS,
       SHOW_SLP_PARTY };
static const u8 PAGE_SHOW[2][OPTS] = {
    /* Slippi */ { SHOW_RANKED, SHOW_UNRANKED, SHOW_SLP_DIRECT, SHOW_SLP_TEAMS, SHOW_SLP_PARTY },
    /* YouGame */ { SHOW_RANKED, SHOW_UNRANKED, SHOW_DOUBLES, SHOW_FRIENDS, SHOW_SQUAD },
};
static const u8 PAGE_DOES[2][OPTS] = {
    /* Slippi */ { OPT_RANKED, OPT_UNRANKED, OPT_DIRECT, OPT_TEAMS, OPT_PARTY },
    /* YouGame: Ranked is the codeset's own Ranked (its GameSetup between games), as Melee Unlocked's */
    /* YouGame: Doubles is the codeset's Unranked select searching YouGame Doubles (so_client_set_doubles) */
    /* YouGame */ { OPT_RANKED, OPT_UNRANKED, OPT_UNRANKED, OPT_DIRECT, OPT_PARTY },
};
static const u8 PAGE_LOCK[2] = { 0x01, 0x00 }; /* mn_80229938's mask: Slippi's page has no Ranked */
/* Z: the option the cursor goes to on the other page, Melee Unlocked's
 * pages_partner: Unranked and Unranked,
 * YouGame Ranked and Slippi Direct, Friends and Doubles to Slippi Teams (and
 * Teams back to Doubles), Squad Strike and Slippi Party */
static const u8 TURN_TO[2][OPTS] = {
    /* from Slippi's (options 1 Unranked, 2 Direct, 3 Teams, 4 Party) to
     * YouGame's (0 Ranked, 1 Unranked, 2 Doubles, 3 Friends, 4 Squad Strike) */
    { 1, 1, 0, 2, 4 },
    /* from YouGame's to Slippi's */
    { 2, 1, 3, 3, 4 },
};

#define SETTLE_FRAMES 30  /* after a page turn: no Z or slider for half a second */

static int s_lock_set = -1;     /* the mask written, or -1 not yet */
static u32* s_lock_insn;        /* the boot codes' "li r0, mask" */
static u8* s_painted;           /* the archive whose labels are ours, and for what: */
static int s_painted_page = -1, s_painted_unranked = -1;
static void* s_menu;            /* the screen's MainMenuData (from its descriptions) */
static void* s_described;       /* the description this file last wrote */
static const char* s_notice;    /* a notice in the description box, until the cursor moves: */
static int s_notice_opt;        /* the option it was shown on */
static int s_settle;            /* frames left before input counts again */
static int s_ranked_doubles;    /* YouGame's Ranked slider: 0 Ranked, 1 Ranked Doubles (each game starts on Ranked) */

static int page_now(void)
{
    int page = so_wii_provider();
    return page == 1 ? 1 : 0;
}

/* ---- the rows each page shows ------------------------------------------- */

/* The Wii's boot codes (g_online_boot.bin) at mn_80229938: "cmpwi r3, 8;
 * bne; li r0, 0x19; srw r0, r0, r4; andi. r0, r0, 1; beq; li r3, 0; blr":
 * options 0, 3 and 4 of the Online Play screen locked. Its mask becomes the
 * page's: this file says why a row can't be played (row_locked). */
static void set_lock(int page)
{
    u32 mask = PAGE_LOCK[page];
    if (s_lock_insn == NULL) {
        u32 insn = *(volatile u32*) 0x80229938;
        s32 offset;
        u32* code;
        if ((insn & 0xFC000003u) != 0x48000000u) {
            return;
        }
        offset = (s32) (insn & 0x03FFFFFCu);
        if (offset & 0x02000000) {
            offset -= 0x04000000;
        }
        code = (u32*) (0x80229938u + (u32) offset);
        for (u32 i = 0; i < 12 && s_lock_insn == NULL; i++) {
            if (code[i] == 0x2C030008u && (code[i + 2] & 0xFFFF0000u) == 0x38000000u) {
                s_lock_insn = &code[i + 2];
            }
        }
        if (s_lock_insn == NULL) {
            OSReport("online: the boot codes' lock is not the one known: Online Play keeps its rows\n");
            s_lock_set = 0x19;
            return;
        }
    }
    if ((int) mask == s_lock_set) {
        return;
    }
    *s_lock_insn = 0x38000000u | mask; /* li r0, mask */
    DCFlushRange(s_lock_insn, 4);
    ICInvalidateRange(s_lock_insn, 4);
    s_lock_set = (int) mask;
}

/* What each option does on the page can't be played on the Wii yet */
static int row_locked(int page, int opt)
{
    int does = PAGE_DOES[page][opt];
    if (PAGE_SHOW[page][opt] == SHOW_RANKED)
        return page != 1; /* YouGame Ranked and Ranked Doubles play */
    if (PAGE_SHOW[page][opt] == SHOW_DOUBLES)
        return 0; /* YouGame Doubles plays (the Unranked select, a 2v2 search) */
    return does == OPT_RANKED || does == OPT_TEAMS || does == OPT_PARTY;
}

static const char* row_notice(int page, int opt)
{
    switch (PAGE_SHOW[page][opt]) {
    case SHOW_RANKED: return s_ranked_doubles ? "Ranked Doubles is not on the Wii yet." : "YouGame Ranked is not on the Wii yet.";
    case SHOW_DOUBLES: return "Doubles is not on the Wii yet.";
    case SHOW_SQUAD: return "Squad Strike is not on the Wii yet.";
    case SHOW_SLP_TEAMS: return "Slippi Teams is not on the Wii yet.";
    default: return "Slippi Party is not on the Wii yet.";
    }
}

/* A row's own words in the description box (Melee Unlocked's
 * pages_row_words, outside its launcher): NULL for the rows whose option is
 * their own, which keep the game's (Slippi's) words */
static const char* row_words(int page, int opt)
{
    switch (PAGE_SHOW[page][opt]) {
    case SHOW_RANKED: return s_ranked_doubles ? "2v2 with players YouGame finds." : "Best of 3 for your YouGame rank.";
    case SHOW_FRIENDS: return "Play a friend by code.";
    case SHOW_DOUBLES: return "Play 2v2 with players YouGame finds.";
    case SHOW_SQUAD: return "Play with 4 fighters each.";
    default: return NULL;
    }
}

/* The rows with a slider and its arrows: Unranked (YouGame | Both | Slippi)
 * on both pages, Ranked (Ranked | Ranked Doubles) on YouGame's */
static int row_slider(int page, int opt)
{
    if (opt < 0 || opt >= OPTS) {
        return 0;
    }
    /* Melee Unlocked's: Unranked's slider on both pages, Ranked's (Ranked | Ranked Doubles) on YouGame's */
    return PAGE_DOES[page][opt] == OPT_UNRANKED || (page == 1 && PAGE_SHOW[page][opt] == SHOW_RANKED);
}

/* ---- the labels and the heading ----------------------------------------- */

static const u8* show_art(int show, int unranked)
{
    switch (show) {
    case SHOW_RANKED: return ART_YG_RANKED;
    case SHOW_UNRANKED: return unranked == 2 ? ART_UN_BOTH : unranked == 1 ? ART_UN_YOUGAME : ART_UN_SLIPPI;
    case SHOW_DOUBLES: return ART_YG_DOUBLES;
    case SHOW_FRIENDS: return ART_YG_FRIENDS;
    case SHOW_SQUAD: return ART_YG_SQUAD;
    case SHOW_SLP_DIRECT: return ART_SLP_DIRECT;
    case SHOW_SLP_TEAMS: return ART_SLP_TEAMS;
    default: return ART_SLP_PARTY;
    }
}

/* The game's copy of MnMaAll.usd (its data after the 0x20-byte header),
 * when it is Slippi's: the same size as so_files.c's, and at the heading
 * either Slippi's own texels or ours */
static u8* menu_file(void)
{
    u8* archive = MN_ARCHIVE;
    u32 size = 0;
    u8* file = so_files_data("MnMaAll.usd", &size);
    u8* data;
    if (archive == NULL || file == NULL || size < OFF_HEADING + ART_HEAD_BYTES || *(u32*) archive != size) {
        return NULL;
    }
    data = *(u8**) (archive + 0x20); /* HSD_Archive.data */
    if (data == NULL) {
        return NULL;
    }
    if (memcmp(data + OFF_HEADING - FILE_HEADER, file + OFF_HEADING, 64) != 0 &&
        memcmp(data + OFF_HEADING - FILE_HEADER, ART_HEAD_YOUGAME, 64) != 0 &&
        memcmp(data + OFF_HEADING - FILE_HEADER, ART_HEAD_SLIPPI, 64) != 0)
    {
        return NULL;
    }
    return data;
}

static void put(u8* data, u32 off, const u8* art, u32 len)
{
    memcpy(data + off - FILE_HEADER, art, len);
    DCFlushRange(data + off - FILE_HEADER, len);
}

static void paint(int page, int unranked)
{
    u8* data = menu_file();
    const u8* head;
    if (data == NULL) {
        return;
    }
    head = page ? ART_HEAD_YOUGAME : ART_HEAD_SLIPPI;
    if (data == s_painted && page == s_painted_page && unranked == s_painted_unranked &&
        memcmp(data + OFF_HEADING - FILE_HEADER, head, 64) == 0)
    {
        /* every row's label still ours too (Seimy 12-11: a row showed Slippi's own "Unranked" again
         * while the heading was ours, and the page looked like Slippi's standard menu) */
        int ok = 1;
        for (int opt = 0; opt < OPTS && ok; opt++) {
            ok = memcmp(data + OPT_OFF[opt] - FILE_HEADER, show_art(PAGE_SHOW[page][opt], unranked), 64) == 0;
        }
        if (ok) {
            return; /* (a new scene loads the file again: then it is painted again) */
        }
        OSReport("online: a row's label was the game's again: painted again\n");
    }
    for (int opt = 0; opt < OPTS; opt++) {
        put(data, OPT_OFF[opt], show_art(PAGE_SHOW[page][opt], unranked), ART_LABEL_BYTES);
    }
    put(data, OFF_HEADING, head, ART_HEAD_BYTES);
    GXInvalidateTexAll();
    s_painted = data;
    s_painted_page = page;
    s_painted_unranked = unranked;
}

/* ---- the description box ------------------------------------------------- */

/* SIS command lengths (HSD_SisLib_803A6478) and the row's own formatting up
 * to its first glyph: Melee Unlocked's mu_menu_label.h */
static int sis_size(unsigned op)
{
    switch (op) {
    case 5: return 3;
    case 6: case 7: case 8: case 9: case 10: case 14: return 5;
    case 12: return 4;
    default: return 1;
    }
}

static int sis_prefix(const u8* stream)
{
    int n = 0;
    while (stream != NULL && n < 128) {
        unsigned op = stream[n];
        if (op >= 0x20 || op == 0x1a) {
            return n;
        }
        if (!op || op == 8 || op == 9) {
            return 0;
        }
        n += sis_size(op);
    }
    return 0;
}

/* The description's words kept (keep) or not, then message: Melee Unlocked's
 * mu_menu_description_append, in the description's own formatting */
static void describe_text(SisText* text, int keep, const char* message)
{
    u8 encoded[256], stream[768];
    const u8* src;
    SisBuffer* alloc;
    int prefix, n, length;
    if (text == NULL || (src = TEXT_SIS(text)) == NULL || strlen(message) > 80) {
        return;
    }
    prefix = sis_prefix(src);
    if (prefix == 0) {
        return;
    }
    memcpy(stream, src, (u32) prefix);
    n = prefix;
    for (int i = prefix; keep && i < 400 && n < 500;) {
        unsigned op = src[i];
        int size = op >= 0x20 ? 2 : sis_size(op);
        if (!op || op == 8 || op == 9) {
            break;
        }
        if (op >= 0x20 || op == 0x1a) {
            memcpy(stream + n, src + i, (u32) size);
            n += size;
        }
        i += size;
    }
    length = HSD_SisLib_803A67EC(encoded, (u8*) message);
    for (int i = 0; i < length && n < 740;) {
        unsigned op = encoded[i];
        int size = op >= 0x20 ? 2 : sis_size(op);
        if (op >= 0x20 || op == 0x1a) {
            memcpy(stream + n, encoded + i, (u32) size);
            n += size;
        }
        i += size;
    }
    stream[n] = 0;
    alloc = (SisBuffer*) HSD_SisLib_Alloc(sizeof(*alloc));
    if (alloc == NULL) {
        return;
    }
    alloc->data = (u8*) HSD_SisLib_Alloc(n + 1);
    if (alloc->data == NULL) {
        HSD_SisLib_Free(alloc);
        return;
    }
    memcpy(alloc->data, stream, (u32) n + 1);
    alloc->end = alloc->data + n;
    alloc->size = n + 1;
    alloc->count = 0;
    if (TEXT_ALLOC(text) != NULL) {
        HSD_SisLib_Free(TEXT_ALLOC(text)->data);
        HSD_SisLib_Free(TEXT_ALLOC(text));
    }
    TEXT_ALLOC(text) = alloc;
    TEXT_SIS(text) = alloc->data;
    TEXT_X60(text) = NULL;
}

#define MENU_DESCRIPTION(data) (*(SisText**) ((u8*) (data) + 0xAC)) /* MainMenuData.description */

/* cmake/Wii.cmake's redirects of the game's mn_80229A7C (fn_8022AFEC,
 * mn_8022B3A0): the hovered row's description; on Online Play the words of
 * what the row does, then the page's Z, or a notice */
void melee_wii_menu_describe(void* data, int menu_kind, int selection)
{
    int page;
    if (menu_kind != MENU_KIND_ONLINE || so_wii_provider() < 0 || selection < 0 || selection >= OPTS) {
        mn_80229A7C(data, menu_kind, selection);
        return;
    }
    page = page_now();
    s_menu = data;
    mn_80229A7C(data, menu_kind, PAGE_DOES[page][selection]);
    {
        /* Melee Unlocked's pages_describe: a line in place of the words and
         * the Z (a notice, Unranked's Both), else the row's own words if it
         * has them (else the game's, of the option it does), then the Z */
        const char* hint = page ? "  Z: Slippi" : so_wii_yougame_linked() ? "  Z: YouGame" : "  Z: YouGame (link it)";
        const char* own = row_words(page, selection);
        const char* line = s_notice != NULL && selection == s_notice_opt ? s_notice
                           : PAGE_SHOW[page][selection] == SHOW_UNRANKED && so_wii_unranked_provider() == 2
                               ? "Searching YouGame and Slippi."
                               : NULL;
        if (line != NULL) {
            describe_text(MENU_DESCRIPTION(data), 0, line);
        } else if (own != NULL) {
            char words[96];
            snprintf(words, sizeof(words), "%s%s", own, hint);
            describe_text(MENU_DESCRIPTION(data), 0, words);
        } else {
            describe_text(MENU_DESCRIPTION(data), 1, hint);
        }
    }
    s_described = MENU_DESCRIPTION(data);
}

/* cmake/Wii.cmake's redirect in mn_8022B3A0, which builds a main menu screen
 * (and its first description inline, out of the redirect's reach): its
 * MainMenuData, kept; the next frame finds the description new, and writes it */
void GObj_InitUserData(void* gobj, u8 kind, void (*remove)(void*), void* data);
static void arrows_show(void* data, int show);
void melee_wii_menu_panel(void* gobj, u8 kind, void (*remove)(void*), void* data)
{
    GObj_InitUserData(gobj, kind, remove, data);
    arrows_show(s_menu, 0); /* (the screen left slides out without them) */
    s_menu = data;
    s_described = NULL;
}

static void redescribe(void)
{
    if (s_menu != NULL && MAIN_MENU_KIND == MENU_KIND_ONLINE) {
        melee_wii_menu_describe(s_menu, MENU_KIND_ONLINE, MAIN_MENU_HOVERED);
    }
}

static void notice(const char* text)
{
    s_notice = text;
    s_notice_opt = MAIN_MENU_HOVERED;
    redescribe();
}

/* ---- Unranked's arrows --------------------------------------------------- */

/* Melee Unlocked's pages_arrows_*: the game's own value arrows of the Rules
 * menu (MenMainCursorRl_Top in MnMaAll: parts 15 and 14, the chevrons beside
 * a rule's value, with their model, material and animation), one copy
 * parented to the hovered Unranked row's plate group, so they sit in the
 * menu's scene and move, tilt and scale with the row's hover animation. The
 * rest of that cursor is hidden. Both chevrons always (the slider goes
 * round), only on the hovered Unranked row, after the plate's ring. No joint
 * is kept from one frame to the next: a freed menu's joints go to the next
 * menu's rows. */
typedef struct Jobj Jobj; /* sysdolphin/baselib/jobj.h's HSD_JObj, the fields used here */
struct Jobj {
    u8 object[8];
    Jobj* next;
    Jobj* parent;
    Jobj* child;
    u32 flags;
    void* u;
    f32 rotate[4];
    f32 scale[3];
    f32 translate[3];
};
#define JOBJ_HIDDEN (1u << 4)
#define JOBJ_MTX_INDEP_SRT (1u << 25)
typedef struct ModelDesc {
    void* joint;
    void* animjoint;
    void* matanim_joint;
    void* shapeanim_joint;
} ModelDesc;
#define RULES_CURSOR ((ModelDesc*) 0x804A0558u) /* MenMainCursorRl_Top, loaded with the main menu */
#define MENU_TREE(data) ((Jobj**) ((u8*) (data) + 0x4))     /* MainMenuData.tree */
#define MENU_STATE(data) (*(volatile u8*) ((u8*) (data) + 0x2)) /* MainMenuData.state */
#define STATE_EXIT_FROM 2
#define STATE_ENTER_FROM 4
Jobj* HSD_JObjLoadJoint(void* joint);
void HSD_JObjAddAnimAll(Jobj* jobj, void* anim, void* matanim, void* shapeanim);
void HSD_JObjReqAnimAll(Jobj* jobj, f32 frame);
void HSD_JObjAnimAll(Jobj* jobj);
void HSD_JObjSetFlagsAll(Jobj* jobj, u32 flags);
void HSD_JObjClearFlagsAll(Jobj* jobj, u32 flags);
void HSD_JObjAddChild(Jobj* jobj, Jobj* child);
void HSD_JObjSetMtxDirty(Jobj* jobj);
int lb_80011E24(Jobj* root, Jobj** out, ...);   /* the joints at depth-first indices, -1 ends */
f32 mn_8022ED6C(Jobj* jobj, void* loop);        /* AnimLoopSettings: a looping animation's frame */
int mn_80229A04(int menu_kind, int selection); /* the option's row (its unlocked ones before it) */
int mn_80229938(int menu_kind, int selection); /* the option unlocked */

#define ARROW_LX 7.6384f /* the chevron pointing left */
#define ARROW_RX 7.8151f /* the chevron pointing right */
#define ARROW_Y (-0.0660f)
#define ARROW_LY 0.0115f /* the left chevron's own lift */
#define ARROW_Z 0.1f
#define ARROW_K 0.312f   /* each chevron's mesh sits K * scale off its joint */
#define ARROW_SCALE 0.6f
#define GROUP_KIDS 5     /* the row's plate group: plate, label, ring, glow, particle; the arrows sixth */
static f32 s_arrows_anim[3] = { 0.0f, 199.0f, 0.0f }; /* the Rules menu's value arrows */

static Jobj* part_of(Jobj* root, int index)
{
    Jobj* part = NULL;
    lb_80011E24(root, &part, index, -1);
    return part;
}

static Jobj* row_group(void* data, int opt)
{
    Jobj* slot;
    if (data == NULL || opt < 0 || opt >= OPTS || (u8) mn_80229938(MENU_KIND_ONLINE, opt) == 0) {
        return NULL;
    }
    slot = MENU_TREE(data)[4 + mn_80229A04(MENU_KIND_ONLINE, opt)]; /* the rows hang from tree 4.. */
    return slot != NULL && slot->child != NULL ? part_of(slot->child, 1) : NULL;
}

static Jobj* arrows_of(Jobj* group)
{
    Jobj* found = NULL;
    int n = 0;
    for (Jobj* j = group != NULL ? group->child : NULL; j != NULL; j = j->next) {
        if (n++ == GROUP_KIDS) {
            found = j;
        }
    }
    return n == GROUP_KIDS + 1 ? found : NULL;
}

static Jobj* arrows_load(Jobj* group)
{
    static const int HIDE[] = { 2, 7, 8, 16 }; /* the cursor's plate, label, highlight */
    Jobj* j;
    int n = 0;
    for (Jobj* kid = group->child; kid != NULL; kid = kid->next) {
        n++;
    }
    if (n != GROUP_KIDS || RULES_CURSOR->joint == NULL) {
        return NULL; /* (not the row as the menu builds it) */
    }
    j = HSD_JObjLoadJoint(RULES_CURSOR->joint);
    if (j == NULL) {
        return NULL;
    }
    HSD_JObjAddAnimAll(j, RULES_CURSOR->animjoint, RULES_CURSOR->matanim_joint, RULES_CURSOR->shapeanim_joint);
    HSD_JObjReqAnimAll(j, 0.0f);
    HSD_JObjAnimAll(j);
    for (u32 i = 0; i < sizeof(HIDE) / sizeof(HIDE[0]); i++) {
        Jobj* part = part_of(j, HIDE[i]);
        if (part != NULL) {
            HSD_JObjSetFlagsAll(part, JOBJ_HIDDEN);
        }
    }
    HSD_JObjAddChild(group, j); /* after the row's own five: the menu's part indices stay */
    OSReport("online: Unranked's arrows: the Rules menu's value arrows\n");
    return j;
}

static void arrow_place(Jobj* part, f32 x, f32 y, f32 scale)
{
    if (part == NULL) {
        return;
    }
    part->translate[0] = x;
    part->translate[1] = y;
    part->translate[2] = ARROW_Z;
    part->scale[0] = scale;
    part->scale[1] = scale;
    if (!(part->flags & JOBJ_MTX_INDEP_SRT)) {
        HSD_JObjSetMtxDirty(part);
    }
    HSD_JObjClearFlagsAll(part, JOBJ_HIDDEN);
}

/* data: the Online Play panel; show: the arrows on its hovered Unranked
 * row, every other copy in its rows hidden (all of them when it leaves) */
static void arrows_show(void* data, int show)
{
    Jobj *group = NULL, *arrows;
    int opt = MAIN_MENU_HOVERED;
    if (data == NULL || *(volatile u8*) data != MENU_KIND_ONLINE) {
        return;
    }
    if (show && MAIN_MENU_KIND == MENU_KIND_ONLINE && MENU_STATE(data) != STATE_EXIT_FROM &&
        MENU_STATE(data) != STATE_ENTER_FROM && row_slider(page_now(), opt))
    {
        group = row_group(data, opt);
    }
    for (int i = 0; i < 10; i++) {
        Jobj* slot = MENU_TREE(data)[4 + i];
        Jobj* other;
        if (slot == NULL || slot->child == NULL) {
            continue;
        }
        other = part_of(slot->child, 1);
        if (other != NULL && other != group && (arrows = arrows_of(other)) != NULL) {
            HSD_JObjSetFlagsAll(arrows, JOBJ_HIDDEN);
        }
    }
    if (group == NULL) {
        return;
    }
    arrows = arrows_of(group);
    if (arrows == NULL && (arrows = arrows_load(group)) == NULL) {
        return;
    }
    {
        Jobj* animated = part_of(arrows, 13); /* the chevrons' own animation, looping */
        if (animated != NULL) {
            HSD_JObjClearFlagsAll(animated, JOBJ_HIDDEN);
            mn_8022ED6C(animated, s_arrows_anim);
        }
    }
    arrow_place(part_of(arrows, 15), ARROW_LX, ARROW_Y + ARROW_LY - ARROW_K * ARROW_SCALE, ARROW_SCALE);
    arrow_place(part_of(arrows, 14), ARROW_RX, ARROW_Y + ARROW_K * ARROW_SCALE, ARROW_SCALE);
}

/* ---- the rows' labels: Unranked's and Squad Strike's width ---------------- */

/* Melee Unlocked's pages_label_swap and row_geo_apply (mu_menu_label.c),
 * release build: Unranked's three labels are 192 texels wide (its art as it
 * is, on a label quad widened to match), Squad Strike's 176-texel label is
 * drawn on a 192-texel quad raised 2.5 texels, and every row's ring and
 * particle point sit at 5.95 and 7.1. The other rows' labels are the archive's
 * texels (paint). A row's plate, label and glow share one position array: a
 * widened row gets its own copy, the archive and the other rows stay. */
typedef struct ImageDesc { /* HSD_ImageDesc */
    const void* image_ptr;
    u16 width;
    u16 height;
    u32 format;
    u32 mipmap;
    f32 min_lod;
    f32 max_lod;
} ImageDesc;
typedef struct VtxDesc { /* HSD_VtxDescList */
    u32 attr;
    u32 attr_type;
    u32 comp_cnt;
    u32 comp_type;
    u8 frac;
    u8 pad;
    u16 stride;
    const u8* vertex;
} VtxDesc;
_Static_assert(sizeof(ImageDesc) == 24 && sizeof(VtxDesc) == 24, "HSD's layouts");
#define DOBJ_OF(jobj) (*(u8**) ((u8*) (jobj) + 0x18))   /* HSD_JObj.u.dobj */
#define DOBJ_NEXT(d) (*(u8**) ((d) + 0x4))
#define DOBJ_MOBJ(d) (*(u8**) ((d) + 0x8))
#define DOBJ_POBJ(d) (*(u8**) ((d) + 0xC))
#define MOBJ_TOBJ(m) (*(u8**) ((m) + 0x8))
#define TOBJ_NEXT(t) (*(u8**) ((t) + 0x8))
#define TOBJ_IMAGE(t) (*(ImageDesc**) ((t) + 0x58))
#define POBJ_NEXT(p) (*(u8**) ((p) + 0x4))
#define POBJ_VERTS(p) (*(VtxDesc**) ((p) + 0x8))
#define POBJ_FLAGS(p) (*(u16*) ((p) + 0xC))
#define POBJ_N_DISPLAY(p) (*(u16*) ((p) + 0xE))
#define POBJ_DISPLAY(p) (*(u8**) ((p) + 0x10))
#define JOBJ_PTCL (1u << 5)
#define JOBJ_SPLINE (1u << 14)
#define LABEL_W 176
#define LABEL_H 30
#define WIDE_W 192
#define ROW_TEXEL (4.69677734375f * 2.0f / 176.0f) /* the label quad's units per texel */
enum { ROW_PARTS = 3, ROW_VERTS = 128, ROW_ATTRS = 8 };
enum { GEO_UNRANKED, GEO_SQUAD, GEOS };
typedef struct RowGeo {
    u8 pos[ROW_VERTS * 6] __attribute__((aligned(32)));
    VtxDesc list[ROW_PARTS][ROW_ATTRS];
    VtxDesc* orig[ROW_PARTS];
    const void* src;
    int width, shift;
    f32 lift;
} RowGeo;
static RowGeo s_geo[GEOS];
static ImageDesc s_wide_image[4];  /* Unranked's YouGame, Both, Slippi; Ranked Doubles */
static ImageDesc* s_wide_from[4]; /* the archive's each was made from */
void GXInvalidateVtxCache(void);

static void set_x(Jobj* j, f32 x)
{
    if (j != NULL && j->translate[0] != x) {
        j->translate[0] = x;
        if (!(j->flags & JOBJ_MTX_INDEP_SRT)) {
            HSD_JObjSetMtxDirty(j);
        }
    }
}

static VtxDesc* geo_original(VtxDesc* verts, int part)
{
    for (int k = 0; k < GEOS; k++) {
        if (verts == s_geo[k].list[part]) {
            return s_geo[k].orig[part];
        }
    }
    return verts;
}

static int attr_size(const VtxDesc* v)
{
    if (v->attr_type == GX_INDEX8) {
        return 1;
    }
    if (v->attr_type == GX_INDEX16) {
        return 2;
    }
    if (v->attr_type != GX_DIRECT) {
        return 0;
    }
    if (v->attr <= GX_VA_TEX7MTXIDX) {
        return 1;
    }
    if (v->attr == GX_VA_CLR0 || v->attr == GX_VA_CLR1) {
        switch (v->comp_type) {
        case GX_RGB565: case GX_RGBA4: return 2;
        case GX_RGB8: case GX_RGBA6: return 3;
        default: return 4;
        }
    }
    return 0;
}

/* The position indices this shape's display list uses (owner[i] = part + 1) */
static int geo_scan(u8* p, const VtxDesc* list, u8* owner, int part, int* count)
{
    int stride = 0, offset = -1, wide = 0, size;
    const u8 *cursor, *end;
    for (const VtxDesc* v = list; v->attr != GX_VA_NULL; ++v) {
        if (!(size = attr_size(v))) {
            return 0;
        }
        if (v->attr == GX_VA_POS) {
            offset = stride;
            wide = size == 2;
        }
        stride += size;
    }
    if (offset < 0 || POBJ_DISPLAY(p) == NULL) {
        return 0;
    }
    cursor = POBJ_DISPLAY(p);
    end = cursor + POBJ_N_DISPLAY(p) * 32;
    while (cursor + 3 <= end && (*cursor & 0xf8) != 0) {
        int n = (cursor[1] << 8) | cursor[2];
        cursor += 3;
        if (cursor + n * stride > end) {
            return 0;
        }
        for (int i = 0; i < n; ++i, cursor += stride) {
            int index = cursor[offset];
            if (wide) {
                index = (index << 8) | cursor[offset + 1];
            }
            if (index >= ROW_VERTS || (owner[index] && owner[index] != part + 1)) {
                return 0;
            }
            owner[index] = (u8) (part + 1);
            if (index + 1 > *count) {
                *count = index + 1;
            }
        }
    }
    return 1;
}

/* geo: s_geo's index, or -1 the archive's own geometry (width 176) */
static void geo_apply(Jobj* label, int geo, int width, int shift, f32 lift)
{
    Jobj *group, *kids[5], *parts[ROW_PARTS];
    u8* p[ROW_PARTS];
    VtxDesc* orig[ROW_PARTS];
    const VtxDesc* pos = NULL;
    RowGeo* g;
    static f32 v[ROW_VERTS][3];
    static u8 owner[ROW_VERTS];
    f32 d, big = 0.0f;
    int n = 0, i, k, count = 0, frac;
    if (label == NULL || (group = label->parent) == NULL) {
        return;
    }
    for (Jobj* j = group->child; j != NULL && n < 5; j = j->next) {
        kids[n++] = j;
    }
    if (n < 5 || kids[1] != label) {
        return;
    }
    parts[0] = kids[0]; /* plate, label, glow */
    parts[1] = kids[1];
    parts[2] = kids[3];
    for (i = 0; i < ROW_PARTS; ++i) {
        u8* dobj = DOBJ_OF(parts[i]);
        u8* pobj;
        if ((parts[i]->flags & (JOBJ_PTCL | JOBJ_SPLINE)) || dobj == NULL || DOBJ_NEXT(dobj) != NULL ||
            (pobj = DOBJ_POBJ(dobj)) == NULL || POBJ_NEXT(pobj) != NULL || (POBJ_FLAGS(pobj) & (3 << 12)) ||
            POBJ_VERTS(pobj) == NULL)
        {
            return;
        }
        p[i] = pobj;
        orig[i] = geo_original(POBJ_VERTS(pobj), i);
    }
    /* The right-hand ring (joint 4) and the particle point (joint 10's child) */
    set_x(kids[2], 5.95f);
    if (kids[4]->child != NULL) {
        set_x(kids[4]->child, 7.1f);
    }
    if (geo < 0) {
        for (i = 0; i < ROW_PARTS; ++i) {
            POBJ_VERTS(p[i]) = orig[i];
        }
        return;
    }
    g = &s_geo[geo];
    for (i = 0; i < ROW_PARTS; ++i) {
        const VtxDesc* a;
        for (a = orig[i]; a->attr != GX_VA_NULL; ++a) {
            if (a->attr == GX_VA_POS) {
                break;
            }
        }
        if (a->attr != GX_VA_POS || a->comp_type != GX_S16 || a->comp_cnt != GX_POS_XYZ || a->stride != 6 ||
            a->vertex == NULL || (pos != NULL && pos->vertex != a->vertex))
        {
            return;
        }
        pos = a;
    }
    if (g->src == pos->vertex && g->width == width && g->shift == shift && g->lift == lift &&
        POBJ_VERTS(p[0]) == g->list[0] && POBJ_VERTS(p[1]) == g->list[1] && POBJ_VERTS(p[2]) == g->list[2])
    {
        return; /* (this row has it already) */
    }
    memset(owner, 0, sizeof(owner));
    for (i = 0; i < ROW_PARTS; ++i) {
        if (!geo_scan(p[i], orig[i], owner, i, &count)) {
            return;
        }
    }
    if (g->src != pos->vertex || g->width != width || g->shift != shift || g->lift != lift) {
        const u8* raw = pos->vertex;
        const f32 unit = 1.0f / (f32) (1 << pos->frac);
        d = (f32) shift * ROW_TEXEL;
        for (k = 0; k < count; ++k) {
            for (i = 0; i < 3; ++i) {
                v[k][i] = (f32) (s16) ((raw[k * 6 + i * 2] << 8) | raw[k * 6 + i * 2 + 1]) * unit;
            }
            if (owner[k] == 2) { /* the label quad */
                v[k][0] = v[k][0] * (f32) width / (f32) LABEL_W + d;
                v[k][1] += lift * ROW_TEXEL;
            }
            for (i = 0; i < 3; ++i) {
                if (v[k][i] > big) {
                    big = v[k][i];
                } else if (-v[k][i] > big) {
                    big = -v[k][i];
                }
            }
        }
        /* the wider quad may need a smaller fraction: plate and glow are written again at it */
        for (frac = pos->frac; frac > 0 && big * (f32) (1 << frac) > 32767.0f; --frac) {
        }
        for (k = 0; k < count; ++k) {
            for (i = 0; i < 3; ++i) {
                f32 f = v[k][i] * (f32) (1 << frac);
                s16 q = (s16) (f < 0.0f ? f - 0.5f : f + 0.5f);
                g->pos[k * 6 + i * 2] = (u8) ((u16) q >> 8);
                g->pos[k * 6 + i * 2 + 1] = (u8) q;
            }
        }
        DCFlushRange(g->pos, sizeof(g->pos));
        GXInvalidateVtxCache();
        for (i = 0; i < ROW_PARTS; ++i) {
            const VtxDesc* a = orig[i];
            for (k = 0; k < ROW_ATTRS - 1 && a[k].attr != GX_VA_NULL; ++k) {
            }
            if (a[k].attr != GX_VA_NULL) {
                g->src = NULL;
                return;
            }
            memcpy(g->list[i], a, (u32) (k + 1) * sizeof(*a));
            for (k = 0; g->list[i][k].attr != GX_VA_NULL; ++k) {
                if (g->list[i][k].attr == GX_VA_POS) {
                    g->list[i][k].frac = (u8) frac;
                    g->list[i][k].vertex = g->pos;
                }
            }
        }
        g->src = pos->vertex;
        g->width = width;
        g->shift = shift;
        g->lift = lift;
        OSReport("online: label quad %d is %d texels, centre %+d, lift %d/10 (%d positions, frac %d)\n", geo, width,
                 shift, (int) (lift * 10.0f), count, frac);
    }
    for (i = 0; i < ROW_PARTS; ++i) {
        g->orig[i] = orig[i];
        POBJ_VERTS(p[i]) = g->list[i];
    }
}

/* The label's texture, a 192-texel art (wide: 0 Unranked, 1 Both Unranked,
 * 2 Slippi Unranked, 3 Ranked Doubles) in place of the archive's, or the
 * archive's again (wide -1) */
static void label_wide(Jobj* label, int wide)
{
    static const u8* const ART[4] = { ART_UN192_YOUGAME, ART_UN192_BOTH, ART_UN192_SLIPPI, ART_DBL192_RANKED };
    for (u8* dobj = DOBJ_OF(label); dobj != NULL; dobj = DOBJ_NEXT(dobj)) {
        if (DOBJ_MOBJ(dobj) == NULL) {
            continue;
        }
        for (u8* tobj = MOBJ_TOBJ(DOBJ_MOBJ(dobj)); tobj != NULL; tobj = TOBJ_NEXT(tobj)) {
            ImageDesc* original = TOBJ_IMAGE(tobj);
            int ours = original >= &s_wide_image[0] && original < &s_wide_image[4];
            if (wide < 0) {
                if (ours && s_wide_from[original - s_wide_image] != NULL) {
                    TOBJ_IMAGE(tobj) = s_wide_from[original - s_wide_image];
                }
                continue;
            }
            if (original == NULL || original == &s_wide_image[wide] ||
                (!ours && (original->width != LABEL_W || original->height != LABEL_H || original->format != GX_TF_IA4)))
            {
                continue;
            }
            s_wide_from[wide] = ours ? s_wide_from[original - s_wide_image] : original;
            s_wide_image[wide] = *original;
            s_wide_image[wide].image_ptr = ART[wide];
            s_wide_image[wide].width = WIDE_W;
            TOBJ_IMAGE(tobj) = &s_wide_image[wide];
        }
    }
}

/* Each frame: the Online Play panel's rows as Melee Unlocked draws them */
static void labels_frame(void* data, int page, int unranked)
{
    if (data == NULL || *(volatile u8*) data != MENU_KIND_ONLINE) {
        return;
    }
    for (int opt = 0; opt < OPTS; opt++) {
        Jobj* slot;
        Jobj* label;
        if ((u8) mn_80229938(MENU_KIND_ONLINE, opt) == 0) {
            continue;
        }
        slot = MENU_TREE(data)[4 + mn_80229A04(MENU_KIND_ONLINE, opt)];
        if (slot == NULL || slot->child == NULL || (label = part_of(slot->child, 3)) == NULL) {
            continue;
        }
        switch (PAGE_SHOW[page][opt]) {
        case SHOW_UNRANKED:
            label_wide(label, unranked == 1 ? 0 : unranked == 2 ? 1 : 2);
            geo_apply(label, GEO_UNRANKED, WIDE_W, 0, 0.0f);
            break;
        case SHOW_SQUAD:
            geo_apply(label, GEO_SQUAD, WIDE_W, 0, 2.5f);
            break;
        case SHOW_RANKED:
            if (page == 1 && s_ranked_doubles) { /* as wide as Unranked's */
                label_wide(label, 3);
                geo_apply(label, GEO_UNRANKED, WIDE_W, 0, 0.0f);
                break;
            }
            label_wide(label, -1);
            geo_apply(label, -1, LABEL_W, 0, 0.0f);
            break;
        default:
            geo_apply(label, -1, LABEL_W, 0, 0.0f);
            break;
        }
    }
}

/* ---- the page turn -------------------------------------------------------- */

/* The screen's proc: the gobj whose proc is the Online Play screen's think */
static void* screen_gobj(void)
{
    void* think = *(void**) (MN_KINDS + MENU_KIND_ONLINE * 0x14u + 0x10u);
    u8** heads = PLINK_HEADS;
    if (think == NULL || heads == NULL) {
        return NULL;
    }
    for (int link = 0; link <= PLINK_MAX; link++) {
        for (u8* gobj = heads[link]; gobj != NULL; gobj = *(u8**) (gobj + 0x8)) { /* HSD_GObj.next */
            u8* proc = *(u8**) (gobj + 0x18);                                       /* HSD_GObj.proc */
            if (proc != NULL && *(void**) (proc + 0x14) == think) {                 /* .on_invoke */
                return gobj;
            }
        }
    }
    return NULL;
}

/* The screen built again for the page (its rows, its labels), sliding in as
 * the game's own menus do: Melee Unlocked's pages_flip */
static int rebuild(int page, int row)
{
    void* gobj = screen_gobj();
    void* current;
    if (gobj == NULL) {
        OSReport("online: Online Play's proc not found: the page is not turned\n");
        return -1;
    }
    set_lock(page);
    /* The old panel leaves as on any change of screen: its proc (fn_8022AFEC)
     * slides it out and frees it once its menu is not the current one, which
     * a page turn (Online Play to Online Play) would never make it see: it
     * stayed, drawn under the new one. Its MainMenuData.menu_kind, another
     * screen's (the main menu's) */
    if (s_menu != NULL && *(volatile u8*) s_menu == MENU_KIND_ONLINE) {
        arrows_show(s_menu, 0); /* (its rows leave without them) */
        *(volatile u8*) s_menu = 0;
    }
    current = CURRENT_PROC_GOBJ;
    CURRENT_PROC_GOBJ = gobj; /* (mn_80229894 frees the proc that calls it) */
    MAIN_MENU_ENTERING = page ? 0 : 1;
    mn_80229894(MENU_KIND_ONLINE, (u16) row, page ? STATE_EXIT_TO : STATE_ENTER_TO);
    CURRENT_PROC_GOBJ = current == gobj ? NULL : current;
    return 0;
}

static void remember(int provider)
{
    LauncherSettings s;
    launcher_settings_load(&s, LAUNCHER_SETTINGS);
    if (s.provider != provider) {
        s.provider = provider;
        launcher_settings_save(&s, LAUNCHER_SETTINGS);
    }
}

/* ---- each frame ------------------------------------------------------------ */

/* pad.c's melee_wii_scene: before the main menu's scene, whose Online Play
 * screen is built as it is entered (before its first frame) */
void melee_wii_online_scene(int kind)
{
    if (kind == 1 && so_wii_provider() >= 0) {
        set_lock(page_now());
        s_menu = NULL;
        s_notice = NULL;
    }
}

void melee_wii_online_switch_frame(void)
{
    int page, unranked, opt;
    u32 pressed, repeated;
    if (so_wii_provider() < 0) {
        return; /* not Slippi Online's game */
    }
    page = page_now();
    set_lock(page);
    unranked = so_wii_unranked_provider();
    if (MAIN_MENU_KIND != MENU_KIND_ONLINE) {
        s_notice = NULL;
        return;
    }
    opt = MAIN_MENU_HOVERED;
    if (s_notice != NULL && opt != s_notice_opt) {
        s_notice = NULL; /* (the new row's description is the game's, written without it) */
    }
    pressed = 0;
    repeated = 0;
    if (MAIN_MENU_COOLDOWN == 0) {
        /* the buttons pressed this frame on each connected controller
         * (HSD_PadCopyStatus; gm_1A36.c's slot 4 kept an old press, and an
         * unplugged port's own fields drift) */
        for (u32 pad = 0; pad < 4; pad++) {
            if (PAD_ERR(pad) == 0) {
                pressed |= PAD_TRIGGERED(pad);
                repeated |= PAD_TRIGGERED(pad) | PAD_REPEATED(pad);
            }
        }
    }
    if ((pressed & (PAD_A | PAD_START | PAD_B)) || (repeated & (PAD_UP | PAD_DOWN | PAD_STICK_UP | PAD_STICK_DOWN))) {
        /* (Melee Unlocked's: no page turn or slider on a frame the menu has
         * a confirm, a back or a move up or down) */
        u32 keep = pressed & (PAD_A | PAD_START);
        pressed = keep;
        repeated = 0;
    }
    if (s_settle > 0) {
        s_settle--;
        pressed &= ~(PAD_Z | PAD_L | PAD_R);
        repeated = 0;
    }
    if ((pressed & PAD_Z) && page == 0 && !so_wii_yougame_linked()) {
        /* owner 12-11: no YouGame account linked: Slippi's page only, and a notice */
        notice("YouGame: link your account in the launcher (YouGame account).");
    } else if (pressed & PAD_Z) {
        int to = !page;
        int res = so_wii_switch_provider(to);
        if (res == 0) {
            OSReport("online: Z (buttons %08x): the %s page\n", (unsigned) pressed, to ? "YouGame" : "Slippi");
            s_settle = SETTLE_FRAMES;
            lbAudioAx_80024030(to ? 0 : 1); /* as Melee Unlocked: forward to Slippi, back to YouGame */
            remember(to);
            s_notice = NULL;
            unranked = so_wii_unranked_provider();
            paint(to, unranked);
            if (rebuild(to, opt < OPTS ? TURN_TO[page][opt] : OPT_UNRANKED) < 0) {
                so_wii_switch_provider(page); /* (no screen to turn: the page stays) */
                paint(page, so_wii_unranked_provider());
            }
            return;
        }
        if (res < 0) {
            notice(so_provider_refusal((SoSwitchResult) res));
        }
    } else if (opt < OPTS && PAGE_SHOW[page][opt] == SHOW_UNRANKED &&
               ((repeated & SLIDER_LEFT) || (pressed & PAD_L)) != ((repeated & SLIDER_RIGHT) || (pressed & PAD_R)))
    {
        /* YouGame | Both | Slippi, round from either end (Melee Unlocked's
         * pages_unranked_step) */
        static const int ORDER[3] = { 1, 2, 0 };
        int at = unranked == 1 ? 0 : unranked == 2 ? 1 : 2;
        int right = (repeated & SLIDER_RIGHT) || (pressed & PAD_R);
        int to = ORDER[(at + (right ? 1 : 2)) % 3];
        int res;
        if (to != 0 && !so_wii_yougame_linked()) {
            to = 0; /* (no YouGame account: Slippi Unranked only) */
        }
        res = so_wii_set_unranked(to);
        if (res == 0) {
            OSReport("online: Unranked slider (buttons %08x, repeated %08x)\n", (unsigned) pressed,
                     (unsigned) repeated);
            lbAudioAx_80024030(2);
            unranked = to;
            paint(page, unranked);
            redescribe(); /* (Both's line comes or goes) */
        } else if (res < 0) {
            notice(so_provider_refusal((SoSwitchResult) res));
        }
    } else if (opt < OPTS && page == 1 && PAGE_SHOW[page][opt] == SHOW_RANKED &&
               ((repeated & (SLIDER_LEFT | SLIDER_RIGHT)) || (pressed & (PAD_L | PAD_R))))
    {
        /* Ranked | Ranked Doubles: either way flips it (Melee Unlocked's
         * pages_doubles_step) */
        s_ranked_doubles = !s_ranked_doubles;
        OSReport("online: Ranked slider: %s\n", s_ranked_doubles ? "Ranked Doubles" : "Ranked");
        lbAudioAx_80024030(2);
        redescribe();
    } else if ((pressed & (PAD_A | PAD_START)) != 0 && opt < OPTS) {
        if (row_locked(page, opt)) {
            MAIN_MENU_COOLDOWN = 2; /* the screen's own code is not to see the button */
            lbAudioAx_80024030(0);
            notice(row_notice(page, opt));
        } else {
            /* Doubles, or Ranked's slider on Ranked Doubles: the Unranked select searches YouGame Doubles
             * (Melee Unlocked's Doubles row; its Ranked Doubles searches the same casual 2v2, as its
             * Doubles home is never ranked) */
            int doubles = page == 1 && (PAGE_SHOW[page][opt] == SHOW_DOUBLES ||
                                        (PAGE_SHOW[page][opt] == SHOW_RANKED && s_ranked_doubles));
            so_wii_set_doubles(doubles);
            if (doubles) {
                MAIN_MENU_HOVERED = OPT_UNRANKED;
                OSReport("online: %s: the Unranked select searches YouGame Doubles\n",
                         PAGE_SHOW[page][opt] == SHOW_RANKED ? "Ranked Doubles" : "Doubles");
            } else if (PAGE_DOES[page][opt] != opt) {
                MAIN_MENU_HOVERED = PAGE_DOES[page][opt]; /* Friends: its option's press */
            }
        }
    }
    paint(page, unranked);
    labels_frame(s_menu, page, unranked);
    arrows_show(s_menu, s_settle == 0);
    if (s_menu != NULL && MENU_DESCRIPTION(s_menu) != NULL && MENU_DESCRIPTION(s_menu) != s_described) {
        redescribe(); /* (a description made without the redirect) */
    }
}

#endif
