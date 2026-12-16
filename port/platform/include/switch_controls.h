#pragma once

// Host-only settings are separate from the DS button state.
#define SWITCH_CHEAT_TURBO (1u << 0)
#define SWITCH_CHEAT_MUSHROOMS (1u << 1)
#define SWITCH_CHEAT_STAR (1u << 2)
#define SWITCH_CHEAT_OFFROAD (1u << 3)
#define SWITCH_CHEAT_MINI_TURBO (1u << 4)
#define SWITCH_CHEAT_NO_SPIN (1u << 5)
#define SWITCH_CHEAT_NO_SHRINK (1u << 6)
#define SWITCH_CHEAT_NO_INK (1u << 7)
#define SWITCH_CHEAT_FAST_ROULETTE (1u << 8)
#define SWITCH_CHEAT_ITEM_OVERRIDE (1u << 9)
#define SWITCH_CHEAT_REFILL_ITEM (1u << 10)
#define SWITCH_CHEAT_SPEED (1u << 11)
#define SWITCH_CHEAT_MOON_JUMP (1u << 12)
#define SWITCH_CHEAT_FAST_RESPAWN (1u << 13)
#define SWITCH_CHEAT_PERFECT_START (1u << 14)
#define SWITCH_CHEAT_GHOST_TRAFFIC (1u << 15)
#define SWITCH_CHEAT_NO_CPU_ITEMS (1u << 16)
#define SWITCH_CHEAT_RAPID_FIRE (1u << 17)
#define SWITCH_CHEAT_CPU_ITEM_OVERRIDE (1u << 18)
#define SWITCH_CHEAT_MEGA_BOMBS (1u << 19)
#define SWITCH_CHEAT_SHORT_FUSE (1u << 20)
#define SWITCH_CHEAT_FAST_BLUE_SHELL (1u << 21)
#define SWITCH_CHEAT_BLUE_SHELL_SHIELD (1u << 22)
#define SWITCH_CHEAT_LONG_BOO (1u << 23)
#define SWITCH_CHEAT_LONG_BULLET_BILL (1u << 24)
#define SWITCH_CHEAT_KART_SIZE (1u << 25)
#define SWITCH_CHEAT_GHOST_RACERS (1u << 26)
#define SWITCH_CHEAT_COMPLETE (1u << 27)
#define SWITCH_SHY_GUY_X 112
#define SWITCH_SHY_GUY_Y 157
#define SWITCH_SHY_GUY_SIZE 32
#define SWITCH_SHY_GUY_PORTRAIT_SIZE 40
enum { SWITCH_SHY_GUY_UNAVAILABLE, SWITCH_SHY_GUY_AVAILABLE, SWITCH_SHY_GUY_SELECTED, SWITCH_SHY_GUY_PREVIEW };

typedef struct SwitchShyGuyPortrait {
    unsigned char tiles[SWITCH_SHY_GUY_PORTRAIT_SIZE * SWITCH_SHY_GUY_PORTRAIT_SIZE / 2];
    unsigned short colors[16];
} SwitchShyGuyPortrait;

enum { SWITCH_CTGP_ICON_COUNT = 8 };
typedef struct SwitchCtgpIconPalette {
    unsigned short colors[16];
    unsigned short slot;
} SwitchCtgpIconPalette;
#define SWITCH_MAX_SPEED_PERCENT 400
#define SWITCH_MAX_CHEAT_LAPS 5
#define SWITCH_ITEM_CHOICES 18
#define SWITCH_MAP_SOLO_HUD 0x1000u
#define SWITCH_MAP_NEARBY 0x4000u
#define SWITCH_MAP_FULL 0x8000u
#define SWITCH_MAP_MASK (SWITCH_MAP_NEARBY | SWITCH_MAP_FULL)
#define SWITCH_MAP_CENTER SWITCH_MAP_MASK

// Regions copied from the bottom screen into a single race view.
enum {
    SWITCH_HUD_MAP = 1,
    SWITCH_HUD_RANK_LIST = 2,
    SWITCH_HUD_TIMER = 4,
    SWITCH_HUD_SMALL_TIMER = 8,
};

// Vertical anchors in DS pixels, shared by the lap counter and the Switch race readouts.
enum { SWITCH_LAP_Y = 16, SWITCH_LAP_TWO_PLAYER_BOTTOM_Y = 168, SWITCH_LAP_FOUR_PLAYER_Y = 134 };
#define SWITCH_LAP_LEFT_X 78

#define SWITCH_SMALL_RACE_HUD_SCALE 0.54f
enum { SWITCH_SPEEDOMETER_WIDTH = 43, SWITCH_SPEEDOMETER_HEIGHT = 16 };
typedef struct SwitchSpeedometer {
    unsigned short pixels[SWITCH_SPEEDOMETER_HEIGHT][SWITCH_SPEEDOMETER_WIDTH];
} SwitchSpeedometer;

#define SWITCH_SND_MUSIC_SEQUENCE 0x100u

#ifdef PORT_SWITCH
#include <stdbool.h>

extern unsigned int g_switch_cheat_input;
bool port_switch_complete_menu(void);
extern unsigned int g_switch_map_input;
extern bool g_switch_kart_bounce, g_switch_first_person;
bool port_switch_first_person_kart(int kart_index);
extern SwitchCtgpIconPalette g_switch_ctgp_icon_palettes[SWITCH_CTGP_ICON_COUNT];
extern unsigned char g_switch_item_override, g_switch_refill_item, g_switch_cpu_item_override;
extern unsigned short g_switch_speed_percent;
extern unsigned char g_switch_lap_count;
extern unsigned char g_switch_player_size_percent, g_switch_cpu_size_percent;
int port_switch_race_cheat_allowed(unsigned int flag, int kart_index);
int port_switch_race_cheat(unsigned int flag, int kart_index);
#endif
