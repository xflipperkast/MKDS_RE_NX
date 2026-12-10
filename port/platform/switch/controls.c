#include "controls.h"
#include "port.h"

#include <switch.h>
#include <stdio.h>

const char *const switch_control_names[] = {
    "Accelerate / Confirm", "Brake / Back", "Steer left", "Steer right", "Up", "Down",
    "Use item", "Drift", "X action", "Y action", "Pause", "Select", "Show map",
    "Switch screens", "Open Settings", "Turbo", "Exit game",
};

const char *const switch_control_keys[] = {
    "accelerate", "brake", "left", "right", "up", "down", "item", "drift", "x", "y",
    "pause", "select", "map", "screen", "settings", "turbo", "exit",
};

const char *const switch_controller_keys[] = {"full", "sideways"};

static const uint64_t defaults[CONTROLLER_COUNT][CONTROL_COUNT] = {
    [CONTROLLER_FULL] = {
        HidNpadButton_A, HidNpadButton_B, HidNpadButton_Left, HidNpadButton_Right,
        HidNpadButton_Up, HidNpadButton_Down, HidNpadButton_L, HidNpadButton_R,
        HidNpadButton_X, HidNpadButton_Y, HidNpadButton_Plus, HidNpadButton_Minus,
        HidNpadButton_StickL, HidNpadButton_StickR, HidNpadButton_Minus | HidNpadButton_StickL,
        HidNpadButton_ZL, HidNpadButton_StickL | HidNpadButton_StickR,
    },
    [CONTROLLER_SIDEWAYS] = {
        HidNpadButton_X, HidNpadButton_A, HidNpadButton_Left, HidNpadButton_Right,
        HidNpadButton_Up, HidNpadButton_Down, HidNpadButton_L, HidNpadButton_R,
        HidNpadButton_Y, HidNpadButton_B, HidNpadButton_Plus, 0,
        HidNpadButton_StickL | HidNpadButton_Y, 0, HidNpadButton_Plus | HidNpadButton_StickL,
        0, 0,
    },
};

static const uint64_t full_alternates[CONTROL_COUNT] = {
    [CONTROL_LEFT] = HidNpadButton_StickLLeft, [CONTROL_RIGHT] = HidNpadButton_StickLRight,
    [CONTROL_UP] = HidNpadButton_StickLUp, [CONTROL_DOWN] = HidNpadButton_StickLDown,
    [CONTROL_ITEM] = HidNpadButton_ZL, [CONTROL_DRIFT] = HidNpadButton_ZR,
};

static const struct { uint64_t bit; const char *full; const char *sideways; } button_names[] = {
    {HidNpadButton_A, "A", "A"}, {HidNpadButton_B, "B", "B"},
    {HidNpadButton_X, "X", "X"}, {HidNpadButton_Y, "Y", "Y"},
    {HidNpadButton_L, "L", "SL"}, {HidNpadButton_R, "R", "SR"},
    {HidNpadButton_ZL, "ZL", NULL}, {HidNpadButton_ZR, "ZR", NULL},
    {HidNpadButton_Plus, "Plus", "Plus/Minus"}, {HidNpadButton_Minus, "Minus", NULL},
    {HidNpadButton_StickL, "Left stick click", "Stick click"},
    {HidNpadButton_StickR, "Right stick click", NULL},
    {HidNpadButton_Left, "D-pad Left", "Stick Left"}, {HidNpadButton_Right, "D-pad Right", "Stick Right"},
    {HidNpadButton_Up, "D-pad Up", "Stick Up"}, {HidNpadButton_Down, "D-pad Down", "Stick Down"},
    {HidNpadButton_StickLLeft, "Stick Left", NULL}, {HidNpadButton_StickLRight, "Stick Right", NULL},
    {HidNpadButton_StickLUp, "Stick Up", NULL}, {HidNpadButton_StickLDown, "Stick Down", NULL},
};

uint64_t switch_bindable_buttons(enum SwitchController controller) {
    uint64_t mask = 0;
    for (size_t i = 0; i < sizeof(button_names) / sizeof(*button_names); i++) {
        if (controller == CONTROLLER_FULL || button_names[i].sideways) mask |= button_names[i].bit;
    }
    return mask;
}

uint64_t switch_binding(const SwitchBindings *bindings, enum SwitchController controller, enum SwitchControl control) {
    uint64_t chord = bindings->chord[controller][control];
    if (chord == SWITCH_BINDING_UNBOUND) return 0;
    return chord ? chord : defaults[controller][control];
}

