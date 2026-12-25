#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

#define SWITCH_MAX_LOCAL_PLAYERS 4
#define SWITCH_SHARED_MAP_PLAYERS 3
#define SWITCH_RANK_OAM_COUNT 128

static inline bool switch_has_shared_map(unsigned players) {
    return players == 2 || players == SWITCH_SHARED_MAP_PLAYERS;
}

enum SwitchGroupState {
    SWITCH_GROUP_IDLE, SWITCH_GROUP_LOCAL_REQUESTED, SWITCH_GROUP_LAN_REQUESTED, SWITCH_GROUP_ACCEPTED,
};

enum SwitchModKind { SWITCH_MOD_NONE, SWITCH_MOD_ASSETS, SWITCH_MOD_CTGP_NITRO_110, SWITCH_MOD_N64_CIRCUIT };

typedef struct SwitchItemSlotClip {
    uint8_t x, first, end;
} SwitchItemSlotClip;

#ifdef PORT_SWITCH
extern uint32_t g_switch_mod_kind;
extern atomic_int g_switch_group_state;
extern atomic_uint g_switch_backup_flags;
extern atomic_uint g_switch_local_players;
extern uint16_t g_switch_rank_markers[SWITCH_RANK_OAM_COUNT];
extern uint16_t g_switch_uploaded_rank_markers[SWITCH_RANK_OAM_COUNT];
extern SwitchItemSlotClip g_switch_item_slot_clip, g_switch_uploaded_item_slot_clip;
#endif
