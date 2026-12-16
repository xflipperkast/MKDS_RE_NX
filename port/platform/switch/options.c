#include "options.h"
#include "hostapi.h"
#include "switch_controls.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <switch.h>

#define LEGACY_SWITCH_DIR "sdmc:/switch/mkds-native"

const char *switch_data_dir(void) {
    if (access(MKDS_SWITCH_DIR "/mkds.nds", F_OK) != 0 && access(LEGACY_SWITCH_DIR "/mkds.nds", F_OK) == 0) {
        return LEGACY_SWITCH_DIR;
    }
    return MKDS_SWITCH_DIR;
}

static const struct { const char *key; int min, max; } ranges[OPTION_COUNT] = {
    [OPTION_RESOLUTION] = {"resolution", 1, SWITCH_SOLO_SCALE_MAX},
    [OPTION_LAYOUT] = {"layout", 0, LAYOUT_COUNT - 1},
    [OPTION_SOLO_WIDESCREEN] = {"solo_widescreen", 0, 1},
    [OPTION_SOLO_RACE_HUD] = {"solo_race_hud", 0, 1},
    [OPTION_RACE_TIMER] = {"race_timer", 0, 1},
    [OPTION_SMALL_RACE_TIMER] = {"small_race_timer", 0, 1},
    [OPTION_SPEEDOMETER] = {"speedometer", 0, 1},
    [OPTION_RANK_LIST] = {"rank_list", 0, 1},
    [OPTION_SCREEN_GAP] = {"screen_gap", 0, 4},
    [OPTION_SWAP_SCREENS] = {"swap_screens", 0, 1},
    [OPTION_FILTER] = {"smooth_textures", 0, 1},
    [OPTION_LOCAL_RESOLUTION] = {"local_resolution", 0, SWITCH_MULTIPLAYER_SCALE_MAX},
    [OPTION_KART_BOUNCE] = {"kart_bounce", 0, 1},
    [OPTION_FIRST_PERSON] = {"first_person", 0, 1},
    [OPTION_FPS] = {"show_fps", 0, 1},
    [OPTION_FPS_POSITION] = {"fps_position", 0, 3},
    [OPTION_VOLUME] = {"volume", 0, 100},
    [OPTION_MUSIC] = {"music_volume", 0, 100},
    [OPTION_EFFECTS] = {"effects_volume", 0, 100},
    [OPTION_LOCAL_EFFECTS] = {"local_effects_volume", 0, 100},
    [OPTION_MINIMAP] = {"four_player_minimap", MINIMAP_CENTER, MINIMAP_HOLD_OR_PIN},
    [OPTION_AUTO_ACCEL] = {"auto_accelerate", 0, 1},
    [OPTION_SWAP_SHOULDERS] = {"swap_item_drift", 0, 1},
    [OPTION_COMPLETE] = {"complete_100", 0, 1},
    [OPTION_TURBO] = {"turbo_button", 0, 1},
    [OPTION_ALWAYS_TURBO] = {"always_turbo", 0, 1},
    [OPTION_STAR] = {"permanent_star", 0, 1},
    [OPTION_OFFROAD] = {"no_offroad_slowdown", 0, 1},
    [OPTION_MINI_TURBO] = {"instant_mini_turbo", 0, 1},
    [OPTION_NO_SPIN] = {"no_spinouts", 0, 1},
    [OPTION_NO_SHRINK] = {"no_lightning_shrink", 0, 1},
    [OPTION_NO_INK] = {"no_blooper_ink", 0, 1},
    [OPTION_SPEED] = {"top_speed_percent", 100, SWITCH_MAX_SPEED_PERCENT},
    [OPTION_MOON_JUMP] = {"moon_jump", 0, 1},
    [OPTION_FAST_RESPAWN] = {"fast_respawn", 0, 1},
    [OPTION_PERFECT_START] = {"perfect_start", 0, 1},
    [OPTION_GHOST_TRAFFIC] = {"ghost_traffic", 0, 1},
    [OPTION_LAP_COUNT] = {"vs_lap_count", 0, SWITCH_MAX_CHEAT_LAPS},
    [OPTION_MUSHROOMS] = {"infinite_mushrooms", 0, 1},
    [OPTION_FAST_ROULETTE] = {"instant_roulette", 0, 1},
    [OPTION_ITEM_OVERRIDE] = {"item_box_override", 0, SWITCH_ITEM_CHOICES - 1},
    [OPTION_REFILL_ITEM] = {"refill_item", 0, SWITCH_ITEM_CHOICES - 1},
    [OPTION_RAPID_FIRE] = {"rapid_fire", 0, 1},
    [OPTION_NO_CPU_ITEMS] = {"no_cpu_items", 0, 1},
    [OPTION_CPU_ITEM_OVERRIDE] = {"cpu_item_override", 0, SWITCH_ITEM_CHOICES - 1},
    [OPTION_MEGA_BOMBS] = {"mega_bobombs", 0, 1},
    [OPTION_SHORT_FUSE] = {"short_bobomb_fuse", 0, 1},
    [OPTION_FAST_BLUE_SHELL] = {"fast_blue_shells", 0, 1},
    [OPTION_BLUE_SHELL_SHIELD] = {"blue_shell_shield", 0, 1},
    [OPTION_LONG_BOO] = {"long_boo", 0, 1},
    [OPTION_LONG_BULLET_BILL] = {"long_bullet_bill", 0, 1},
    [OPTION_PLAYER_SIZE] = {"player_size_percent", 50, 200},
    [OPTION_CPU_SIZE] = {"cpu_size_percent", 50, 200},
    [OPTION_GHOST_RACERS] = {"ghost_racers", 0, 1},
};