bool switch_assign_binding(SwitchBindings *bindings, enum SwitchController controller,
                           enum SwitchControl control, uint64_t chord) {
    if (!chord || (chord & ~switch_bindable_buttons(controller))) return false;
    uint64_t previous = switch_binding(bindings, controller, control);
    for (int other = 0; other < CONTROL_COUNT; other++) {
        if (other != (int) control && chord == switch_binding(bindings, controller, other)) {
            if (!previous && other == CONTROL_SETTINGS) return false;
            bindings->chord[controller][other] = previous ? previous : SWITCH_BINDING_UNBOUND;
            break;
        }
    }
    bindings->chord[controller][control] = chord;
    return true;
}

uint32_t switch_resolve_controls(const SwitchBindings *bindings, enum SwitchController controller,
                                uint64_t held, uint32_t enabled, bool driving, bool swap_shoulders) {
    struct Match { uint64_t chord; uint32_t action; } matches[2 * CONTROL_COUNT];
    int count = 0;
    bool swap = driving && swap_shoulders && !bindings->chord[controller][CONTROL_ITEM] &&
                !bindings->chord[controller][CONTROL_DRIFT];
    for (int control = 0; control < CONTROL_COUNT; control++) {
        if (!(enabled & CONTROL_BIT(control))) continue;
        uint64_t alternate = 0;
        if (controller == CONTROLLER_FULL && !bindings->chord[controller][control]) {
            if (control != CONTROL_ITEM && control != CONTROL_DRIFT) alternate = full_alternates[control];
            else if (driving) {
                alternate = full_alternates[control];
            }
        }
        int action = control;
        if (swap && control == CONTROL_ITEM) action = CONTROL_DRIFT;
        if (swap && control == CONTROL_DRIFT) action = CONTROL_ITEM;
        uint64_t chord = switch_binding(bindings, controller, control);
        if (chord && (held & chord) == chord) matches[count++] = (struct Match) {chord, CONTROL_BIT(action)};
        if (alternate && (held & alternate) == alternate) {
            bool assigned = false;
            for (int other = 0; other < CONTROL_COUNT; other++) {
                if (other != control && (enabled & CONTROL_BIT(other)) &&
                    switch_binding(bindings, controller, other) == alternate) {
                    assigned = true;
                    break;
                }
            }
            if (!assigned) matches[count++] = (struct Match) {alternate, CONTROL_BIT(action)};
        }
    }
    uint32_t actions = 0;
    for (int i = 0; i < count; i++) {
        bool superseded = false;
        for (int j = 0; j < count; j++) {
            uint64_t chord = matches[i].chord, other = matches[j].chord;
            if (chord != other && (chord & other) == chord) {
                superseded = true;
                break;
            }
        }
        if (!superseded) actions |= matches[i].action;
    }
    return actions;
}

uint16_t switch_game_controls(uint32_t actions) {
    static const uint16_t buttons[] = {
        PAD_A, PAD_B, PAD_LEFT, PAD_RIGHT, PAD_UP, PAD_DOWN, PAD_L, PAD_R, PAD_X, PAD_Y, PAD_START, PAD_SELECT,
    };
    uint16_t result = 0;
    for (size_t i = 0; i < sizeof(buttons) / sizeof(*buttons); i++) {
        if (actions & CONTROL_BIT(i)) result |= buttons[i];
    }
    return result;
}

void switch_describe_chord(enum SwitchController controller, uint64_t chord, char *out, size_t size) {
    if (!chord) {
        snprintf(out, size, "Unbound");
        return;
    }
    size_t written = 0;
    for (size_t i = 0; i < sizeof(button_names) / sizeof(*button_names); i++) {
        if (!(chord & button_names[i].bit)) continue;
        const char *name = controller == CONTROLLER_FULL ? button_names[i].full : button_names[i].sideways;
        if (!name) continue;
        int n = snprintf(out + written, size - written, "%s%s", written ? " + " : "", name);
        if (n < 0 || (size_t) n >= size - written) return;
        written += n;
    }
}

void switch_describe_binding(const SwitchBindings *bindings, enum SwitchController controller,
                             enum SwitchControl control, bool swap_shoulders, char *out, size_t size) {
    if ((control == CONTROL_ITEM || control == CONTROL_DRIFT) && !bindings->chord[controller][control]) {
        bool swap = swap_shoulders && !bindings->chord[controller][CONTROL_ITEM] &&
                    !bindings->chord[controller][CONTROL_DRIFT];
        bool left = (control == CONTROL_ITEM) != swap;
        const char *label = controller == CONTROLLER_SIDEWAYS ? (left ? "SL" : "SR")
                                                             : (left ? "L / ZL" : "R / ZR");
        snprintf(out, size, "%s", label);
        return;
    }
    switch_describe_chord(controller, switch_binding(bindings, controller, control), out, size);
}
