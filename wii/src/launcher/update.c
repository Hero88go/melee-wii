/* The launcher's updates (see update.h).
 *
 * The update page (MELEE_WII_UPDATE_URL, GitHub's API answer's shape) names the latest release, its zip and the zip's SHA-256
 * (https://api.github.com/repos/<repo>/releases/latest). Installing
 * downloads the zip over TLS (so_https.c), checks the SHA-256 and each
 * file's CRC-32, and writes the files where the zip puts them, as the
 * README's install step does by hand: only apps/melee-unlocked/ and the zip's two
 * files beside it. boot.dol is written beside the old one first (the most room it needs) and takes its place last.
 */
#include "update.h"

#include <errno.h>
#include <gccore.h>
#include <malloc.h>
#include <network.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <zlib.h>

#include "../launcher.h"
#include "../slippi/so_config.h"
#include "../slippi/so_entropy.h"
#include "../slippi/so_https.h"
#include "../slippi/so_json.h"
#include "../slippi/so_platform.h"
#include "../slippi/so_logsend.h"
#include "../slippi/so_socket.h"
#include "bearssl.h"

#define API_URL MELEE_WII_UPDATE_URL
#define USER_AGENT "melee-wii/" MELEE_WII_VERSION
#define ZIP_MAX (64u << 20)
#define UPDATE_THREAD_PRIORITY 32
#ifndef SD_ROOT /* (the host tests write elsewhere) */
const char* melee_wii_drive_root(void);
#define SD_ROOT melee_wii_drive_root() /* the drive the port was started from */
#endif

static volatile int s_state = UPDATE_IDLE;
/* the start's network: 0 not asked, 1 coming up (net_init), 2 up, -1 failed */
static volatile int s_net;

/* The last run's log when it ended in a crash (log-1.txt: the log rotates at
 * each start), read on the launcher's thread (the card from another thread
 * hung on Seimy's Wii), sent by the check once the network is up */
static char s_crash[16 * 1024];
static int s_crash_len;

static char s_sent_next[512];
static volatile int s_report_sent;

/* Scan on the launcher thread. A watchdog can keep logging long after the
 * original fault. Keep the exception header, register dump, stack and device
 * state together, even if the final 16 KiB contain only unrelated messages.
 * Keep ordinary online reports at the tail. No additional gameplay buffers. */
static int report_window(const char* path, long* size, int* fault, int tail_only)
{
    static char chunk[4096 + 64];
    FILE* f = fopen(path, "rb");
    long crash = -1, freeze = -1, pos = 0;
    size_t carry = 0, n;
    int online = tail_only, result = 0;
    *fault = 0;
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0 || (*size = ftell(f)) <= 0) goto done;
    if (!tail_only && fseek(f, 0, SEEK_SET) != 0) goto done;
    while (!tail_only && (n = fread(chunk + carry, 1, 4096, f)) > 0) {
        size_t len = carry + n;
        /* A torn card write must not hide later diagnostic lines. */
        for (size_t i = carry; i < len; ++i)
            if (!chunk[i]) chunk[i] = '\n';
        chunk[len] = '\0';
        const char* hit = strstr(chunk, "crash:");
        if (hit) {
            crash = pos - (long) carry + (hit - chunk);
            break;
        }
        if (freeze < 0 && (hit = strstr(chunk, "no new frame")) != NULL)
            freeze = pos - (long) carry + (hit - chunk);
        if (!online && (strstr(chunk, "starting Online Play") || strstr(chunk, "starting the game")))
            online = 1;
        pos += (long) n;
        carry = len < 32 ? len : 32;
        memmove(chunk, chunk + len - carry, carry);
    }
    if (ferror(f)) goto done;
    long anchor = crash >= 0 ? crash : freeze;
    *fault = anchor >= 0;
    if (!online && !*fault) goto done;
    long from = *size - (long) sizeof(s_crash) + 1;
    if (*fault && from > anchor - 1024) from = anchor - 1024;
    if (from < 0) from = 0;
    if (fseek(f, from, SEEK_SET) != 0) goto done;
    n = fread(s_crash, 1, sizeof(s_crash) - 1, f);
    if (ferror(f) || (n < sizeof(s_crash) - 1 && from + (long)n != *size)) goto done;
    for (size_t i = 0; i < n; ++i)
        if (!s_crash[i]) s_crash[i] = '\n';
    s_crash[n] = '\0';
    result = (int)n;
