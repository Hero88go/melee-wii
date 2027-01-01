/* The launcher (launcher.c): before the game starts, a screen to choose how
 * (Melee, or Slippi Online) with its settings, the checks Slippi Online needs
 * (the disc, the account, Slippi's files), and Slippi's start. */
#ifndef MELEE_WII_LAUNCHER_H
#define MELEE_WII_LAUNCHER_H

#include <stddef.h>

#include "pad_remap.h"

#ifndef MELEE_WII_VERSION /* (the host tests set their own) */
#define MELEE_WII_VERSION "1.2.89"
#endif
/* Where the launcher looks for newer releases (launcher/update.c): the YouGame build's page, a
 * file shaped as GitHub's latest-release answer (tag_name, assets: name, browser_download_url,
 * digest). Not wize-logic/melee-wii's releases: those have no YouGame. Cloudflare Pages' TLS
 * roots (GTS, ISRG) are in so_tls_ta.c. */
#ifndef MELEE_WII_UPDATE_URL
#define MELEE_WII_UPDATE_URL "https://melee-wii-yougame.pages.dev/releases/unlocked/latest.json"
#endif

enum { LAUNCH_MELEE, LAUNCH_ONLINE, LAUNCH_MOD };

/* LauncherSettings.screen: SO_WII_SCREEN_* (so_wii.h), or Auto: Slippi's
 * widescreen code when Wii Settings say 16:9 (in Melee too: the one code it
 * is given without a setting of the player's asking for it) */
#define LAUNCH_SCREEN_AUTO 3

/* apps/melee-unlocked/settings.ini (on the drive the port started from). The online rumble and input delay are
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
    int provider; /* LAUNCH_ONLINE's matchmaking: 0 Slippi, 1 YouGame (slippi/so_yg.h) */
    int fast_poll;      /* optional 2 ms GC sampling, independent of prediction */
    int early_inputs; /* the opponents' mid-frame inputs in predictions (slippi/so_suggest.c), off */
    int net_overlay;  /* the ping, delay, rollbacks and a ping graph over online games (hud.c), off */
    int game_from;    /* the game's image looked for on a USB drive first (1) or the SD card first (0): dvd.c */
    int auto_update;  /* a newer release found at start is installed by itself (launcher/ui.c), on */
    int dev_tag;      /* the developers' DEV tag in game (hud.c), off */
    int taunt_emoji;  /* an emoji over a fighter that taunts, online (hud.c), on */
    int css_code;     /* the character select's Bailey / Walter code (hud.c), off */
    int channel;      /* (1.2.73) the Wii Menu channel installed or updated at the launcher's start (launcher/channel.c), on */
    int remap[REMAP_BUTTONS]; /* (1.2.86) what each button presses (pad_remap.h), its own by default */
    int remap_port;           /* 0 every controller, 1 to 4 that port's */
} LauncherSettings;

void launcher_mod_start(const LauncherSettings* s, void (*progress)(const char* name, int done, int total));
void launcher_settings_default(LauncherSettings* s);
int launcher_settings_load(LauncherSettings* s, const char* path);
int launcher_settings_save(const LauncherSettings* s, const char* path);

/* apps/melee-unlocked on the drive the port was started from (main.c) */
const char* melee_wii_app_dir(void);
const char* melee_wii_slippi_dir(void);
const char* melee_wii_settings_path(void);
const char* melee_wii_drive_name(void); /* "SD card" or "USB drive" */
#define LAUNCHER_DIR melee_wii_app_dir()
#define LAUNCHER_SETTINGS melee_wii_settings_path()
#define LAUNCHER_SLIPPI melee_wii_slippi_dir()

#endif
