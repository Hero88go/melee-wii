/* The launcher (launcher.c): before the game starts, a screen to choose how
 * (Melee, or Slippi Online) with its settings, the checks Slippi Online needs
 * (the disc, the account, Slippi's files), and Slippi's start. */
#ifndef MELEE_WII_LAUNCHER_H
#define MELEE_WII_LAUNCHER_H

#include <stddef.h>

#ifndef MELEE_WII_VERSION /* (the host tests set their own) */
#define MELEE_WII_VERSION "1.2.0"
#endif
/* Where the launcher looks for newer releases (launcher/update.c) */
#define MELEE_WII_UPDATE_REPO "wize-logic/melee-wii"

enum { LAUNCH_MELEE, LAUNCH_ONLINE, LAUNCH_MOD };

/* LauncherSettings.screen: SO_WII_SCREEN_* (so_wii.h), or Auto: Slippi's
 * widescreen code when Wii Settings say 16:9 (in Melee too: the one code it
 * is given without a setting of the player's asking for it) */
#define LAUNCH_SCREEN_AUTO 3

/* apps/melee/settings.ini (on the drive the port started from). The online rumble and input delay are
 * Slippi's own files (rumble.txt, config.ini in its folder); the character
 * select screen writes delay.txt, the Manual delay's number. */
typedef struct LauncherSettings {
    int mode;           /* LAUNCH_* */
    int skip;           /* start the last mode at once (hold B for the menu: ui.c) */
    int controller_fix; /* SO_WII_FIX_* (so_wii.h): the rest, offline */
    int lag_reduction;  /* SO_WII_LAG_* */
    int pal;
    int mods;
    int stages;
    int gameplay;
    int screen;
    int safety;
    int cheats;  /* the player's Gecko codes (codes/GALE01.gct), offline */
    int replays; /* a .slp of each game (Slippi's recording) */
    int console; /* Slippi Launcher's console mirroring (TCP 51441) */
    int offline_record; /* the two above for Melee's games too: Slippi's core codes in Melee */
    int xx_menu; /* 20XX's menu in Slippi Online, from a 20XX image (mod_values.c) */
    int diagnostics; /* a record of each online game's timing in logs/diag (slippi/so_gamelog.c) */
    char mod_path[160]; /* LAUNCH_MOD: the modded image (20XX), launcher/mods.c */
} LauncherSettings;

void launcher_mod_start(const LauncherSettings* s, void (*progress)(const char* name, int done, int total));
void launcher_settings_default(LauncherSettings* s);
int launcher_settings_load(LauncherSettings* s, const char* path);
int launcher_settings_save(const LauncherSettings* s, const char* path);

/* apps/melee on the drive the port was started from (main.c) */
const char* melee_wii_app_dir(void);
const char* melee_wii_slippi_dir(void);
const char* melee_wii_settings_path(void);
const char* melee_wii_drive_name(void); /* "SD card" or "USB drive" */
#define LAUNCHER_DIR melee_wii_app_dir()
#define LAUNCHER_SETTINGS melee_wii_settings_path()
#define LAUNCHER_SLIPPI melee_wii_slippi_dir()

#endif