done:
    fclose(f);
    return result;
}

/* Prefer an unsent fault to a newer clean game. Re-read only the selected
 * online tail if all three logs contained no pending fault. */
void update_note_last_crash(void)
{
    char path[96], sent[512] = "", mark[32];
    FILE* f;
    s_crash_len = 0;
    snprintf(path, sizeof(path), "%s/logs/sent.txt", LAUNCHER_DIR);
    if ((f = fopen(path, "rb")) != NULL) {
        int n = (int) fread(sent, 1, sizeof(sent) - 1, f);
        sent[n > 0 ? n : 0] = '\0';
        fclose(f);
    }
    int fallback = 0;
    for (int index = 1; index <= 4; ++index) {
        int tail_only = index == 4;
        int k = tail_only ? fallback : index;
        if (!k) break;
        long size;
        u32 sum = 0;
        int fault;
        snprintf(path, sizeof(path), "%s/logs/log-%d.txt", LAUNCHER_DIR, k);
        int n = report_window(path, &size, &fault, tail_only);
        if (!n || (!fault && fallback && !tail_only)) continue;
        for (int i = 0; i < n; i++) {
            sum = sum * 31 + (u8) s_crash[i];
        }
        snprintf(mark, sizeof(mark), "%lx-%08x;", (unsigned long) size, (unsigned) sum);
        if (strstr(sent, mark) != NULL) {
            so_log("logs: log-%d.txt sent at an earlier start", k);
            continue; /* (sent at an earlier start) */
        }
        if (!fault && !tail_only) {
            fallback = k;
            continue;
        }
        s_crash_len = n;
        /* noted as sent (the newest few kept) */
        if (strlen(sent) + strlen(mark) >= sizeof(sent) - 1) {
            memmove(sent, sent + strlen(sent) / 2, strlen(sent) - strlen(sent) / 2 + 1);
        }
        strcat(sent, mark);
        /* noted as sent only once it is (update_commit_sent): 1.2.32 noted it here, and a send that never
         * happened (a tester 12-11: a start left before the network came up) lost that run's log */
        snprintf(s_sent_next, sizeof(s_sent_next), "%s", sent);
        so_log("logs: log-%d.txt to send (%d bytes)", k, n);
        return;
    }
}

int update_net_state(void)
{
    return s_net;
}
static char s_version[40], s_error[96];
static char s_zip_url[512];
static u8 s_sha256[32];

static void failed(const char* text)
{
    snprintf(s_error, sizeof(s_error), "%s", text);
    so_log("update: check failed: %s", text);
    s_state = UPDATE_FAILED;
    so_logsend_trigger("launcher start: update check failed"); /* (only when the network came up) */
}

static int hex_byte(const char* p)
{
    int v = 0;
    for (int i = 0; i < 2; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') {
            v |= c - '0';
        } else if (c >= 'a' && c <= 'f') {
            v |= c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            v |= c - 'A' + 10;
        } else {
            return -1;
        }
    }
    return v;
}

