// VBlank: what the DS shows during a frame is captured here for the renderer, then the geometry engine swaps its
// lists and the input registers are updated, before the game's VBlank interrupt handler runs (os.c).
#include "port.h"
#include "frame.h"

#include "hostapi.h"
#ifdef PORT_SWITCH
#include "switch_controls.h"
unsigned int g_switch_cheat_input;
unsigned char g_switch_item_override, g_switch_refill_item, g_switch_cpu_item_override, g_switch_lap_count;
unsigned short g_switch_speed_percent;
unsigned char g_switch_player_size_percent, g_switch_cpu_size_percent;
unsigned int g_switch_map_input;
bool g_switch_kart_bounce, g_switch_first_person;
uint16_t g_switch_uploaded_rank_markers[SWITCH_RANK_OAM_COUNT];
SwitchItemSlotClip g_switch_item_slot_clip, g_switch_uploaded_item_slot_clip;
#endif
#include <stdatomic.h>
#include <string.h>

void port_tp_vblank(void);
int GetCurrentSceneNumber(void);

// Aspect ratio of the race cameras (20.12): 4:3 on the DS, the screen's for widescreen (tools/portify.py points the
// camera setup here).
int g_port_aspect = 0x1555;

void (*g_frame_hook)(const FrameSnapshot *snapshot);
// Tests: when set, each captured frame posts `ready` and waits for `done` (host semaphores).
void *g_lockstep_ready, *g_lockstep_done;

// Publish the ready index and its unread bit together so the reader cannot pick up an older frame.
enum { FRAME_READY = 4, FRAME_INDEX = 3 };
static FrameSnapshot s_buffers[3];
static int s_write = 0, s_read = 2;
static _Atomic int s_ready = 1;
int g_port_test_thunder; // tests: see decomp race.c
int g_port_course; // tests: a course to race instead of the chosen one (decomp menu.c)
static uint64_t s_number;

static void capture(FrameSnapshot *f) {
    memcpy(f->io, (const void *) (uintptr_t) DS_IO_BASE, 0x70);
    memcpy(f->io + 0x1000, (const void *) (uintptr_t) (DS_IO_BASE + 0x1000), 0x70);
    memcpy(f->io + 0x200, (const void *) (uintptr_t) (DS_IO_BASE + 0x200), 0x60); // VRAMCNT, POWCNT
    memcpy(f->io + 0x300, (const void *) (uintptr_t) (DS_IO_BASE + 0x300), 0x10); // POWCNT1
    memcpy(f->palette, (const void *) (uintptr_t) DS_PLTT_BASE, sizeof(f->palette));
    memcpy(f->oam, (const void *) (uintptr_t) DS_OAM_BASE, sizeof(f->oam));
    memcpy(f->vram, hapi_vram_banks(), sizeof(f->vram));
    memcpy(f->vramcnt, (const void *) (uintptr_t) (DS_IO_BASE + 0x240), sizeof(f->vramcnt));
    const Gx3dFrame *g = gx3d_displayed();
    Gx3dFrame *d = &f->frame3d;
    memcpy(d->vertices, g->vertices, sizeof(GxVertex) * g->vertex_count);
    memcpy(d->polygons, g->polygons, sizeof(GxPolygon) * g->polygon_count);
    size_t header = offsetof(Gx3dFrame, vertex_count);
    memcpy((uint8_t *) d + header, (const uint8_t *) g + header, sizeof(Gx3dFrame) - header);
    f->scene = (uint8_t) GetCurrentSceneNumber();
    extern int port_race_driving(void); // decomp Main/Race/race.c
    f->driving = f->scene == 2 && port_race_driving();
#ifdef PORT_SWITCH
    extern int port_switch_roster_page(void);
    extern int port_switch_page_count(void);
    f->roster_pages = port_switch_page_count();
    extern int port_switch_battle_skin(void);
    extern int port_switch_shy_guy_pick(void);
    extern void port_switch_shy_guy_portrait(SwitchShyGuyPortrait *portrait);
    extern unsigned int port_switch_race_lap(void);
    extern void port_switch_speedometer(SwitchSpeedometer *speedometer);
    f->shy_guy_pick = f->scene == 1 ? port_switch_shy_guy_pick() : SWITCH_SHY_GUY_UNAVAILABLE;
    f->roster_page = f->scene == 1 ? port_switch_roster_page() : -1;
    f->battle_skin = f->shy_guy_pick != SWITCH_SHY_GUY_UNAVAILABLE ? port_switch_battle_skin() : -1;
    f->battle_name[0] = 0;
#ifdef MKDS_SD_PACKS
    extern const unsigned char *skinNames;
    if (skinNames && f->battle_skin > 0 && f->battle_skin < 8) {
        memcpy(f->battle_name,skinNames+(f->battle_skin-1)*12,8);
        f->battle_name[8]=0;
    }
#endif
    f->race_lap = f->scene == 2 ? port_switch_race_lap() : 0;
    if (f->driving) port_switch_speedometer(&f->speedometer);
    f->item_slot_clip = f->scene == 2 ? g_switch_uploaded_item_slot_clip : (SwitchItemSlotClip) {0};
    if (f->shy_guy_pick != SWITCH_SHY_GUY_UNAVAILABLE) port_switch_shy_guy_portrait(&f->shy_guy_portrait);
    if (f->scene == 2 && (g_switch_mod_kind == SWITCH_MOD_CTGP_NITRO_110 || g_switch_mod_kind == SWITCH_MOD_NONE)) {
        memcpy(f->ctgp_icon_palettes, g_switch_ctgp_icon_palettes, sizeof(f->ctgp_icon_palettes));
    } else {
        memset(f->ctgp_icon_palettes, 0, sizeof(f->ctgp_icon_palettes));
    }
    if (f->scene == 2 &&
        switch_has_shared_map(atomic_load_explicit(&g_switch_local_players, memory_order_acquire))) {
        memcpy(f->rank_markers, g_switch_uploaded_rank_markers, sizeof(f->rank_markers));
    } else {
        memset(f->rank_markers, 0, sizeof(f->rank_markers));
    }
#endif
    extern bool port_wm7_active(void);
    // Also after the wireless unit stops, until the scene changes (an error shown after the connection ends).
    static int net_scene = -1;
    if (port_wm7_active()) net_scene = f->scene;
    else if (f->scene != net_scene) net_scene = -1;
    f->net = net_scene >= 0;
    f->time_ns = hapi_now_ns();
    f->number = ++s_number;
}

