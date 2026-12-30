/* The launcher: what runs between the port's start and the game's. It reads
 * the player's settings (launcher_settings.c), shows the launcher's screen
 * (launcher/ui.c) unless told to skip it, makes sure what Slippi Online
 * needs is there (its folder, the account, its files), and starts Slippi
 * (wii/src/slippi/so_wii.c). */

#include "launcher/yougame.h"
#include "launcher.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <gccore.h>

#include <wl/base/base.h>
#include <wl/platform/platform.h>

#include "launcher/mods.h"
#include "melee_wii.h"
#include "slippi/so_wii.h"

static int exists(const char* path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/* The Diagnostics setting's folder (slippi/so_gamelog.c writes a record of
 * each online game there, about 1 MB a game): made if need be, and only its
 * newest DIAG_KEPT records kept (their names are their dates, so the oldest
 * is the first by name). */
#define DIAG_KEPT 40

static void diagnostics_folder(void)
{
    char diag[48];
    snprintf(diag, sizeof(diag), "%s/logs", LAUNCHER_DIR);
    mkdir(diag, 0777);
    snprintf(diag, sizeof(diag), "%s/logs/diag", LAUNCHER_DIR);
    mkdir(diag, 0777);
    for (int pass = 0; pass < 200; pass++) {
        char oldest[64] = "", path[128];
        int count = 0;
        struct dirent* e;
        DIR* dir = opendir(diag);
        if (dir == NULL) {
            return;
        }
        while ((e = readdir(dir)) != NULL) {
            size_t len = strlen(e->d_name);
            if (strncmp(e->d_name, "game-", 5) != 0 || len < 9 || len >= sizeof(oldest) ||
                strcmp(e->d_name + len - 4, ".bin") != 0)
            {
                continue;
            }
            count++;
            if (oldest[0] == '\0' || strcmp(e->d_name, oldest) < 0) {
                snprintf(oldest, sizeof(oldest), "%s", e->d_name);
            }
        }
        closedir(dir);
        if (count < DIAG_KEPT) {
            return;
        }
        snprintf(path, sizeof(path), "%s/%s", diag, oldest);
        if (remove(path) != 0) {
            return;
        }
    }
}

/* Slippi's folder, made if need be. Returns 0, or < 0 when the account
 * (user.json, Slippi Launcher's, copied as is) is not in it. */
int launcher_slippi_folder(void)
{
    char user[128];
    mkdir(LAUNCHER_DIR, 0777);
    mkdir(LAUNCHER_SLIPPI, 0777);
    snprintf(user, sizeof(user), "%s/files", LAUNCHER_SLIPPI);
    mkdir(user, 0777);
    snprintf(user, sizeof(user), "%s/replays", LAUNCHER_SLIPPI);
    mkdir(user, 0777);
    snprintf(user, sizeof(user), "%s/user.json", LAUNCHER_SLIPPI);
    return exists(user) ? 0 : -1;
}

/* The player's cheats (offline): a Gecko .gct, run as a code handler would
 * (wii/src/gecko.c) */
static void load_cheats(void)
{
    char own[48];
    const char* PATHS[] = {
        own, "sd:/codes/GALE01.gct", "usb:/codes/GALE01.gct",
    };
    snprintf(own, sizeof(own), "%s/codes/GALE01.gct", LAUNCHER_DIR);
    for (size_t i = 0; i < sizeof(PATHS) / sizeof(PATHS[0]); i++) {
        FILE* f = fopen(PATHS[i], "rb");
        long size;
        u8* gct;
        if (f == NULL) {
            continue;
        }
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        gct = size > 0 && size < 512 * 1024 ? malloc((size_t) size) : NULL;
        if (gct != NULL && fread(gct, 1, (size_t) size, f) == (size_t) size) {
            WL_LOG_I("launcher", "cheats: %s", PATHS[i]);
            if (melee_wii_gecko_cheats(gct, (u32) size) < 0) {
                WL_LOG_E("launcher", "cheats: could not apply %s", PATHS[i]);
            }
        }
        free(gct);
        fclose(f);
        return;
    }
    WL_LOG_I("launcher", "cheats: no codes/GALE01.gct");
}

/* 20XX's menu, music and stage looks in Slippi Online (mod_values.c), from
 * the player's own 20XX image: the one last played, or the first there is.
 * Slippi Online only: Melee itself is started as the disc has it, and a mod
 * is its own game. `progress`: the launcher's screen, while it checks the
 * image's stage files (the first time). Once: the screen calls it as it
 * leaves, and melee_wii_launch when the screen was skipped. */
void launcher_mod_start(const LauncherSettings* s, void (*progress)(const char* name, int done, int total))
{
    int melee_wii_mod_start(const char* image);
    void melee_wii_stages_progress(void (*fn)(const char* name, int done, int total));
    static int started;
    ModDisc mods[4];
    int n, pick = -1, res;
    if (started || !s->xx_menu || s->mode != LAUNCH_ONLINE) {
        return;
    }
    started = 1;
    n = mods_scan(mods, 4);
    for (int i = 0; i < n; i++) {
        if (mods[i].is_20xx && (pick < 0 || strcmp(mods[i].path, s->mod_path) == 0)) {
            pick = i;
        }
    }
    if (pick < 0) {
        WL_LOG_I("launcher", "20XX menu: on, but there is no 20XX image");
        return;
    }
    melee_wii_stages_progress(progress);
    res = melee_wii_mod_start(mods[pick].path);
    melee_wii_stages_progress(NULL);
    if (res < 0) {
        WL_LOG_E("launcher", "20XX menu: %s can't be used (%d)", mods[pick].path, res);
    }
}

/* launcher/ui.c: the screen; returns with the settings to start with */
int launcher_ui(LauncherSettings* settings);
void launcher_art_free(void); /* launcher/ui.c: its pictures, before the game */

void melee_wii_launch(void)
{
    LauncherSettings s;
    SoWiiSettings so;
    int res;

    LauncherSettings before;
    /* A USB drive, for a mod's image or cheats on it: the disc's
     * own lookup (dvd.c) mounts it only when the SD card has no image */
    wl_platform_fs_mount(WL_DEVICE_USB);
    {
        void melee_wii_gca_start(void); /* gcadapter.c: GameCube controllers on a Wii U's adapter, from here on */
        melee_wii_gca_start();
    }
    launcher_settings_load(&s, LAUNCHER_SETTINGS);
    before = s;
    {
        void melee_wii_disc_prefer_usb(int on);
        melee_wii_disc_prefer_usb(s.game_from);
    }
    /* written only when changed: the fewer writes to the card the better */
    {
        void melee_wii_game_check_all(int on);
        int ui = launcher_ui(&s);
        melee_wii_game_check_all(0);
        launcher_art_free();
        if (ui == 0 && memcmp(&before, &s, sizeof(s)) != 0) {
            launcher_settings_save(&s, LAUNCHER_SETTINGS);
        }
        if (s.game_from != before.game_from && s.mode != LAUNCH_MOD) {
            /* "Game from" changed: the game's image from there */
            void melee_wii_disc_prefer_usb(int on);
            int melee_wii_disc_reopen(void);
            melee_wii_disc_prefer_usb(s.game_from);
            if (melee_wii_disc_reopen() < 0) {
                melee_wii_fatal("No copy of the game was found on the %s or the other.",
                                s.game_from ? "USB drive" : "SD card");
            }
        }
    }

    {
        /* (pad.c: the buttons, in every mode) */
        extern int melee_wii_remap[REMAP_BUTTONS], melee_wii_remap_port;
        memcpy(melee_wii_remap, s.remap, sizeof(melee_wii_remap));
        melee_wii_remap_port = s.remap_port;
    }

    if (s.mode == LAUNCH_MOD) {
        /* a modded Melee on its own image (20XX), apart from Slippi */
        ModDisc mods[4];
        char error[200];
        int n = mods_scan(mods, 4), i;
        for (i = 0; i < n && strcmp(mods[i].path, s.mod_path) != 0; i++) {
        }
        if (i == n) {
            melee_wii_fatal("%s is gone: pick the game again in the launcher.", s.mod_path);
        }
        if (mods_start(&mods[i], error, sizeof(error)) < 0) {
            melee_wii_fatal("%s", error);
        }
        WL_LOG_I("launcher", "starting %s (%s)", mods[i].title, mods[i].path);
        {
            /* (card.c: a mod's save, in its own folder, made without the
             * game asking) */
            void melee_wii_card_quiet_create(int on);
            melee_wii_card_quiet_create(1);
        }
        {
            /* (pad.c: 20XX's own widescreen for the Screen setting) */
            extern int melee_wii_mod_wide, melee_wii_picture_wide;
            melee_wii_mod_wide = s.screen == SO_WII_SCREEN_WIDE ||
                                 (s.screen == LAUNCH_SCREEN_AUTO && CONF_GetAspectRatio() == CONF_ASPECT_16_9);
            melee_wii_picture_wide = melee_wii_mod_wide || s.screen == SO_WII_SCREEN_WIDE_SHUTTERS;
        }
        if (s.cheats) {
            load_cheats();
        }
        return;
    }

    memset(&so, 0, sizeof(so));
    so.online = s.mode == LAUNCH_ONLINE;
    so.provider = so.online ? s.provider : 0;
    snprintf(so.root, sizeof(so.root), "%s", LAUNCHER_SLIPPI);
    so.controller_fix = s.controller_fix;
    so.lag = s.lag_reduction;
    so.fast_poll = s.fast_poll;
    so.early_inputs = s.early_inputs;
    so.net_overlay = s.net_overlay;
    so.dev_tag = s.dev_tag;
    so.taunt_emoji = s.taunt_emoji;
    so.css_code = s.css_code;
    so.pal = s.pal;
    so.mods = s.mods;
    so.stages = s.stages;
    so.gameplay = s.gameplay;
    /* Melee is the game as the disc has it until a setting says otherwise,
     * but for the picture: on a Wii set to 16:9, Auto gives it Slippi's
     * widescreen code, the one code it gets by itself. Slippi's recording
     * (its core codes: replays and console mirroring, the start at the VS
     * character select, everything unlocked) is in Melee only with "Record
     * Melee's games" */
    so.screen = s.screen != LAUNCH_SCREEN_AUTO           ? s.screen
                : CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? SO_WII_SCREEN_WIDE
                                                            : SO_WII_SCREEN_OFF;
    {
        extern int melee_wii_picture_wide;
        melee_wii_picture_wide = so.screen != SO_WII_SCREEN_OFF;
        WL_LOG_I("launcher", "screen: %s (setting %d, Wii Settings %s)",
                 so.screen == SO_WII_SCREEN_WIDE ? "widescreen" : so.screen == SO_WII_SCREEN_OFF ? "original 73:60" : "16:9, 4:3 inside",
                 s.screen, CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? "16:9" : "4:3");
    }
    so.safety = s.safety;
    so.replays = s.replays && (so.online || s.offline_record);
    so.console = s.console && (so.online || s.offline_record);
    if (so.online || so.replays || so.console) {
        /* Slippi's codes unlock everything: a save of their own, apart from
         * Melee's, and made without the game asking (card.c) */
        void melee_wii_card_dir(const char* dir);
        void melee_wii_card_quiet_create(int on);
        static char card[40];
        snprintf(card, sizeof(card), "%s/cardslippi", LAUNCHER_DIR);
        melee_wii_card_dir(card);
        melee_wii_card_quiet_create(1);
    }
    so.diagnostics = s.diagnostics;
    if (so.online && so.diagnostics) {
        diagnostics_folder();
    }
    if (CONF_GetNickName((u8*) so.nickname) <= 0 || so.nickname[0] == '\0') {
        snprintf(so.nickname, sizeof(so.nickname), "Wii");
    }
    {
        /* owner 12-11: no YouGame account linked: Online Play opens on Slippi's page (Z says to link
         * one in the launcher), when Slippi is set up */
        char name[48];
        if (so.online && so.provider == 1 && yg_account(name, sizeof(name)) <= 0 && launcher_slippi_folder() >= 0) {
            so.provider = 0;
        }
        /* a tester 12-11: signed in to YouGame, Online Play opens on YouGame's
         * page, where Ranked is (Slippi's page has no Ranked on the Wii; Z still switches) */
        else if (so.online && yg_account(name, sizeof(name)) > 0) {
            so.provider = 1;
        }
    }
    if (so.online && so.provider == 0 && launcher_slippi_folder() < 0) {
        /* (user.json gone since Slippi was last used: Online Play opens on
         * YouGame, which signs in by itself; Z says what Slippi needs) */
        so.provider = 1;
    }
    WL_LOG_I("launcher", "starting %s", !so.online ? "Melee" : so.provider ? "Online Play (YouGame)" : "Online Play (Slippi)");
    /* (the screen was skipped: before Slippi Online's start, as the screen
     * does it. Its reading takes a few MB of MEM2 for a moment; taken after
     * Slippi's own they left a hole below what stays, and with console
     * mirroring's 2.5 MB no 16 MiB was left in one piece for the game's
     * ARAM) */
    launcher_mod_start(&s, NULL);
    res = so_wii_start(&so);
    if (res < 0) {
        melee_wii_fatal("Slippi Online did not start (%d).", res);
    }
    if (so.online) {
        /* (mod_menu.c: "Extra" on Slippi's Online Play screen, for 20XX's menu) */
        void melee_wii_menu_extra(void);
        melee_wii_menu_extra();
    }
    if (so.online) {
        /* the lockstep with Slippi Dolphin: its rounding (fused.c) */
        void melee_wii_fused_install(void);
        melee_wii_fused_install();
    }
    if (!so.online && s.cheats) {
        load_cheats();
    }
}