/* The release's version and zip, from the API's answer */
static int read_release(const char* text, u32 len)
{
    SoJson doc, assets, a;
    char tag[32], name[96], digest[80];
    int n;
    if (so_json_parse(&doc, text, len) < 0 || so_json_type(&doc) != SO_JSON_OBJECT) {
        return -1;
    }
    so_json_get_string(&doc, "tag_name", tag, sizeof(tag), "");
    snprintf(s_version, sizeof(s_version), "%s", tag[0] == 'v' ? tag + 1 : tag);
    if (!s_version[0] || so_json_get(&doc, "assets", &assets) < 0) {
        return -1;
    }
    n = so_json_count(&assets);
    for (int i = 0; i < n; i++) {
        so_json_at(&assets, i, &a);
        so_json_get_string(&a, "name", name, sizeof(name), "");
        if (strncmp(name, "melee-wii-v", 11) != 0 || strstr(name, ".zip") == NULL) {
            continue;
        }
        so_json_get_string(&a, "browser_download_url", s_zip_url, sizeof(s_zip_url), "");
        so_json_get_string(&a, "digest", digest, sizeof(digest), "");
        if (strncmp(digest, "sha256:", 7) != 0 || strlen(digest) != 7 + 64) {
            return -1;
        }
        for (int k = 0; k < 32; k++) {
            int v = hex_byte(digest + 7 + 2 * k);
            if (v < 0) {
                return -1;
            }
            s_sha256[k] = (u8) v;
        }
        return s_zip_url[0] ? 0 : -1;
    }
    return -1;
}

/* An update service failure does not imply the collector is down.
 * Keep a failed upload available for the next check on this boot. */
static void send_previous_run(void)
{
    if (s_crash_len > 0) {
        if (so_logsend_post_text(strstr(s_crash, "crash:") != NULL         ? "crash report (last run)"
                                 : strstr(s_crash, "no new frame") != NULL ? "freeze report (last run)"
                                                                           : "online run (last run)",
                                 s_crash, s_crash_len) == 0) {
            s_crash_len = 0;
            s_report_sent = 1;
        }
    }
}

static u32 CheckThread(void* unused)
{
    u8* body = NULL;
    u32 len = 0;
    char error[96];
    u32 start = so_time_ms(), net_ms;
    (void) unused;
    s_state = UPDATE_CHECKING;
    so_log("update: bringing the network up");
    s_net = 1;
    for (int tries = 0;; tries++) {
        u32 t = so_time_ms();
        s32 res = net_init();
        so_log("update: net_init %d after %u ms", (int) res, (unsigned) (so_time_ms() - t));
        if (res >= 0) {
            s_net = 2;
            break;
        }
        if (tries >= 2) {
            s_net = -1;
            failed("No internet connection");
            return 0;
        }
        so_sleep_us(2000000);
    }
    net_ms = so_time_ms() - start;
    /* (so_resolve, under so_https_get, looks a name up only once the network
     * is noted as up: so_socket_ogc.c's own thread notes it for Slippi Online,
     * which this check runs before) */
    so_socket_note_net_up();
    so_log("update: asking %s", API_URL);
    so_entropy_init();
    if (so_https_get(API_URL, "application/vnd.github+json", USER_AGENT, 1u << 20, &body, &len, NULL, NULL, error,
                     sizeof(error)) < 0)
    {
        send_previous_run();
        failed(error);
        return 0;
    }
    if (read_release((const char*) body, len) < 0) {
        free(body);
        send_previous_run();
        failed("Missing or invalid release ZIP or SHA-256");
        return 0;
    }
    free(body);
    so_log("update: network up in %u ms, the answer %u ms after: latest %s", (unsigned) net_ms,
           (unsigned) (so_time_ms() - start - net_ms), s_version);
    int melee_wii_migrating(void);
    s_state = so_version_newer(s_version, MELEE_WII_VERSION) || melee_wii_migrating() ? UPDATE_AVAILABLE : UPDATE_NONE;
    /* each start's log: shows this Wii reaches the collector, and its network */
    send_previous_run();
    so_logsend_trigger("launcher start");
    return 0;
}

void update_check_start(void)
{
    /* one check at a time; a release already found is kept (an install that
     * failed is tried again) */
    if (s_state == UPDATE_CHECKING || s_state == UPDATE_AVAILABLE) {
        return;
    }
    s32 thread;
    s_error[0] = '\0';
    s_state = UPDATE_CHECKING;
    thread = so_thread_start(CheckThread, NULL, NULL, 64 * 1024, 0);
    if (thread < 0) {
        failed("Could not start the check");
        return;
    }
    /* below the launcher's own thread (libogc's main, 64): the TLS handshake
     * is seconds of work, and above it the screen and the controllers would
     * wait for it */
    LWP_SetThreadPriority((lwp_t) thread, UPDATE_THREAD_PRIORITY);
}

