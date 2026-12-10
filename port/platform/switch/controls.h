#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum SwitchController { CONTROLLER_FULL, CONTROLLER_SIDEWAYS, CONTROLLER_COUNT };
enum SwitchControl {
    CONTROL_ACCEL, CONTROL_BRAKE, CONTROL_LEFT, CONTROL_RIGHT, CONTROL_UP, CONTROL_DOWN,
    CONTROL_ITEM, CONTROL_DRIFT, CONTROL_X, CONTROL_Y, CONTROL_PAUSE, CONTROL_SELECT,
    CONTROL_MAP, CONTROL_SCREEN, CONTROL_SETTINGS, CONTROL_TURBO, CONTROL_EXIT, CONTROL_COUNT
};

#define CONTROL_BIT(button) (1u << (button))
#define CONTROL_GAME_MASK (CONTROL_BIT(CONTROL_MAP) - 1)

typedef struct SwitchBindings {
    uint64_t chord[CONTROLLER_COUNT][CONTROL_COUNT];
} SwitchBindings;

extern const char *const switch_control_names[CONTROL_COUNT];
extern const char *const switch_control_keys[CONTROL_COUNT];
extern const char *const switch_controller_keys[CONTROLLER_COUNT];

uint64_t switch_binding(const SwitchBindings *bindings, enum SwitchController controller, enum SwitchControl control);
uint64_t switch_bindable_buttons(enum SwitchController controller);
#define SWITCH_BINDING_UNBOUND UINT64_MAX
bool switch_assign_binding(SwitchBindings *bindings, enum SwitchController controller,
                           enum SwitchControl control, uint64_t chord);
uint32_t switch_resolve_controls(const SwitchBindings *bindings, enum SwitchController controller,
                                uint64_t held, uint32_t enabled, bool driving, bool swap_shoulders);
uint16_t switch_game_controls(uint32_t actions);
void switch_describe_binding(const SwitchBindings *bindings, enum SwitchController controller,
                             enum SwitchControl control, bool swap_shoulders, char *out, size_t size);
void switch_describe_chord(enum SwitchController controller, uint64_t chord, char *out, size_t size);