static bool read_value(const char *text, int min, int max, int *out) {
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno || end == text || value < min || value > max) return false;
    end += strspn(end, " \t\r\n");
    if (*end) return false;
    *out = (int) value;
    return true;
}

static void read_resolution(const char *text, int *out, bool split_screen) {
    int scale;
    if (!read_value(text, split_screen ? 0 : 1, SWITCH_SOLO_SCALE_MAX, &scale)) return;
    if (scale > SWITCH_MULTIPLAYER_SCALE_MAX && (split_screen || scale != SWITCH_SOLO_SCALE_MAX)) {
        scale = SWITCH_MULTIPLAYER_SCALE_MAX;
    }
    *out = scale;
}

static void read_binding(SwitchBindings *bindings, const char *key, const char *value) {
    char name[64];
    for (int controller = 0; controller < CONTROLLER_COUNT; controller++) {
        for (int control = 0; control < CONTROL_COUNT; control++) {
            snprintf(name, sizeof(name), "bind_%s_%s", switch_controller_keys[controller], switch_control_keys[control]);
            if (strcmp(name, key)) continue;
            char *end;
            errno = 0;
            uint64_t bits = strtoull(value, &end, 16);
            if (!errno && end != value && !end[strspn(end, " \t\r\n")] &&
                ((bits == SWITCH_BINDING_UNBOUND && control != CONTROL_SETTINGS) ||
                 !(bits & ~switch_bindable_buttons(controller)))) bindings->chord[controller][control] = bits;
            return;
        }
    }
}