int update_state(void)
{
    return s_state;
}

const char* update_version(void)
{
    return s_version;
}

const char* update_error(void)
{
    return s_error;
}

void update_wait(int ms)
{
    while (s_state == UPDATE_CHECKING && ms > 0) {
        so_sleep_us(50000);
        ms -= 50;
    }
}

/* ---- installing ---------------------------------------------------------- */

typedef struct {
    void (*progress)(const char* what, int done, int total);
} Ctx;

static void download_progress(u32 done, u32 total, void* ctx)
{
    static u32 last;
    Ctx* c = (Ctx*) ctx;
    char what[64];
    if (total == 0 || done - last < 64 * 1024) {
        if (done != total) {
            return;
        }
    }
    last = done;
    snprintf(what, sizeof(what), "Downloading  (%u of %u KB)", (unsigned) (done / 1024),
             (unsigned) (total / 1024));
    c->progress(what, (int) (done / 1024), (int) (total / 1024));
}

static u32 le16(const u8* p)
{
    return (u32) p[0] | ((u32) p[1] << 8);
}

static u32 le32(const u8* p)
{
    return le16(p) | (le16(p + 2) << 16);
}

/* Only the zip's own places: apps/melee-unlocked/... and the MU account helper and guide */
static int allowed(const char* name)
{
    if (name[0] == '/' || strstr(name, "..") != NULL || strchr(name, '\\') != NULL || strchr(name, ':') != NULL) {
        return 0;
    }
    return strncmp(name, "apps/melee-unlocked/", sizeof("apps/melee-unlocked/") - 1) == 0 ||
           strcmp(name, "Copy my Slippi account (Melee Unlocked).bat") == 0 ||
           strcmp(name, "Melee Unlocked README.txt") == 0;
}

/* Makes the folders of `path` (below the root) */
static void make_dirs(const char* path)
{
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", path);
    for (char* p = dir + strlen(SD_ROOT); *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(dir, 0777);
            *p = '/';
        }
    }
}

const char* melee_wii_drive_name(void); /* main.c: "SD card" or "USB drive" */
static int s_write_errno; /* the last write_file's, when it failed */

/* The drive's free bytes; a drive that can't say: plenty */
static u64 drive_left(void)
{
    struct statvfs v;
    return statvfs(SD_ROOT, &v) == 0 ? (u64) v.f_bfree * v.f_bsize : ~(u64) 0;
}

static int write_file(const char* path, const u8* data, u32 len)
{
    FILE* f;
    int ok;
    make_dirs(path);
    errno = s_write_errno = 0;
    f = fopen(path, "wb");
    if (f == NULL) {
        s_write_errno = errno;
        return -1;
    }
    ok = fwrite(data, 1, len, f) == len;
    if (!ok) {
        s_write_errno = errno;
    }
    if (fclose(f) != 0) {
        ok = 0;
        if (s_write_errno == 0) {
            s_write_errno = errno;
        }
    }
    if (!ok && drive_left() < 256 * 1024) {
        s_write_errno = ENOSPC; /* (libfat writes what fits and may say no error at all) */
    }
    return ok ? 0 : -1;
}

/* Why a file could not be written, for the player */
static void write_error(char* error, int error_size, const char* name)
{
    so_log("update: could not write %s (error %d)", name, s_write_errno);
    if (s_write_errno == ENOSPC) {
        snprintf(error, error_size, "The %s is full. Free 10 MB, then update again.", melee_wii_drive_name());
    } else {
        snprintf(error, error_size, "Could not write %.60s (error %d)", name, s_write_errno);
    }
}

/* The new program in the old one's place. The old one is only set aside until then, and comes back when the new one
 * can't take its place: this folder always has a boot.dol the Homebrew Channel can start. */
