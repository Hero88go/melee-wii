/* The Wii port's start of Slippi (wii/src/main.c, before the game's main):
 * what Slippi Nintendont's kernel and loader do before Melee starts.
 *
 * Online: the client starts (so_client_init: the network, the account,
 * Slippi's files and online codeset), Slippi's EXI device answers on slot B
 * (wii/src/exi.c), and the codes installed at boot are the client's own: Slippi's
 * bootloader, which fetches the online codeset from the device and applies
 * it, the delay setting on the online character select screen (with
 * the launcher's Manual delay only) and the connection's label in place of
 * the rumble switch (online_boot), and no
 * Ranked, Teams or Party (the Online Play screen's options 0, 3 and 4
 * locked: their hook at mn_80229938). The online codeset brings its own gameplay codes (UCF...).
 *
 * Offline: the codes the player chose among Slippi Nintendont's (controller
 * fix, PAL balance, convenience mods, frozen stages, gameplay rules,
 * widescreen), as its loader applies them. */

#include "so_ygws.h"
#include "so_suggest.h"
#include <ogc/cache.h>

#include "so_client.h"
#include "so_exi.h"
#include "so_mu_wire.h"
#include "so_console.h"
#include "so_gamelog.h"
#include "so_rollback.h"
#include "so_config.h"
#include "so_files.h"
#include "so_platform.h"
#include "so_provider.h"
#include "so_util.h"
#include "so_wii.h"
#include "so_https.h"
#include "so_logsend.h"
#include "so_json.h"
#include "../launcher.h"
#include <stdlib.h>
#include "string.h"
#include <stdio.h>

#define BLOB(name)                                                            \
    extern const u8 melee_gecko_##name[];                                     \
    extern const u32 melee_gecko_##name##_size;
BLOB(online_boot)
BLOB(core)
BLOB(crash_output)
BLOB(screen_wide)
BLOB(screen_wide_shutters)
BLOB(ucf_084)
BLOB(lag_pd)
BLOB(lag_pdhalfvb)
BLOB(ucf_084_stealth)
BLOB(pal)
BLOB(mods_stealth)
BLOB(mods_tournament)
BLOB(mods_friendlies)
BLOB(stages_stadium)
BLOB(stages_all)
BLOB(gameplay_lgl)
BLOB(gameplay_wobbling)
BLOB(gameplay_both)
BLOB(safety)

/* wii/src/gecko.c, wii/src/exi.c, so_platform_ogc.c */
int melee_wii_gecko_apply(const u8* gct, u32 len);
void melee_wii_exi_slippi(int present);
void so_platform_set_root(const char* root);
void so_replay_enable(int on);

/* what Slippi Launcher's console connection reports as the console's version */
#define MELEE_WII_SO_VERSION "1.0.0"

/* Offline with Slippi's core codes, the codes applied are also listed where
 * Slippi Nintendont keeps its code list: a GCT in Melee's tournament mode
 * code (unused: its menu entry goes to VS mode instead), which the core
 * codes' pointer at 0x80005600 points to. Slippi's recording sends that list
 * with each game (the replay's "gecko codes" event); without it, it reads
 * whatever is there. */
#define CODELIST_BASE 0x801910E0u
#define CODELIST_END 0x8019AF4Cu
#define TOURNAMENT_TO_VS 0x8022D638u

static u32 s_list_at; /* where the next listed code goes (0: not listing) */

void melee_wii_watch_note(u32 addr, u32 len) __attribute__((weak)); /* diag_watch.c, tests */

static void list_write(const void* data, u32 len)
{
    memcpy((void*) s_list_at, data, len);
    if (melee_wii_watch_note != NULL) {
        melee_wii_watch_note(s_list_at, len);
    }
    DCFlushRange((void*) s_list_at, len);
    ICInvalidateRange((void*) s_list_at, len);
    s_list_at += len;
}

static int apply_listed(const u8* codes, u32 len)
{
    int res = melee_wii_gecko_apply(codes, len);
    if (res >= 0 && s_list_at != 0) {
        if (s_list_at + len + 8 > CODELIST_END) {
            so_log("wii: no room in the code list for %u bytes", (unsigned) len);
        } else {
            list_write(codes, len);
        }
    }
    return res;
}

