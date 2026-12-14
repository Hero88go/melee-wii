/* Is a modded stage file the original stage with another look?
 * (stage_check.c) */
#ifndef MELEE_WII_STAGE_CHECK_H
#define MELEE_WII_STAGE_CHECK_H

/* The songs of one of the stage's rows, where the modded file has others:
 * the original's bytes, and where they go in the modded file */
#define STAGE_PATCH_BYTES 20
typedef struct StagePatch {
    unsigned int offset;
    unsigned char bytes[STAGE_PATCH_BYTES];
} StagePatch;

/* 0 when `modded` is `original` with another look (then *patch_count
 * patches, at most patch_max); -1 when not, with *why saying what differs.
 * Both are whole files in memory. */
int stage_check(const unsigned char* original, unsigned int original_size, const unsigned char* modded,
                unsigned int modded_size, StagePatch* patches, int patch_max, int* patch_count, const char** why);

/* A joint's place (rotation, scale, position), the original's, at `offset`
 * in a costume's file */
#define COSTUME_FIX_BYTES 0x24
typedef struct CostumeFix {
    unsigned int offset;
    unsigned char bytes[COSTUME_FIX_BYTES];
} CostumeFix;

/* The same for a fighter's costume file. Its joints must have as many meshes
 * as the original's (the game shows and hides a fighter's meshes by their
 * places in each joint's list). A joint's place may differ: the original's
 * are returned (at most fix_max), to be put over the file's as it is read,
 * so that its skeleton is the original's. */
int costume_check(const unsigned char* original, unsigned int original_size, const unsigned char* modded,
                  unsigned int modded_size, CostumeFix* fixes, int fix_max, int* fix_count, const char** why);

#endif