static int swap_in(const char* tmp, const char* path)
{
    char old[264];
    int had;
    snprintf(old, sizeof(old), "%s.old", path);
    unlink(old);
    had = rename(path, old) == 0;
    errno = 0;
    if (rename(tmp, path) == 0) {
        if (had) {
            unlink(old);
        }
        return 0;
    }
    s_write_errno = errno;
    if (had) {
        rename(old, path);
    }
    return -1;
}

/* One entry's bytes (malloc'd), checked against its CRC-32 */
static u8* extract(const u8* zip, u32 zip_len, const u8* central, u32* out_len)
{
    u32 method = le16(central + 10), crc = le32(central + 16), csize = le32(central + 20);
    u32 usize = le32(central + 24), local = le32(central + 42);
    const u8* data;
    u8* out;
    if (local + 30 > zip_len || le32(zip + local) != 0x04034B50) {
        return NULL;
    }
    data = zip + local + 30 + le16(zip + local + 26) + le16(zip + local + 28);
    if ((u32) (data - zip) + csize > zip_len) {
        return NULL;
    }
    out = (u8*) memalign(32, usize + 1);
    if (out == NULL) {
        return NULL;
    }
    if (method == 0 && csize == usize) {
        memcpy(out, data, usize);
    } else if (method == 8) {
        z_stream z;
        memset(&z, 0, sizeof(z));
        z.next_in = (Bytef*) data;
        z.avail_in = csize;
        z.next_out = out;
        z.avail_out = usize;
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) {
            free(out);
            return NULL;
        }
        int res = inflate(&z, Z_FINISH);
        inflateEnd(&z);
        if (res != Z_STREAM_END || z.total_out != usize) {
            free(out);
            return NULL;
        }
    } else {
        free(out);
        return NULL;
    }
    if (crc32(0, out, usize) != crc) {
        free(out);
        return NULL;
    }
    *out_len = usize;
    return out;
}