static void list_start(void)
{
    static const u8 header[8] = { 0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE };
    static const u32 to_vs = 0x38000002; /* li r0, 2 */
    memcpy((void*) TOURNAMENT_TO_VS, &to_vs, 4);
    if (melee_wii_watch_note != NULL) {
        melee_wii_watch_note(TOURNAMENT_TO_VS, 4);
    }
    DCFlushRange((void*) (TOURNAMENT_TO_VS & ~31u), 32);
    ICInvalidateRange((void*) (TOURNAMENT_TO_VS & ~31u), 32);
    s_list_at = CODELIST_BASE;
    list_write(header, sizeof(header));
}

static void list_end(void)
{
    static const u8 footer[8] = { 0xF0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
    if (s_list_at != 0) {
        list_write(footer, sizeof(footer));
        s_list_at = 0;
    }
}

#define APPLY(name) apply_listed(melee_gecko_##name, melee_gecko_##name##_size)

/* wii/src/vi.c: the retrace does PD + half VB's step */
extern int melee_wii_lag_half_vb;

/* Slippi's "PD + half VB" (as Slippi Nintendont's Lag Reduction setting):
 * the game polls the controllers twice a frame (pad.c keeps the rate it
 * asks for), reads them at the first poll and starts its frame at the
 * second, half a frame later, so a frame is shown sooner after its inputs.
 * Two of its codes are not applied here:
 * - its step in the GameCube's retrace handler, which the port replaces
 *   (gecko.c leaves it out): vi.c does that step, as it does 20XX's, which
 *   is the same code;
 * - its hook at the boot's progressive scan question (gm_801A4510), which
 *   puts the game in 480p whatever the cable: the port answers that
 *   question from Wii Settings (vi.c, melee_wii_boot_dtv_status), and 480p
 *   over a composite cable shows nothing. */
static int apply_lag_half_vb(void)
{
    static const u32 progressive_question[] = { 0x801A4570 };
    static u8 gct[8 + 512 + 8] __attribute__((aligned(32)));
    u32 len = melee_gecko_lag_pdhalfvb_size;
    int res;
    if (len + 16 > sizeof(gct)) {
        return -1;
    }
    memset(gct, 0, 8);
    memcpy(gct + 8, melee_gecko_lag_pdhalfvb, len);
    so_put_u32(gct + 8 + len, 0xF0000000);
    so_put_u32(gct + 12 + len, 0);
    len = so_gct_drop(gct, len + 16, progressive_question, 1);
    res = apply_listed(gct + 8, len - 16);
    if (res >= 0) {
        melee_wii_lag_half_vb = 1;
    }
    return res;
}

/* The boot codes for online play, with the character select screen's two
 * rows changed. Slippi's code draws the delay setting (a label, - and +, the
 * number) and, 45 units below it, the rumble switch (a label, On or Off),
 * and takes presses where it drew them, all from one table in its code: the
 * delay row's y (data + 16, data + 20: by the screen's mode), the rumble
 * row's offset from it (data + 116), then their strings. The rows swap
 * places, and:
 * - the rumble row becomes a label saying which connection, with no On or
 *   Off (rumble is the launcher's setting; the device answers the switch's
 *   command with it unchanged: so_exi.c, CMD_SET_RUMBLE);
 * - the delay row, where the rumble switch was, is the delay setting when
 *   the launcher's is Manual (so_client_step_delay), and blank with Auto
 *   (presses there change nothing).
 * Blank strings are spaces: Melee's text wants something to lay out. */
#define BOOT_DELAY_Y_WIDE (-72) /* the table, from the delay's label */
#define BOOT_DELAY_Y (-68)
#define BOOT_RUMBLE_OFFSET 28
#define BOOT_RUMBLE_LABEL 40 /* 8 bytes */
#define BOOT_RUMBLE_ON 48    /* 4 */
#define BOOT_RUMBLE_OFF 52   /* 4 */

static void boot_float(u8* p, float add, int set, float value)
{
    union {
        float f;
        u32 u;
    } v;
    v.u = so_get_u32(p);
    v.f = set ? value : v.f + add;
    so_put_u32(p, v.u);
}

static int apply_online_boot(int wifi, int manual)
{
    /* the delay row's strings, one after the other: the label (16 bytes),
     * "-" and "+" (Shift-JIS, 4 bytes each) and the number's format (4) */
    static const u8 strings[28] = { 'D', 'e', 'l', 'a', 'y', ' ', 'F', 'r', 'a', 'm', 'e', 's', 0, 0,
                                    0, 0, 0x81, 0x7C, 0, 0, 0x81, 0x7B, 0, 0, '%', 'd', 0, 0 };
    static const u8 rumble[16] = { 'R', 'u', 'm', 'b', 'l', 'e', 0, 0, 'O', 'n', 0, 0, 'O', 'f', 'f', 0 };
    static u8 codes[8 * 1024] __attribute__((aligned(32)));
    u32 len = melee_gecko_online_boot_size, i;
    if (len > sizeof(codes)) {
        return APPLY(online_boot);
    }
    memcpy(codes, melee_gecko_online_boot, len);
    for (i = 76; i + BOOT_RUMBLE_OFF + 4 <= len; i += 4) {
        if (memcmp(codes + i, strings, sizeof(strings)) == 0 &&
            memcmp(codes + i + BOOT_RUMBLE_LABEL, rumble, sizeof(rumble)) == 0 &&
            so_get_u32(codes + i + BOOT_RUMBLE_OFFSET) == 0x42340000) { /* 45.0 */
            u8* s = codes + i;
            boot_float(s + BOOT_DELAY_Y_WIDE, 45.0f, 0, 0);
            boot_float(s + BOOT_DELAY_Y, 45.0f, 0, 0);
            boot_float(s + BOOT_RUMBLE_OFFSET, 0, 1, -45.0f);
            if (!manual) {
                memset(s, 0, sizeof(strings));
                s[0] = s[16] = s[20] = s[24] = ' ';
            }
            memset(s + BOOT_RUMBLE_LABEL, 0, sizeof(rumble));
            memcpy(s + BOOT_RUMBLE_LABEL, wifi ? "WiFi" : "LAN", wifi ? 4 : 3);
            s[BOOT_RUMBLE_ON] = s[BOOT_RUMBLE_OFF] = ' ';
            break;
        }
    }
    if (i + BOOT_RUMBLE_OFF + 4 > len) {
        so_log("wii: the character select screen's rows not found: shown as they are");
    }
    return melee_wii_gecko_apply(codes, len);
}

static u32 UpdateWatchThread(void* unused); /* (below: a newer release, said on Online Play) */
static SoWiiSettings s_copy;
static int s_yg_linked; /* a YouGame account is linked (so_wii_start) */
static int s_local_badge; /* this Wii's account wears the DEV tag: 1 the developer's, 2 Seimi's */

/* The accounts on this Wii (Slippi's user.json, YouGame's saved sign-in),
 * as Melee Unlocked's h_player_badge names them by their codes */
static int local_badge(void)
{
    static char text[1024];
    SoUser user;
    char code[24], name[48];
    int n = so_read_file(SO_USER_PATH, text, sizeof(text) - 1), badge = 0;
    if (n > 0) {
        text[n] = '\0';
        if (so_user_parse(&user, text, (u32)n) == 0)
            badge = so_mu_badge(user.connect_code);
        memset(&user, 0, sizeof(user));
    }
    memset(text, 0, sizeof(text));
    if (!badge && so_ygws_saved_code(code, sizeof(code)))
        badge = so_mu_badge(code);
    /* a sign-in saved before its code was (1.2.9 and older): the account's name */
    if (!badge && so_ygws_saved_account(name, sizeof(name)) > 0) {
        int i;
        for (i = 0; name[i]; i++)
            name[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
        badge = strcmp(name, "<dev-c>") == 0 ? 4 : strcmp(name, "<dev-a>") == 0 ? 1 : strcmp(name, "<dev-b>") == 0 || strcmp(name, "<dev-b-alt>") == 0 ? 2 : 0;
    }
    return badge;
}

/* src/melee/if/ifnametag.c: the DEV tag over a port. Online, by the connect
 * code matchmaking named for that port; offline (every other mode), the
 * Wii's own account on its first human player. */
/* wii/src/hud.c: Settings' "Network overlay" in this online session */
int so_wii_net_overlay(void)
{
    const SoWiiSettings* settings = so_wii_settings();
    return settings != NULL && settings->online && settings->net_overlay;
}

/* Tests only (Melee Unlocked's MELEE_TEST_DEV_TAG): /slippi/test_dev_tag.txt
 * "<port 0-3>:<look 1|2>" shows that tag on that port */
static int s_test_slot = -1, s_test_look;

int so_wii_player_badge(int slot, int first_human)
{
    int online = so_exi_player_badge(slot);
    if (s_test_slot >= 0)
        return slot == s_test_slot ? s_test_look : 0;
    if (online == -2)
        return s_local_badge;
    if (online >= 0)
        return online;
    return first_human ? s_local_badge : 0;
}
static const SoWiiSettings* s_settings;

const SoWiiSettings* so_wii_settings(void)
{
    return s_settings;
}

/* wii/src/pad.c: Early inputs in this online session (the controller is then
 * read at each of the game's polls) */
int so_wii_early_inputs(void)
{
    return s_settings != NULL && s_settings->online && s_settings->early_inputs;
}

/* Half VB counts polls to schedule the frame. Preserve its original phase. */
int so_wii_fast_poll(void)
{
    return s_settings && s_settings->fast_poll &&
           (s_settings->online || s_settings->lag != SO_WII_LAG_PD_HALF_VB);
}

int so_wii_rumble(void)
{
    const SoConfig* config;
    if (s_settings == NULL || !s_settings->online) {
        return -1;
    }
    config = so_client_config();
    return config != NULL ? config->rumble != 0 : 1;
}

int so_wii_start(const SoWiiSettings* settings)
{
    s_copy = *settings; /* (the launcher's are gone once it returns) */
    s_settings = settings = &s_copy;
    so_suggest_configure(settings->online && settings->early_inputs); /* before any connection: the build message says so */
    {
        /* a YouGame account linked in the launcher (read once, here: files are read from this thread) */
        char name[48];
        s_yg_linked = settings->online && so_ygws_saved_account(name, sizeof(name)) > 0;
    }
    if (settings->root[0] != '\0') {
        so_platform_set_root(settings->root);
    }
    if (settings->online) {
        so_ygws_preload_session(); /* (here, not on the YouGame session's thread) */
    }
    {
        /* wii/src/hud.c and main.c: each part only when its switch is on */
        void melee_wii_hud_enable(int mask) __attribute__((weak));
        void melee_wii_dev_tag_patch(void) __attribute__((weak));
        /* Player tags (DEV tag) stay off on the Wii: with them on, real Wiis crashed at every game
         * start (a tester and Seimy 12-11; a player 12-13, DSI in lbHeap_80015F3C on each YouGame
         * start, none with them off). Dolphin never showed it. Back once it is fixed on hardware. */
        /* 1.2.51: the cause found (Slippi's bootloader calling TRK_flush_cache in the island,
         * main.c); back on only for a hardware test until a real Wii confirms it */
        char tag_test[4];
        const int dev_tag = settings->dev_tag && so_read_file("/slippi/player_tags_test.txt", tag_test, 1) >= 0;
        if (settings->dev_tag && !dev_tag)
            so_log("wii: Player tags are switched off on the Wii for now (a crash at game start)");
        if (dev_tag)
            so_log("wii: Player tags on for a test (/slippi/player_tags_test.txt)");
        int mask = (dev_tag ? 1 : 0) | (settings->css_code ? 2 : 0) |
                   (settings->online && settings->net_overlay ? 4 : 0) |
                   (settings->online && settings->taunt_emoji ? 8 : 0);
        if (melee_wii_hud_enable != NULL)
            melee_wii_hud_enable(mask);
        if (dev_tag && melee_wii_dev_tag_patch != NULL)
            melee_wii_dev_tag_patch();
        so_log("wii: DEV tag %s, character select code %s, network overlay %s", dev_tag ? "on" : "off",
               settings->css_code ? "on" : "off", mask & 4 ? "on" : "off");
    }
    s_local_badge = local_badge();
    {
        char t[8];
        int n = so_read_file("/slippi/test_dev_tag.txt", t, sizeof(t) - 1);
        if (n >= 3 && t[0] >= '0' && t[0] <= '3' && t[1] == ':') {
            s_test_slot = t[0] - '0';
            s_test_look = t[2] == '4' ? 4 : t[2] == '2' ? 2 : 1;
            so_log("wii: test: the DEV tag (look %d) on port %d", s_test_look, s_test_slot + 1);
        }
    }
    if (s_local_badge)
        so_log("wii: this Wii's account wears the DEV tag (look %d)", s_local_badge);
    so_replay_enable(settings->replays);
    so_gamelog_enable(settings->online && settings->diagnostics);
    so_rollback_set(settings->online); /* online play is rollback only */
    if (settings->console && so_console_start(settings->nickname, MELEE_WII_SO_VERSION) < 0) {
        so_log("wii: console mirroring did not start");
    }
    if (settings->online) {
        int res;
        {
            /* YouGame names this copy by its program: <root>/../boot.dol */
            char dol[96];
            const char* cut = strrchr(settings->root, '/');
            int n = cut ? (int)(cut - settings->root) : 0;
            if (n > (int)sizeof(dol) - 10)
                n = 0;
            memcpy(dol, settings->root, (size_t)n);
            strlcpy(dol + n, "/boot.dol", sizeof(dol) - (size_t)n);
            so_client_set_provider(settings->provider, dol);
        }
        res = so_client_init();
        if (res >= 0 && so_thread_start(UpdateWatchThread, NULL, NULL, 64 * 1024, 1) < 0)
            so_log("wii: the update watch did not start");
        if (res < 0) {
            so_log("wii: the online client did not start (%d)", res);
            return res;
        }
        /* Slippi's widescreen code with its online codeset, as Slippi
         * Nintendont's kernel adds it (AddOnlineScreenCode) */
        if (settings->screen == SO_WII_SCREEN_WIDE) {
            so_files_gct_add(melee_gecko_screen_wide, melee_gecko_screen_wide_size);
        } else if (settings->screen == SO_WII_SCREEN_WIDE_SHUTTERS) {
            so_files_gct_add(melee_gecko_screen_wide_shutters,
                             melee_gecko_screen_wide_shutters_size);
        }
        melee_wii_exi_slippi(1);
        if (apply_online_boot(so_client_config()->wifi, so_client_config()->delay_override != 0) < 0) {
            return -10;
        }
        /* Tests: codes of one's own (an autoplay codeset, which plays
         * port 1 through the online menus and games), when the file is there */
        {
            static u8 extra[16 * 1024] __attribute__((aligned(32)));
            int n = so_read_file("/slippi/autoplay.gct", extra, sizeof(extra));
            if (n > 0) {
                so_log("wii: applying autoplay.gct (%d bytes)", n);
                melee_wii_gecko_apply(extra, (u32) n);
            }
        }
        return 0;
    }

    /* Offline: Slippi's core codes (its recording, to the device in slot B,
     * as Slippi Nintendont applies them to Melee offline) when replays or
     * console mirroring want the games, then the chosen codes */
    if (settings->replays || settings->console) {
        melee_wii_exi_slippi(1);
        list_start();
        if (APPLY(core) < 0 || APPLY(crash_output) < 0) {
            return -11;
        }
    }
    if (settings->lag == SO_WII_LAG_PD) {
        APPLY(lag_pd);
    } else if (settings->lag == SO_WII_LAG_PD_HALF_VB) {
        apply_lag_half_vb();
    }
    if (settings->controller_fix == SO_WII_UCF) {
        APPLY(ucf_084);
    } else if (settings->controller_fix == SO_WII_UCF_STEALTH) {
        APPLY(ucf_084_stealth);
    }
    if (settings->pal) {
        APPLY(pal);
    }
    switch (settings->mods) {
    case SO_WII_MODS_STEALTH:
        APPLY(mods_stealth);
        break;
    case SO_WII_MODS_TOURNAMENT:
        APPLY(mods_tournament);
        break;
    case SO_WII_MODS_FRIENDLIES:
        APPLY(mods_friendlies);
        break;
    }
    if (settings->stages == SO_WII_STAGES_STADIUM) {
        APPLY(stages_stadium);
    } else if (settings->stages == SO_WII_STAGES_ALL) {
        APPLY(stages_all);
    }
    switch (settings->gameplay) {
    case SO_WII_GAMEPLAY_LGL:
        APPLY(gameplay_lgl);
        break;
    case SO_WII_GAMEPLAY_WOBBLING:
        APPLY(gameplay_wobbling);
        break;
    case SO_WII_GAMEPLAY_BOTH:
        APPLY(gameplay_both);
        break;
    }
    if (settings->screen == SO_WII_SCREEN_WIDE) {
        APPLY(screen_wide);
    } else if (settings->screen == SO_WII_SCREEN_WIDE_SHUTTERS) {
        APPLY(screen_wide_shutters);
    }
    if (settings->safety) {
        APPLY(safety);
    }
    list_end();
    return 0;
}

/* ---- Slippi / YouGame from the Online Play screen (online_switch.c) ----- */

int so_wii_provider(void)
{
    if (s_settings == NULL || !s_settings->online || so_client_state() == SO_CLIENT_OFF)
        return -1;
    return so_client_provider();
}

int so_wii_yougame_linked(void)
{
    return s_yg_linked;
}

int so_wii_switch_provider(int provider)
{
    if (s_settings == NULL || !s_settings->online)
        return SO_SWITCH_OFF;
    return so_client_switch_provider(provider);
}

/* A newer release, found while playing (owner 12-11: "pop up when they are playing and tell them it's
 * available"): Online Play's description line says so. Checked by a thread of the lowest priority,
 * a minute after the start and then every 10 minutes, never during a match. */
static char s_update[24];

/* The online client idle (no search, no connection, no match) for `secs` in a row, waited for up to
 * `max_secs`: 1 when it was. Background network work (a TLS connection, seconds on a Wii's Wi-Fi) runs
 * only then, never beside a search or a match's start (a tester 12-11: matches froze at "Ready") */
static int idle_for(u32 secs, u32 max_secs)
{
    u32 quiet = 0;
    for (u32 t = 0; t < max_secs; t++) {
        SoClientState st = so_client_state();
        int idle = st == SO_CLIENT_IDLE || st == SO_CLIENT_OFF || st == SO_CLIENT_ERROR;
        quiet = idle ? quiet + 1 : 0;
        if (quiet >= secs)
            return 1;
        so_sleep_us(1000000u);
    }
    return 0;
}

static u32 UpdateWatchThread(void* unused)
{
    (void) unused;
    /* each online session's start, sent (owner 12-11: logs more reliably; a run that dies later still
     * shows), when the client is idle; a session that searches at once has its game-over log instead */
    so_sleep_us(15u * 1000000u);
    if (idle_for(3, 45))
        so_logsend_trigger("online session start");
    for (;;) {
        /* (off since 1.2.30: a tester 12-11, his Wii froze in the menus right after this check's TLS
         * connection; the launcher's start installs updates by itself) */
        if (0 && !s_update[0] && idle_for(30, 600)) {
            u8* body = NULL;
            u32 len = 0;
            char error[96], tag[24];
            if (so_https_get(MELEE_WII_UPDATE_URL, "application/json", "melee-wii/" MELEE_WII_VERSION, 64u * 1024,
                             &body, &len, NULL, NULL, error, sizeof(error)) == 0 && body != NULL) {
                SoJson doc;
                if (so_json_parse(&doc, (const char*) body, len) == 0 && so_json_type(&doc) == SO_JSON_OBJECT) {
                    so_json_get_string(&doc, "tag_name", tag, sizeof(tag), "");
                    {
                        const char* v = tag[0] == 'v' ? tag + 1 : tag;
                        if (v[0] && so_version_newer(v, MELEE_WII_VERSION)) {
                            strlcpy(s_update, v, sizeof(s_update));
                            so_log("update: %s is out (this is " MELEE_WII_VERSION "): Online Play says so", s_update);
                        }
                    }
                }
            }
            free(body);
        }
        so_sleep_us(600u * 1000000u);
    }
    return 0;
}

void so_wii_provider_hint(int refused, char* out, int size)
{
    if (refused >= 0 && s_update[0]) {
        snprintf(out, (size_t) size, "Update %s is out: restart Melee to get it", s_update);
        return;
    }
    if (refused < 0) {
        snprintf(out, (size_t) size, "%s", so_provider_refusal((SoSwitchResult) refused));
        return;
    }
    so_provider_hint(so_client_provider(), so_client_have_account(), out, size);
}

int so_wii_unranked_provider(void)
{
    if (s_settings == NULL || !s_settings->online || so_client_state() == SO_CLIENT_OFF)
        return -1;
    return so_client_unranked_provider();
}

int so_wii_set_doubles(int on)
{
    return so_client_set_doubles(on);
}

int so_wii_set_unranked(int provider)
{
    if (s_settings == NULL || !s_settings->online)
        return SO_SWITCH_OFF;
    return so_client_set_unranked(provider);
}
