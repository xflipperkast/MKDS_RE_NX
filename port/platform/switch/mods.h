#pragma once

#include <stdbool.h>

#define SWITCH_MOD_NAME_SIZE 256
#define SWITCH_MOD_STATUS_SIZE 112
#define SWITCH_MOD_PATH_SIZE 512
#define SWITCH_MOD_TEMP_ROM "Mods/.game.nds.tmp"

typedef struct SwitchMods {
    char (*files)[SWITCH_MOD_NAME_SIZE];
    int count;
    char status[SWITCH_MOD_STATUS_SIZE];
    bool ctgp_nitro_110;
} SwitchMods;

bool switch_mod_name_valid(const char *name);
void switch_mod_scan(SwitchMods *mods, const char *directory);
const char *switch_mod_prepare(const char *directory, const char *name, bool *ctgp_nitro_110);