void switch_options_load(SwitchOptions *options) {
    *options = (SwitchOptions) {.value = {[OPTION_RESOLUTION] = 1, [OPTION_FPS] = 1, [OPTION_VOLUME] = 100,
        [OPTION_MUSIC] = 100, [OPTION_EFFECTS] = 100, [OPTION_LOCAL_EFFECTS] = 50,
        [OPTION_SCREEN_GAP] = 1, [OPTION_SPEED] = 100,
        [OPTION_RACE_TIMER] = 1, [OPTION_SPEEDOMETER] = 1, [OPTION_RANK_LIST] = 1,
        [OPTION_PLAYER_SIZE] = 100, [OPTION_CPU_SIZE] = 100}};
    char line[SWITCH_MOD_NAME_SIZE + 16];
    char path[128];
    const char *directory = switch_data_dir();
    snprintf(path, sizeof(path), "%s/resolution.txt", directory);
    FILE *f = fopen(path, "r");
    if (f) {
        if (fgets(line, sizeof(line), f)) {
            read_resolution(line, &options->value[OPTION_RESOLUTION], false);
        }
        fclose(f);
    }
    snprintf(path, sizeof(path), "%s/settings.ini", directory);
    f = fopen(path, "r");
    if (!f) {
        snprintf(path, sizeof(path), "%s/settings.ini.previous", directory);
        f = fopen(path, "r");
    }
    if (!f) return;
    int legacy_shortcut = 0;
    while (fgets(line, sizeof(line), f)) {
        size_t length = strcspn(line, "\r\n");
        if (!line[length] && !feof(f)) {
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            continue;
        }
        char *value = strchr(line, '=');
        if (!value) continue;
        *value++ = '\0';
        if (!strncmp(line, "bind_", 5)) {
            read_binding(&options->bindings, line, value);
            continue;
        }
        if (!strcmp(line, "settings_shortcut")) {
            read_value(value, 0, 3, &legacy_shortcut);
            continue;
        }
        if (!strcmp(line, "active_mod")) {
            value[strcspn(value, "\r\n")] = '\0';
            if (switch_mod_name_valid(value) || !*value) strcpy(options->active_mod, value);
            continue;
        }
        for (int i = 0; i < OPTION_COUNT; i++) {
            if (strcmp(line, ranges[i].key) == 0) {
                if (i == OPTION_RESOLUTION || i == OPTION_LOCAL_RESOLUTION) {
                    read_resolution(value, &options->value[i], i == OPTION_LOCAL_RESOLUTION);
                } else {
                    read_value(value, ranges[i].min, ranges[i].max, &options->value[i]);
                }
                break;
            }
        }
    }
    fclose(f);
    static const uint64_t legacy_chords[] = {
        0, HidNpadButton_Minus | HidNpadButton_StickR, HidNpadButton_Minus | HidNpadButton_X,
        HidNpadButton_Plus | HidNpadButton_Minus,
    };
    if (!options->bindings.chord[CONTROLLER_FULL][CONTROL_SETTINGS]) {
        options->bindings.chord[CONTROLLER_FULL][CONTROL_SETTINGS] = legacy_chords[legacy_shortcut];
    }
}

bool switch_options_save(const SwitchOptions *options) {
    char data[1536 + SWITCH_MOD_NAME_SIZE + CONTROLLER_COUNT * CONTROL_COUNT * 64];
    size_t written = 0;
    for (int i = 0; i < OPTION_COUNT; i++) {
        int n = snprintf(data + written, sizeof(data) - written, "%s=%d\n", ranges[i].key, options->value[i]);
        if (n < 0 || (size_t) n >= sizeof(data) - written) return false;
        written += n;
    }
    for (int controller = 0; controller < CONTROLLER_COUNT; controller++) {
        for (int control = 0; control < CONTROL_COUNT; control++) {
            uint64_t chord = options->bindings.chord[controller][control];
            if (!chord) continue;
            int n = snprintf(data + written, sizeof(data) - written, "bind_%s_%s=%llx\n",
                             switch_controller_keys[controller], switch_control_keys[control], (unsigned long long) chord);
            if (n < 0 || (size_t) n >= sizeof(data) - written) return false;
            written += n;
        }
    }
    int n = snprintf(data + written, sizeof(data) - written, "active_mod=%s\n", options->active_mod);
    if (n < 0 || (size_t) n >= sizeof(data) - written) return false;
    written += n;
    char path[128];
    snprintf(path, sizeof(path), "%s/settings.ini", switch_data_dir());
    return host_write_file(path, data, (uint32_t) written);
}

