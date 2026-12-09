#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CTGP_ROM_MARKER 0x50475443u

typedef struct {
    uint32_t marker;
    uint32_t offset;
    uint32_t size;
} CtgpRomTrailer;

#ifdef PORT_SWITCH
enum { CTGP_RACE_CUP_COUNT = 18, CTGP_RACE_TRACK_COUNT = CTGP_RACE_CUP_COUNT * 4 };
extern bool g_ctgp_alt_skin;
extern bool g_ctgp_battle_stages;
extern int g_ctgp_cup_page, g_ctgp_active_cup, g_ctgp_active_slot;
bool ctgp_local_group(void);
void ctgp_sync_local_skins(void);
bool ctgp_race_skin(unsigned entry);
extern const uint8_t g_ctgp_portrait_tile_by_character[12];
void ctgp_cache_alt_portraits(const uint8_t *tiles, const uint8_t *palettes);
bool ctgp_race_portrait(unsigned entry, unsigned character, const uint8_t **tiles, const uint16_t **palette);
bool ctgp_mount_skins(void);
void ctgp_skin_path(char path[96], unsigned character, const char *suffix);
int ctgp_display_cup(unsigned slot);
unsigned ctgp_cup_course(unsigned cup, unsigned track);
unsigned ctgp_proxy_course(unsigned track);
int ctgp_proxy_track(unsigned course);
unsigned ctgp_race_course(unsigned course);
int ctgp_course_message(unsigned course);
const uint16_t *ctgp_course_name(unsigned cup, unsigned track);
void ctgp_set_rom_data(const uint8_t *rom, uint32_t size);
bool ctgp_minimap_bounds(unsigned course, bool overview, int16_t bounds[4]);
const uint8_t *ctgp_sound_archive_path(void);
int ctgp_course_music(unsigned course);
#endif
