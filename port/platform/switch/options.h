#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "mods.h"
#include "controls.h"
#include "switch_controls.h"
#include "switch_local.h"

#define MKDS_SWITCH_DIR "sdmc:/switch/MKDS_RE_NX"
const char *switch_data_dir(void);

enum SwitchOption {
    OPTION_RESOLUTION, OPTION_LAYOUT, OPTION_SOLO_WIDESCREEN, OPTION_FIRST_PERSON, OPTION_SOLO_RACE_HUD,
    OPTION_RACE_TIMER, OPTION_SMALL_RACE_TIMER, OPTION_SPEEDOMETER, OPTION_RANK_LIST,
    OPTION_SCREEN_GAP, OPTION_SWAP_SCREENS, OPTION_FILTER,
    OPTION_LOCAL_RESOLUTION, OPTION_KART_BOUNCE,
    OPTION_VOLUME, OPTION_MUSIC, OPTION_EFFECTS, OPTION_LOCAL_EFFECTS,
    OPTION_FPS, OPTION_FPS_POSITION, OPTION_MINIMAP, OPTION_AUTO_ACCEL, OPTION_SWAP_SHOULDERS,
    OPTION_COMPLETE, OPTION_TURBO, OPTION_ALWAYS_TURBO, OPTION_STAR, OPTION_OFFROAD, OPTION_MINI_TURBO, OPTION_NO_SPIN,
    OPTION_NO_SHRINK, OPTION_NO_INK, OPTION_SPEED, OPTION_MOON_JUMP, OPTION_FAST_RESPAWN,
    OPTION_PERFECT_START, OPTION_GHOST_TRAFFIC, OPTION_LAP_COUNT,
    OPTION_MUSHROOMS, OPTION_FAST_ROULETTE, OPTION_ITEM_OVERRIDE, OPTION_REFILL_ITEM, OPTION_RAPID_FIRE,
    OPTION_NO_CPU_ITEMS, OPTION_CPU_ITEM_OVERRIDE, OPTION_MEGA_BOMBS, OPTION_SHORT_FUSE, OPTION_FAST_BLUE_SHELL,
    OPTION_BLUE_SHELL_SHIELD, OPTION_LONG_BOO, OPTION_LONG_BULLET_BILL,
    OPTION_PLAYER_SIZE, OPTION_CPU_SIZE, OPTION_GHOST_RACERS, OPTION_COUNT, OPTION_MOD_SELECT
};

enum SwitchLayout {
    LAYOUT_STACKED, LAYOUT_SIDE_BY_SIDE, LAYOUT_LARGE_TOP, LAYOUT_LARGE_BOTTOM,
    LAYOUT_TOP_ONLY, LAYOUT_BOTTOM_ONLY, LAYOUT_BOTTOM_INSET, LAYOUT_TOP_INSET, LAYOUT_COUNT
};

enum SwitchMinimapMode { MINIMAP_CENTER, MINIMAP_HOLD, MINIMAP_ALWAYS, MINIMAP_HIDDEN, MINIMAP_HOLD_OR_PIN };
enum { SWITCH_MULTIPLAYER_SCALE_MAX = 4, SWITCH_SOLO_SCALE_MAX = 8 };

typedef struct SwitchOptions {
    int value[OPTION_COUNT];
    char active_mod[SWITCH_MOD_NAME_SIZE];
    SwitchBindings bindings;
} SwitchOptions;

typedef struct OptionMenu {
    bool open, dirty;
    int page, row;
    enum SwitchController controller;
    bool binding, binding_armed, binding_conflict;
    uint64_t captured_chord;
} OptionMenu;

void switch_options_load(SwitchOptions *options);
bool switch_options_save(const SwitchOptions *options);
void switch_option_adjust(SwitchOptions *options, enum SwitchOption option, int direction, bool multiplayer);
void switch_screen_layout(int mode, int width, int height, int rectangles[8]);
void switch_display_layout(const SwitchOptions *options, int width, int height, int rectangles[8]);
void switch_local_layout(unsigned players, bool race_grid, bool player_panels, int width, int height,
                         int rectangles[SWITCH_MAX_LOCAL_PLAYERS][8]);
void switch_show_bottom_in_view(int rectangles[8]);
void switch_show_race_panel(int rectangles[8], bool pause_buttons);

bool switch_overlay_init(void);
void switch_overlay_quit(void);
enum SwitchOption switch_menu_input(OptionMenu *menu, SwitchOptions *options, uint64_t down, uint64_t button_input,
                                    enum SwitchController controller, int mod_count, bool multiplayer);
struct FrameSnapshot;
void switch_overlay_draw(const OptionMenu *menu, const SwitchOptions *options, const SwitchMods *mods,
                         const char *mod_notice, int width, int height, int fps,
                         int controllers_ready, bool lan_unavailable, bool splash, bool race_grid, unsigned race_hud,
                         const struct FrameSnapshot *const frames[], unsigned players, const int screens[][8]);