static void fit_screen(int r[4], int x, int y, int w, int h) {
    int screen_h = h < w * 3 / 4 ? h : w * 3 / 4;
    int screen_w = screen_h * 4 / 3;
    r[0] = x + (w - screen_w) / 2;
    r[1] = y + (h - screen_h) / 2;
    r[2] = screen_w;
    r[3] = screen_h;
}

void switch_show_bottom_in_view(int rectangles[8]) {
    fit_screen(rectangles + 4, rectangles[0], rectangles[1], rectangles[2], rectangles[3]);
    memset(rectangles, 0, 4 * sizeof(*rectangles));
}

void switch_show_race_panel(int rectangles[8], bool pause_buttons) {
    int *panel = rectangles + 4;
    if (pause_buttons) {
        int top = rectangles[3] * 58 / 100;
        fit_screen(panel, rectangles[0], rectangles[1] + top, rectangles[2], rectangles[3] * 40 / 100);
        return;
    }
    int inset = rectangles[3] / 40;
    int width = rectangles[2] / 2 - inset;
    int height = rectangles[3] * 2 / 3;
    fit_screen(panel, 0, 0, width, height);
    panel[0] = rectangles[0] + rectangles[2] - panel[2] - inset;
    panel[1] = rectangles[1] + (rectangles[3] - panel[3]) / 2;
}

static void display_layout(int mode, int gap, int width, int height, int rectangles[8]) {
    memset(rectangles, 0, 8 * sizeof(*rectangles));
    if (mode == LAYOUT_TOP_ONLY || mode == LAYOUT_BOTTOM_ONLY) {
        fit_screen(rectangles + (mode == LAYOUT_BOTTOM_ONLY ? 4 : 0), 0, 0, width, height);
        return;
    }
    if (mode == LAYOUT_BOTTOM_INSET || mode == LAYOUT_TOP_INSET) {
        int *main_screen = rectangles + (mode == LAYOUT_TOP_INSET ? 4 : 0);
        int *inset = rectangles + (mode == LAYOUT_TOP_INSET ? 0 : 4);
        fit_screen(main_screen, 0, 0, width, height);
        int inset_width = main_screen[2] / 3;
        int inset_height = inset_width * 3 / 4;
        fit_screen(inset, main_screen[0] + main_screen[2] - inset_width - gap,
                   main_screen[1] + main_screen[3] - inset_height - gap, inset_width, inset_height);
        return;
    }
    if (mode == LAYOUT_STACKED) {
        int split = (height - gap) / 2;
        fit_screen(rectangles, 0, 0, width, split);
        fit_screen(rectangles + 4, 0, split + gap, width, height - split - gap);
        return;
    }
    int split = mode == LAYOUT_SIDE_BY_SIDE ? width / 2 : width * 2 / 3;
    int *large = mode == LAYOUT_LARGE_BOTTOM ? rectangles + 4 : rectangles;
    int *small = mode == LAYOUT_LARGE_BOTTOM ? rectangles : rectangles + 4;
    fit_screen(large, gap, 0, split - 2 * gap, height);
    fit_screen(small, split, 0, width - split - gap, height);
}

void switch_screen_layout(int mode, int width, int height, int rectangles[8]) {
    int gap = mode == LAYOUT_STACKED || mode == LAYOUT_SIDE_BY_SIDE ? 0 : width / 100;
    display_layout(mode, gap, width, height, rectangles);
}

void switch_display_layout(const SwitchOptions *options, int width, int height, int rectangles[8]) {
    int mode = options->value[OPTION_LAYOUT];
    static const int gaps[] = {0, 0, 12, 24, 40};
    int setting = options->value[OPTION_SCREEN_GAP];
    if (setting == 1) switch_screen_layout(mode, width, height, rectangles);
    else display_layout(mode, gaps[setting] * width / 1280, width, height, rectangles);
    if (options->value[OPTION_SWAP_SCREENS]) {
        int top[4];
        memcpy(top, rectangles, sizeof(top));
        memcpy(rectangles, rectangles + 4, sizeof(top));
        memcpy(rectangles + 4, top, sizeof(top));
    }
}

