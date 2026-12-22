/* (1.2.73) The Melee Unlocked channel on the Wii Menu: installed or updated from the release's channel.wad when the
 * Wii's is missing or older (Settings > Launcher > Wii Menu channel, on). See fix102 in the tools. */
#include <gccore.h>
#include <ogc/es.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>

#include "../launcher.h"
#include "../slippi/so_platform.h"

void so_log(const char* fmt, ...);

#define CHANNEL_TID 0x000100014D555743ULL /* 00010001-MUWC */

static u32 be32(const u8* p) { return (u32) p[0] << 24 | (u32) p[1] << 16 | (u32) p[2] << 8 | p[3]; }
static u32 align64(u32 n) { return (n + 63) & ~63u; }

/* The running IOS's signature checks, as WAD managers patch them (needs AHB access: meta.xml's ahb_access). */
static int patch_signature_checks(void)
{
    volatile u32* ahbprot = (volatile u32*) 0xCD800064;
    if (*ahbprot != 0xFFFFFFFF) {
        return -1;
    }
    *(volatile u16*) 0xCD8B420A = 0; /* MEM2 protection off (0, as WAD managers do; 2 left IOS write-protected) */
    static const u8 old_check[] = { 0x20, 0x07, 0x23, 0xA2 }, new_check[] = { 0x20, 0x07, 0x4B, 0x0B };
    int n = 0;
    for (u8* q = (u8*) 0x93400000; q < (u8*) 0x94000000 - 4; q += 2) {
        if ((q[0] == 0x20 && q[1] == 0x07) && (!memcmp(q, old_check, 4) || !memcmp(q, new_check, 4))) {
            /* Written uncached, as a whole aligned word: the memory controller repeats a smaller uncached write over
             * the word, so 1.2.78's one byte wiped the instruction and every ticket was still refused (-2011). */
            u32 at = (u32) q + 1, shift = 8 * (3 - (at & 3));
            volatile u32* w = (volatile u32*) ((at & ~3u) - 0x93400000 + 0xD3400000);
            u32 word = *w & ~(0xFFu << shift);
            *w = word;
            DCInvalidateRange((void*) ((u32) q & ~31u), 32);
            if (*w == word) n++; /* only a word that reads back changed counts */
        }
    }
    return n;
}

static int installed_version(void)
{
    u32 size = 0;
    if (ES_GetStoredTMDSize(CHANNEL_TID, &size) < 0 || size < 0x1E0 || size > 0x4000) {
        return -1;
    }
    u8* tmd = memalign(32, (size + 31) & ~31u);
    if (tmd == NULL) {
        return -1;
    }
    int v = -1;
    if (ES_GetStoredTMD(CHANNEL_TID, (signed_blob*) tmd, size) >= 0) {
        v = tmd[0x1DC] << 8 | tmd[0x1DD];
    }
    free(tmd);
    return v;
}

static u8* load(const char* path, u32* size)
{
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8* d = (n > 0 && n < 8 * 1024 * 1024) ? memalign(32, ((u32) n + 31) & ~31u) : NULL;
    if (d != NULL && fread(d, 1, (size_t) n, f) != (size_t) n) {
        free(d);
        d = NULL;
    }
    fclose(f);
    *size = (u32) n;
    return d;
}

/* a 32-aligned copy (ES's buffers) */
static u8* copy32(const u8* src, u32 n)
{
    u8* d = memalign(32, (n + 31) & ~31u);
    if (d != NULL) {
        memcpy(d, src, n);
    }
    return d;
}

