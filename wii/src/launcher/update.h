/* The launcher's updates (update.c): a newer release of Melee for the Wii,
 * from its GitHub releases, checked on a thread when the main menu's Check
 * for updates is chosen, and installed when there is one (ui.c,
 * check_for_updates). */
#ifndef LAUNCHER_UPDATE_H
#define LAUNCHER_UPDATE_H

enum { UPDATE_IDLE, UPDATE_CHECKING, UPDATE_NONE, UPDATE_AVAILABLE, UPDATE_FAILED };

/* Brings the network up and asks GitHub for the latest release, on a thread
 * of its own. Again after UPDATE_NONE or UPDATE_FAILED; nothing while a
 * check runs or once a release is found. */
void update_check_start(void);
int update_state(void);
/* UPDATE_AVAILABLE: its version ("1.2.0"); UPDATE_FAILED: why */
const char* update_version(void);
const char* update_error(void);
/* Before the game starts: waits up to `ms` for the check to finish, so it
 * is not bringing the network up when the online client does */
void update_wait(int ms);
/* The start's network (the check brings it up): 0 not asked, 1 coming up, 2 up, -1 failed */
int update_net_state(void);
/* The launcher's thread, before update_check_start: notes the last run's crash report (sent by the check) */
void update_note_last_crash(void);
/* The launcher's thread, each frame: notes a sent report in logs/sent.txt */
void update_commit_sent(void);

/* Downloads the release, checks it, and writes its files over this card's
 * (the player's settings, saves and account are not in it). Returns 0, or
 * < 0 with `error` set. */
int update_install(void (*progress)(const char* what, int done, int total), char* error, int error_size);

/* Other versions (owner 12-11): wize's original port and every earlier release, from this site's
 * releases/versions.json. One of them started in place of this program, this launcher staying
 * installed (the next start from the Homebrew Channel is this one again). */
#define UPDATE_VERSIONS_MAX 64
typedef struct UpdateVersion {
    char version[24];
    char label[64];
    char note[120];
    char url[200];
    unsigned char sha256[32];
    int have_sha;
} UpdateVersion;
/* The list (the network up): the count, `*out` set; < 0 with `error` */
int update_versions_fetch(const UpdateVersion** out, char* error, int error_size);
/* Downloads that release, checks its SHA-256, and starts its boot.dol: returns only when it can't (< 0) */
int update_run_version(const UpdateVersion* v, void (*progress)(const char* what, int done, int total), char* error,
                       int error_size);

#endif