const FrameSnapshot *port_frame_acquire(void) {
    if (!(atomic_load_explicit(&s_ready, memory_order_acquire) & FRAME_READY)) return NULL;
    s_read = atomic_exchange(&s_ready, s_read) & FRAME_INDEX;
    return &s_buffers[s_read];
}

static PortInput s_input;
static void *s_input_lock;
static void input_lock(void) {
    if (!s_input_lock) s_input_lock = hapi_mutex_new();
    hapi_mutex_lock(s_input_lock);
}

void port_input_set(const PortInput *in) {
    input_lock();
    s_input = *in;
    hapi_mutex_unlock(s_input_lock);
}

void port_input_get(PortInput *out) {
    input_lock();
    *out = s_input;
    hapi_mutex_unlock(s_input_lock);
}

static void update_input_registers(void) {
    PortInput in;
    port_input_get(&in);
#ifdef PORT_SWITCH
    if (in.poll_race) hapi_refresh_input(&in);
    g_switch_cheat_input = in.cheats;
    g_switch_item_override = in.item_override;
    g_switch_refill_item = in.refill_item;
    g_switch_cpu_item_override = in.cpu_item_override;
    g_switch_speed_percent = in.speed_percent;
    g_switch_lap_count = in.lap_count;
    g_switch_player_size_percent = in.player_size_percent;
    g_switch_cpu_size_percent = in.cpu_size_percent;
    g_switch_map_input = in.buttons & (SWITCH_MAP_MASK | SWITCH_MAP_SOLO_HUD);
    g_switch_kart_bounce = in.kart_bounce;
    g_switch_first_person = in.first_person;
#endif
    IO16(0x130) = (uint16_t) (~in.buttons & 0x3ff); // KEYINPUT, active low
    // What the ARM7 leaves at 0x027fffa8, in KEYINPUT positions: X (bit 10), Y (bit 11) and debug (bit 13), active
    // low, and the hinge (bit 15, set when closed).
    uint16_t xy = 0x2000;
    if (!(in.buttons & PAD_X)) xy |= 0x0400;
    if (!(in.buttons & PAD_Y)) xy |= 0x0800;
    if (in.lid_closed) xy |= 0x8000;
    *(volatile uint16_t *) (uintptr_t) PORT_DS_ADDR(0x027fffa8) = xy;
}

void port_frame_vblank(void) {
    FrameSnapshot *f = &s_buffers[s_write];
    capture(f);
    if (g_frame_hook) {
        g_frame_hook(f);
    }
    s_write = atomic_exchange(&s_ready, s_write | FRAME_READY) & FRAME_INDEX;
    if (g_lockstep_ready) {
        hapi_sem_post(g_lockstep_ready);
        hapi_sem_wait(g_lockstep_done);
    }

    gx3d_vblank();
    update_input_registers();
    port_tp_vblank();
    IO16(0x006) = 192;              // VCOUNT
    IO16(0x004) |= 1;               // DISPSTAT: in VBlank
    if (g_frame_count % 120 == 119) {
        port_save_flush();
    }
}
