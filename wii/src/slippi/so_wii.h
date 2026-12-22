/* The Wii port's start of Slippi (so_wii.c): the settings the launcher
 * (wii/src/launcher.c) hands over. Plain ints, so both libogc's and the
 * SDK's sides can include it. */
#ifndef SO_WII_H
#define SO_WII_H

enum { SO_WII_FIX_OFF, SO_WII_UCF, SO_WII_UCF_STEALTH };
enum { SO_WII_MODS_OFF, SO_WII_MODS_STEALTH, SO_WII_MODS_TOURNAMENT, SO_WII_MODS_FRIENDLIES };
enum { SO_WII_STAGES_OFF, SO_WII_STAGES_STADIUM, SO_WII_STAGES_ALL };
enum { SO_WII_GAMEPLAY_OFF, SO_WII_GAMEPLAY_LGL, SO_WII_GAMEPLAY_WOBBLING, SO_WII_GAMEPLAY_BOTH };
enum { SO_WII_SCREEN_OFF, SO_WII_SCREEN_WIDE, SO_WII_SCREEN_WIDE_SHUTTERS };
enum { SO_WII_LAG_OFF, SO_WII_LAG_PD, SO_WII_LAG_PD_HALF_VB };

typedef struct SoWiiSettings {
    int online;         /* Slippi Online (else Melee, with the codes below) */
    char root[96];      /* Slippi's folder ("sd:/apps/melee-unlocked/slippi") */
    int controller_fix; /* SO_WII_FIX_*, offline (online has UCF) */
    int lag;            /* SO_WII_LAG_*, offline (online has its own) */
    int pal;            /* PAL balance, offline */
    int mods;           /* SO_WII_MODS_*, offline */
    int stages;         /* SO_WII_STAGES_*, offline */
    int gameplay;       /* SO_WII_GAMEPLAY_*, offline */
    int screen;         /* SO_WII_SCREEN_* */
    int safety;         /* Slippi's safety codes, offline */
    int replays;        /* a .slp of each game in <root>/replays */
    int console;        /* Slippi Launcher's console mirroring */
    int diagnostics;    /* a record of each online game's timing (so_gamelog.c) */
    char nickname[32];  /* how Slippi Launcher lists the Wii */
    int provider;       /* online matchmaking: 0 Slippi, 1 YouGame (so_yg.h) */
    int fast_poll;      /* optional 2 ms GC sampling, independent of prediction */
    int early_inputs;   /* the opponents' mid-frame inputs in predictions (so_suggest.c) */
    int net_overlay;    /* the network panel over online games (wii/src/hud.c) */
    int dev_tag;        /* the developers' DEV tag over their player (hud.c) */
    int taunt_emoji;    /* an emoji over a fighter that taunts (hud.c) */
    int css_code;       /* the character select's Bailey / Walter code (hud.c) */
} SoWiiSettings;

/* Starts what the settings ask for; 0, or < 0 when the online client or
 * its codes could not start */
int so_wii_start(const SoWiiSettings* settings);
const SoWiiSettings* so_wii_settings(void);

/* Slippi or YouGame for the next search, from the Online Play screen
 * (wii/src/online_switch.c): 0 Slippi, 1 YouGame; -1 when online play is
 * not running. */
int so_wii_provider(void);
/* A YouGame account is linked in the launcher (YouGame account): without
 * one, Online Play shows Slippi's page only (online_switch.c) */
int so_wii_yougame_linked(void);
/* The DEV tag over a port (src/melee/if/ifnametag.c): 1 the developer's,
 * 2 Seimi's, 0 none; first_human: the port is the first human player */
int so_wii_player_badge(int slot, int first_human);
/* so_provider.h's SoSwitchResult: 0 switched, 1 already, < 0 refused */
int so_wii_switch_provider(int provider);
/* Unranked's slider (online_switch.c): its service, and setting it (as
 * so_wii_switch_provider's results) */
int so_wii_unranked_provider(void);
int so_wii_set_unranked(int provider);
/* The Online menu: 1 for its Doubles rows (YouGame Doubles from the Unranked select), 0 for the others */
int so_wii_set_doubles(int on);
/* The Online Play screen's line for the service in use ("YouGame Online
 * Z: Slippi"); after a refused switch, why */
void so_wii_provider_hint(int refused, char* out, int size);

#endif