void switch_local_layout(unsigned players, bool race_grid, bool player_panels, int width, int height,
                         int rectangles[SWITCH_MAX_LOCAL_PLAYERS][8]) {
    if (players == 2) {
        if (race_grid) {
            int split = width / 2, top = height / 2, gap = height / 90;
            if (player_panels) {
                const int left[8] = {0, 0, split, top};
                const int right[8] = {split, 0, width - split, top};
                memcpy(rectangles[0], left, sizeof(left));
                memcpy(rectangles[1], right, sizeof(right));
                fit_screen(rectangles[0] + 4, 0, top + gap, split, height - top - 2 * gap);
                fit_screen(rectangles[1] + 4, split, top + gap, width - split, height - top - 2 * gap);
            } else {
                const int upper[8] = {0, 0, width, top - 1};
                const int lower[8] = {0, top + 1, width, height - top - 1};
                memcpy(rectangles[0], upper, sizeof(upper));
                memcpy(rectangles[1], lower, sizeof(lower));
            }
            return;
        }
        for (unsigned player = 0; player < players; player++) {
            switch_screen_layout(0, width / 2, height, rectangles[player]);
            rectangles[player][0] += player * (width / 2);
            rectangles[player][4] += player * (width / 2);
        }
        return;
    }
    int grid[4];
    fit_screen(grid, 0, 0, width, height);
    int gap = grid[3] / 90;
    int pane_w = (grid[2] - gap) / 2;
    int pane_h = (grid[3] - gap) / 2;
    int wide_w = (width - gap) / 2;
    if (wide_w > pane_h * 16 / 9) wide_w = pane_h * 16 / 9;
    int wide_left = (width - 2 * wide_w - gap) / 2;
    for (unsigned player = 0; player < players; player++) {
        int x = grid[0] + (player % 2) * (pane_w + gap);
        int y = grid[1] + (player / 2) * (pane_h + gap);
        int *pane = rectangles[player];
        if (race_grid) {
            const int view[8] = {wide_left + (int) (player % 2) * (wide_w + gap), y, wide_w, pane_h};
            memcpy(pane, view, sizeof(view));
        } else {
            switch_screen_layout(0, pane_w, pane_h, pane);
            pane[0] += x;
            pane[1] += y;
            pane[4] += x;
            pane[5] += y;
        }
    }
    if (race_grid && players == SWITCH_SHARED_MAP_PLAYERS) {
        fit_screen(rectangles[0] + 4, grid[0] + pane_w + gap, grid[1] + pane_h + gap, pane_w, pane_h);
    }
}

void switch_option_adjust(SwitchOptions *options, enum SwitchOption option, int direction, bool multiplayer) {
    int min = ranges[option].min, max = ranges[option].max;
    bool percent = (option >= OPTION_VOLUME && option <= OPTION_LOCAL_EFFECTS) || option == OPTION_SPEED ||
                   option == OPTION_PLAYER_SIZE || option == OPTION_CPU_SIZE;
    int current = options->value[option];
    if (option == OPTION_RESOLUTION && multiplayer) {
        max = SWITCH_MULTIPLAYER_SCALE_MAX;
        if (current > max) current = max;
    }
    int value = current + direction * (percent ? 10 : 1);
    if (option == OPTION_RESOLUTION && !multiplayer &&
        value > SWITCH_MULTIPLAYER_SCALE_MAX && value < SWITCH_SOLO_SCALE_MAX) {
        value = direction > 0 ? SWITCH_SOLO_SCALE_MAX : SWITCH_MULTIPLAYER_SCALE_MAX;
    }
    if (percent) {
        if (value < min) value = min;
        if (value > max) value = max;
    } else {
        if (value < min) value = max;
        if (value > max) value = min;
    }
    options->value[option] = value;
}