int update_install(void (*progress)(const char* what, int done, int total), char* error, int error_size)
{
    Ctx ctx = { progress };
    u8 *zip = NULL, digest[32];
    u32 zip_len = 0, eocd = 0, count, dir, at;
    int written = 0, total, boots = 0;
    char path[256], tmp[256];
    if (s_state != UPDATE_AVAILABLE) {
        snprintf(error, error_size, "No update to install");
        return -1;
    }
    progress("Downloading", 0, 0);
    if (so_https_get(s_zip_url, "application/octet-stream", USER_AGENT, ZIP_MAX, &zip, &zip_len, download_progress,
                     &ctx, error, error_size) < 0)
    {
        return -1;
    }
    {
        br_sha256_context sha;
        br_sha256_init(&sha);
        br_sha256_update(&sha, zip, zip_len);
        br_sha256_out(&sha, digest);
        if (memcmp(digest, s_sha256, 32) != 0) {
            free(zip);
            snprintf(error, error_size, "The download is not the release's file (SHA-256)");
            return -1;
        }
    }
    /* the end of central directory, then each entry */
    for (u32 i = zip_len >= 22 ? zip_len - 22 : 0; i > 0 && zip_len - i < 65558; i--) {
        if (le32(zip + i) == 0x06054B50) {
            eocd = i;
            break;
        }
    }
    if (eocd == 0) {
        free(zip);
        snprintf(error, error_size, "The download is not a zip");
        return -1;
    }
    count = le16(zip + eocd + 10);
    dir = le32(zip + eocd + 16);
    total = (int) count;
    snprintf(tmp, sizeof(tmp), "%sapps/melee-unlocked/boot.dol.new", SD_ROOT);
    /* everything first into memory and checked, then written: a bad zip
     * changes nothing */
    for (int pass = 0; pass < 3; pass++) {
        if (pass == 1 && boots != 1) {
            free(zip);
            snprintf(error, error_size, "Expected one Melee Unlocked boot.dol");
            return -1;
        }
        at = dir;
        for (u32 i = 0; i < count; i++) {
            char name[200];
            u32 nlen, len;
            u8* data;
            int is_dol;
            if (at + 46 > zip_len || le32(zip + at) != 0x02014B50) {
                free(zip);
                snprintf(error, error_size, "The zip's directory is damaged");
                return -1;
            }
            nlen = le16(zip + at + 28);
            if (nlen >= sizeof(name) || at + 46 + nlen > zip_len) {
                free(zip);
                snprintf(error, error_size, "The zip's directory is damaged");
                return -1;
            }
            memcpy(name, zip + at + 46, nlen);
            name[nlen] = '\0';
            {
                u32 next = at + 46 + nlen + le16(zip + at + 30) + le16(zip + at + 32);
                const u8* central = zip + at;
                at = next;
                if (nlen == 0 || name[nlen - 1] == '/') {
                    continue; /* a folder */
                }
                if (strlen(name) != nlen || !allowed(name)) {
                    if (pass == 0) {
                        free(zip);
                        snprintf(error, error_size, "The zip has a file outside apps/melee-unlocked: %.40s", name);
                        return -1;
                    }
                    continue;
                }
                is_dol = strcmp(name, "apps/melee-unlocked/boot.dol") == 0;
                if (pass == 0 && is_dol) boots++;
                /* pass 0: check all; 1: boot.dol, beside the old one; 2: the others */
                if ((pass == 1 && !is_dol) || (pass == 2 && is_dol)) {
                    continue;
                }
                data = extract(zip, zip_len, central, &len);
                if (data == NULL) {
                    free(zip);
                    snprintf(error, error_size, "%.60s in the zip is damaged", name);
                    return -1;
                }
                if (pass == 0) {
                    free(data);
                    continue;
                }
                if (is_dol) {
                    if (write_file(tmp, data, len) < 0) {
                        write_error(error, error_size, "boot.dol");
                        unlink(tmp); /* (what was written of it took the card's last free space) */
                        free(data);
                        free(zip);
                        return -1;
                    }
                } else {
                    snprintf(path, sizeof(path), "%s%s", SD_ROOT, name);
                    if (write_file(path, data, len) < 0) {
                        write_error(error, error_size, name);
                        unlink(tmp);
                        free(data);
                        free(zip);
                        return -1;
                    }
                }
                free(data);
                written++;
                progress("Installing", written, total);
            }
        }
    }
    free(zip);
    snprintf(path, sizeof(path), "%sapps/melee-unlocked/boot.dol", SD_ROOT);
    if (swap_in(tmp, path) < 0) {
        write_error(error, error_size, "boot.dol");
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* ---- other versions (owner 12-11: wize's original port and every earlier release, started from
 * here while this launcher stays installed) ---------------------------------------------------- */
#define VERSIONS_URL "https://melee-wii-yougame.pages.dev/releases/unlocked/versions.json"
static UpdateVersion s_versions[UPDATE_VERSIONS_MAX];

int update_versions_fetch(const UpdateVersion** out, char* error, int error_size)
{
    u8* body = NULL;
    u32 len = 0;
    SoJson doc, list, v;
    int n, count = 0;
    if (so_https_get(VERSIONS_URL, "application/json", USER_AGENT, 1u << 18, &body, &len, NULL, NULL, error,
                     error_size) < 0)
    {
        return -1;
    }
    if (so_json_parse(&doc, (const char*) body, len) < 0 || so_json_get(&doc, "versions", &list) < 0) {
        free(body);
        snprintf(error, error_size, "The version list could not be read");
        return -1;
    }
    n = so_json_count(&list);
    for (int i = 0; i < n && count < UPDATE_VERSIONS_MAX; i++) {
        UpdateVersion* e = &s_versions[count];
        char sha[72];
        memset(e, 0, sizeof(*e));
        so_json_at(&list, i, &v);
        so_json_get_string(&v, "version", e->version, sizeof(e->version), "");
        so_json_get_string(&v, "label", e->label, sizeof(e->label), "");
        so_json_get_string(&v, "note", e->note, sizeof(e->note), "");
        so_json_get_string(&v, "url", e->url, sizeof(e->url), "");
        so_json_get_string(&v, "sha256", sha, sizeof(sha), "");
        if (!e->version[0] || strncmp(e->url, "https://", 8) != 0 || strlen(sha) != 64) {
            continue;
        }
        e->have_sha = 1;
        for (int k = 0; k < 32; k++) {
            int b = hex_byte(sha + 2 * k);
            if (b < 0) {
                e->have_sha = 0;
                break;
            }
            e->sha256[k] = (u8) b;
        }
        if (e->have_sha) {
            count++;
        }
    }
    free(body);
    if (count == 0) {
        snprintf(error, error_size, "The version list is empty");
        return -1;
    }
    *out = s_versions;
    return count;
}

int melee_wii_run_dol(const u8* dol, u32 len, char* why, int why_size); /* main.c */

int update_run_version(const UpdateVersion* v, void (*progress)(const char* what, int done, int total), char* error,
                       int error_size)
{
    Ctx ctx = { progress };
    u8 *zip = NULL, *dol = NULL, digest[32];
    u32 zip_len = 0, eocd = 0, count, at, dol_len = 0;
    br_sha256_context sha;
    progress("Downloading", 0, 0);
    so_log("versions: %s from %s", v->version, v->url);
    if (so_https_get(v->url, "application/octet-stream", USER_AGENT, ZIP_MAX, &zip, &zip_len, download_progress, &ctx,
                     error, error_size) < 0)
    {
        return -1;
    }
    br_sha256_init(&sha);
    br_sha256_update(&sha, zip, zip_len);
    br_sha256_out(&sha, digest);
    if (memcmp(digest, v->sha256, 32) != 0) {
        free(zip);
        snprintf(error, error_size, "The download is not that release's file (SHA-256)");
        return -1;
    }
    for (u32 i = zip_len >= 22 ? zip_len - 22 : 0; i > 0 && zip_len - i < 65558; i--) {
        if (le32(zip + i) == 0x06054B50) {
            eocd = i;
            break;
        }
    }
    if (eocd == 0) {
        free(zip);
        snprintf(error, error_size, "The download is not a zip");
        return -1;
    }
    count = le16(zip + eocd + 10);
    at = le32(zip + eocd + 16);
    for (u32 i = 0; i < count && dol == NULL; i++) {
        u32 nlen;
        if (at + 46 > zip_len || le32(zip + at) != 0x02014B50) {
            break;
        }
        nlen = le16(zip + at + 28);
        if (at + 46 + nlen > zip_len) {
            break;
        }
        if (nlen == sizeof("apps/melee-unlocked/boot.dol") - 1 && memcmp(zip + at + 46, "apps/melee-unlocked/boot.dol", nlen) == 0) {
            dol = extract(zip, zip_len, zip + at, &dol_len);
            if (dol == NULL) {
                free(zip);
                snprintf(error, error_size, "Its boot.dol in the zip is damaged");
                return -1;
            }
        }
        at += 46 + nlen + le16(zip + at + 30) + le16(zip + at + 32);
    }
    free(zip);
    if (dol == NULL) {
        snprintf(error, error_size, "The zip has no apps/melee-unlocked/boot.dol");
        return -1;
    }
    progress("Starting", 1, 1);
    melee_wii_run_dol(dol, dol_len, error, error_size); /* (returns only when it can't) */
    so_log("versions: could not start %s: %s", v->version, error);
    free(dol);
    return -1;
}

/* The launcher's own thread, each frame: once the check sent the report, sent.txt notes it (the card from
 * this thread only) */
void update_commit_sent(void)
{
    char path[96];
    FILE* f;
    if (!s_report_sent || !s_sent_next[0]) {
        return;
    }
    s_report_sent = 0;
    snprintf(path, sizeof(path), "%s/logs/sent.txt", LAUNCHER_DIR);
    if ((f = fopen(path, "wb")) != NULL) {
        fwrite(s_sent_next, 1, strlen(s_sent_next), f);
        fclose(f);
    }
    s_sent_next[0] = '\0';
}