static int install(const u8* wad, u32 wad_size)
{
    u32 hsz = be32(wad), cert_len = be32(wad + 8), crl_len = be32(wad + 12), tik_len = be32(wad + 16),
        tmd_len = be32(wad + 20);
    u32 cert_at = align64(hsz), tik_at = cert_at + align64(cert_len) + align64(crl_len);
    u32 tmd_at = tik_at + align64(tik_len), data_at = tmd_at + align64(tmd_len);
    if (data_at > wad_size || tmd_len < 0x1E4) {
        so_log("channel: the WAD is not whole (%u bytes)", (unsigned) wad_size);
        return -1;
    }
    u8 *cert = copy32(wad + cert_at, cert_len), *tik = copy32(wad + tik_at, tik_len),
       *tmd = copy32(wad + tmd_at, tmd_len);
    int rc = -1, started = 0;
    if (cert == NULL || tik == NULL || tmd == NULL) {
        goto out;
    }
    rc = ES_AddTicket((signed_blob*) tik, tik_len, (signed_blob*) cert, cert_len, NULL, 0);
    if (rc < 0) {
        so_log("channel: the ticket was refused (%d)", rc);
        goto out;
    }
    rc = ES_AddTitleStart((signed_blob*) tmd, tmd_len, (signed_blob*) cert, cert_len, NULL, 0);
    if (rc < 0) {
        so_log("channel: the title was refused (%d)", rc);
        goto out;
    }
    started = 1;
    u32 n = tmd[0x1DE] << 8 | tmd[0x1DF], at = data_at;
    for (u32 i = 0; i < n; i++) {
        const u8* rec = tmd + 0x1E4 + 36 * i;
        u32 cid = be32(rec);
        u32 size = be32(rec + 12); /* (the high word of the 64-bit size is 0 here) */
        u32 enc = (size + 15) & ~15u;
        if (at + enc > wad_size) {
            so_log("channel: content %u is cut short", (unsigned) i);
            rc = -1;
            goto out;
        }
        s32 cfd = ES_AddContentStart(CHANNEL_TID, cid);
        if (cfd < 0) {
            so_log("channel: content %u refused at its start (%d)", (unsigned) i, (int) cfd);
            rc = cfd;
            goto out;
        }
        u8* chunk = memalign(32, 0x8000);
        for (u32 done = 0; chunk != NULL && done < enc; done += 0x8000) {
            u32 k = enc - done < 0x8000 ? enc - done : 0x8000;
            memcpy(chunk, wad + at + done, k);
            rc = ES_AddContentData(cfd, chunk, k);
            if (rc < 0) {
                break;
            }
        }
        free(chunk);
        if (rc < 0) {
            so_log("channel: content %u refused (%d)", (unsigned) i, rc);
            goto out;
        }
        rc = ES_AddContentFinish(cfd);
        if (rc < 0) {
            so_log("channel: content %u not finished (%d)", (unsigned) i, rc);
            goto out;
        }
        at += align64(enc);
    }
    rc = ES_AddTitleFinish();
    if (rc < 0) {
        so_log("channel: the install not finished (%d)", rc);
        goto out;
    }
    started = 0;
    rc = 0;
out:
    if (started) {
        ES_AddTitleCancel(); /* a refused step changes nothing */
    }
    free(cert);
    free(tik);
    free(tmd);
    return rc;
}

void launcher_channel_ensure(int enabled)
{
    static int done;
    if (done) {
        return;
    }
    done = 1;
    if (!enabled) {
        so_log("channel: Settings > Wii Menu channel is off");
        return;
    }
    char path[128];
    snprintf(path, sizeof(path), "%s/channel.wad", LAUNCHER_DIR);
    u32 size = 0;
    u8* wad = load(path, &size);
    if (wad == NULL) {
        so_log("channel: no %s", path);
        return;
    }
    u32 tmd_at = align64(be32(wad)) + align64(be32(wad + 8)) + align64(be32(wad + 12)) + align64(be32(wad + 16));
    if (tmd_at + 0x1E0 > size) {
        so_log("channel: %s is not a WAD", path);
        free(wad);
        return;
    }
    int want = wad[tmd_at + 0x1DC] << 8 | wad[tmd_at + 0x1DD];
    int have = installed_version();
    if (have >= want) {
        so_log("channel: on the Wii Menu (version %d)", have);
        free(wad);
        return;
    }
    u32 views = 0;
    u64 ios = 0x0000000100000000ULL | be32(wad + tmd_at + 0x188);
    if (ES_GetNumTicketViews(ios, &views) < 0 || views == 0) {
        so_log("channel: IOS%u is not on this Wii, the Wii Menu could not start it", (unsigned) ios);
        free(wad);
        return;
    }
    int patched = patch_signature_checks();
    so_log("channel: installing version %d (the Wii has %d; IOS checks patched: %d)", want, have, patched);
    int rc = install(wad, size);
    free(wad);
    if (rc == 0) {
        so_log("channel: installed: version %d is on the Wii Menu", installed_version());
    }
}
