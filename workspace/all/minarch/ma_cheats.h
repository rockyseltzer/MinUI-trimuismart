// ma_cheats: cheat file loading for minarch (implemented in ma_cheats.c).

#ifndef MA_CHEATS_H
#define MA_CHEATS_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "defines.h"

#define CHEAT_MAX_PATHS 48

struct Cheat
{
    char *name;
    char *info;
    int32_t enabled;
    char *code;
};

struct Cheats
{
    int32_t enabled;
    size_t count;
    struct Cheat *cheats;
};

struct CheatContext
{
    const char *cheats_dir;
    const char *extensions;
    const char *name;
    const char *alt_name;
    const char *alias;
};

extern struct Cheats cheatcodes;

void Cheats_free(void);
bool Cheats_load(const struct CheatContext *ctx);

#endif
