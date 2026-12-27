/* The launcher's settings (wii/src/launcher.c): sd:/apps/melee-unlocked/settings.ini,
 * "key=value" lines. */

#include "launcher.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wl/base/base.h>

static const struct {
    const char* key;
    size_t offset;
} KEYS[] = {
#define K(name) { #name, offsetof(LauncherSettings, name) }
    K(mode),     K(skip),     K(controller_fix), K(pal),    K(mods),
    K(stages),   K(gameplay), K(screen),         K(safety), K(cheats),
    K(replays),  K(console),  K(xx_menu),       K(diagnostics),
    K(offline_record), K(lag_reduction), K(provider), K(early_inputs), K(fast_poll), { "net_overlay2", offsetof(LauncherSettings, net_overlay) }, K(auto_update), K(dev_tag), K(taunt_emoji), K(css_code), K(game_from), K(channel),
    { "button_a", offsetof(LauncherSettings, remap[REMAP_A]) }, { "button_b", offsetof(LauncherSettings, remap[REMAP_B]) },
    { "button_x", offsetof(LauncherSettings, remap[REMAP_X]) }, { "button_y", offsetof(LauncherSettings, remap[REMAP_Y]) },
    { "button_z", offsetof(LauncherSettings, remap[REMAP_Z]) }, { "button_l", offsetof(LauncherSettings, remap[REMAP_L]) },
    { "button_r", offsetof(LauncherSettings, remap[REMAP_R]) }, { "button_up", offsetof(LauncherSettings, remap[REMAP_UP]) },
    K(remap_port),
#undef K
};

void launcher_settings_default(LauncherSettings* s)
{
    memset(s, 0, sizeof(*s));
    s->mode = LAUNCH_MELEE;
    s->replays = 1;
    s->console = 1;
    s->screen = LAUNCH_SCREEN_AUTO;
    s->auto_update = 1;
    s->channel = 1;
    s->taunt_emoji = 1;
    for (int i = 0; i < REMAP_BUTTONS; i++) {
        s->remap[i] = i;
    }
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

int launcher_settings_load(LauncherSettings* s, const char* path)
{
    char line[128];
    FILE* f = fopen(path, "r");
    launcher_settings_default(s);
    if (f == NULL) {
        return -1;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        char* eq = strchr(line, '=');
        if (line[0] == '#' || line[0] == ';' || eq == NULL) {
            continue;
        }
        *eq = '\0';
        if (strcmp(line, "mod_path") == 0) {
            char* end = eq + 1 + strcspn(eq + 1, "\r\n");
            *end = '\0';
            snprintf(s->mod_path, sizeof(s->mod_path), "%s", eq + 1);
            continue;
        }
        for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
            if (strcmp(line, KEYS[i].key) == 0) {
                *(int*) ((char*) s + KEYS[i].offset) = atoi(eq + 1);
            }
        }
    }
    fclose(f);
    s->mode = clamp(s->mode, LAUNCH_MELEE, LAUNCH_MOD);
    s->controller_fix = clamp(s->controller_fix, 0, 2);
    s->lag_reduction = clamp(s->lag_reduction, 0, 2);
    s->fast_poll = s->fast_poll != 0;
    s->early_inputs = s->early_inputs != 0;
    s->net_overlay = s->net_overlay != 0;
    s->auto_update = s->auto_update != 0;
    s->channel = s->channel != 0;
    s->dev_tag = s->dev_tag != 0;
    s->taunt_emoji = s->taunt_emoji != 0;
    s->css_code = s->css_code != 0;
    s->pal = s->pal != 0;
    s->mods = clamp(s->mods, 0, 3);
    s->stages = clamp(s->stages, 0, 2);
    s->gameplay = clamp(s->gameplay, 0, 3);
    s->screen = clamp(s->screen, 0, LAUNCH_SCREEN_AUTO);
    s->safety = s->safety != 0;
    s->skip = s->skip != 0;
    s->cheats = s->cheats != 0;
    s->replays = s->replays != 0;
    s->console = s->console != 0;
    s->xx_menu = s->xx_menu != 0;
    s->offline_record = s->offline_record != 0;
    s->diagnostics = s->diagnostics != 0;
    s->provider = s->provider == 1;
    s->game_from = s->game_from == 1;
    s->remap_port = clamp(s->remap_port, 0, 4);
    for (int i = 0; i < REMAP_BUTTONS; i++) {
        if (s->remap[i] < 0 || s->remap[i] >= REMAP_VALUES) {
            s->remap[i] = i;
        }
    }
    return 0;
}

int launcher_settings_save(const LauncherSettings* s, const char* path)
{
    FILE* f = fopen(path, "w");
    if (f == NULL) {
        return -1;
    }
    fprintf(f, "# Super Smash Bros. Melee for the Wii: the launcher's settings\n");
    for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
        fprintf(f, "%s=%d\n", KEYS[i].key, *(const int*) ((const char*) s + KEYS[i].offset));
    }
    if (s->mod_path[0] != '\0') {
        fprintf(f, "mod_path=%s\n", s->mod_path);
    }
    fclose(f);
    return 0;
}
