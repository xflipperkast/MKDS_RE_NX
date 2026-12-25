// The state of one displayed frame, captured at VBlank for the renderer thread.
#pragma once

#include "gx.h"
#if defined(PORT_SWITCH) || defined(__SWITCH__)
#include "switch_controls.h"
#include "switch_local.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FrameSnapshot {
    uint8_t io[0x1070];          // 0x04000000..: both 2D engines' registers (engine B at 0x1000)
    uint8_t palette[0x800];      // 0x05000000
    uint8_t oam[0x800];          // 0x07000000
    uint8_t vram[0xa4000];       // banks A..I (see g_vram_bank_offset)
    uint8_t vramcnt[10];         // 0x04000240..0x04000249
    uint8_t scene;               // the game's scene number (2: race)
    uint8_t driving;             // the player drives a race (after the countdown, before the goal; not a demo)
    uint8_t net;                 // the wireless unit is on (local or online play: its menus can ask for A)
#if defined(PORT_SWITCH) || defined(__SWITCH__)
    int8_t roster_page, roster_pages;
    char battle_name[12];
    int8_t battle_skin;
    uint8_t shy_guy_pick;
    uint8_t race_lap;
    SwitchSpeedometer speedometer;
    SwitchItemSlotClip item_slot_clip;
    SwitchShyGuyPortrait shy_guy_portrait;
    uint16_t rank_markers[SWITCH_RANK_OAM_COUNT]; // BGR555 name tag colors for shared leaderboard sprites
    SwitchCtgpIconPalette ctgp_icon_palettes[SWITCH_CTGP_ICON_COUNT];
#endif
    uint64_t time_ns;            // when it was captured (CLOCK_MONOTONIC, host time)
    Gx3dFrame frame3d;           // displayed 3D list (only the used vertices and polygons are copied)
    uint64_t number;
} FrameSnapshot;

// Triple buffering between the game thread (writer) and the renderer thread (reader).
// Returns the newest complete snapshot not returned before, or NULL; it stays valid until the next call.
const FrameSnapshot *port_frame_acquire(void);
// Optional hook run on the game thread after each capture (tests).
extern void (*g_frame_hook)(const FrameSnapshot *snapshot);
extern void *g_lockstep_ready, *g_lockstep_done;

#ifdef __cplusplus
}
#endif
