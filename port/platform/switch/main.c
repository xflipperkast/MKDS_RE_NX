#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <GLES3/gl3.h>
#include <switch.h>

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "guest_if.h"
#include "gl3d.h"
#include "gpu2d.h"
#include "hostapi.h"
#include "local_players.h"
#include "low_memory.h"
#include "options.h"
#include "race_audio.h"
#include "present.h"
#include "switch_controls.h"
#include "switch_local.h"

#define PRESENT_OFFSET_NS 15000000ULL
#define DS_SCREEN_ASPECT (4.0f / 3.0f)
#define WIDESCREEN_ASPECT (16.0f / 9.0f)
#define STACKED_RACE_ASPECT (32.0f / 9.0f)

static char s_boot_log_path[128] = MKDS_SWITCH_DIR "/boot.log";
static char s_crash_log_path[128] = MKDS_SWITCH_DIR "/crash.log";

static void set_race_camera(float aspect) {
    guest_set_aspect((int32_t) (aspect * 4096.0f + 0.5f));
    // The guest stores its one-screen camera flag above the language bits.
    guest_set_language(aspect > DS_SCREEN_ASPECT ? 0x201 : 1);
}

static void pace_game_frame(const FrameSnapshot *frame) {
    // Let the GPU start while there is still time before the next game tick.
    // Hold early frames to a steady deadline so variable draw cost does not
    // turn adjacent frames into a short interval followed by a long one.
    glFlush();
    uint64_t deadline = frame->time_ns + PRESENT_OFFSET_NS;
    uint64_t now = hapi_now_ns();
    if (now < deadline) svcSleepThread(deadline - now);
}

typedef struct FourPlayerResolution {
    uint64_t last_frame[SWITCH_MAX_LOCAL_PLAYERS], peak_ticks;
    unsigned samples, missed, spare_windows;
    int scale;
} FourPlayerResolution;

static void tune_four_player_resolution(FourPlayerResolution *r, const FrameSnapshot *const frames[],
                                        uint64_t ticks, uint64_t hz) {
    bool missed = false;
    for (unsigned player = 0; player < SWITCH_MAX_LOCAL_PLAYERS; player++) {
        uint64_t previous = r->last_frame[player];
        if (frames[player]) {
            uint64_t number = frames[player]->number;
            missed |= previous && number > previous + 1;
            r->last_frame[player] = number;
        } else {
            missed |= previous != 0;
        }
    }
    r->missed += missed;
    r->peak_ticks = SDL_max(r->peak_ticks, ticks);
    if (++r->samples < 30) return;

    int previous = r->scale;
    if (r->missed > 2 && r->scale > 1) {
        r->scale--;
    } else if (!r->missed && r->peak_ticks < hz / 125 && r->scale < SWITCH_MULTIPLAYER_SCALE_MAX) {
        // A higher scale increases the cost of drawing all four views.
        if (++r->spare_windows >= 8) r->scale++;
    } else {
        r->spare_windows = 0;
    }

    r->samples = r->missed = 0;
    r->peak_ticks = 0;
    if (r->scale != previous) {
        r->spare_windows = 0;
        port_log("Four-player adaptive resolution: %dx", r->scale);
    }
}

#ifdef MKDS_PROFILE
typedef struct FrameProfile {
    uint64_t start, last_game_ns, last_present;
    int scene, scale;
    unsigned frames, driving, repeats, missed, fast, slow;
    unsigned early, late, late_driving;
    double update, draw, pace, swap, present_gap, game_gap;
} FrameProfile;

typedef struct SplitProfile {
    uint64_t start, last_present, longest_gap;
    uint64_t first_number[SWITCH_MAX_LOCAL_PLAYERS], last_number[SWITCH_MAX_LOCAL_PLAYERS];
    uint64_t update[SWITCH_MAX_LOCAL_PLAYERS], draw[SWITCH_MAX_LOCAL_PLAYERS];
    uint64_t input, pace, swap;
    unsigned presents, late, new_frames[SWITCH_MAX_LOCAL_PLAYERS];
} SplitProfile;

static void profile_split_frame(SplitProfile *p, unsigned players, const FrameSnapshot *const frames[],
                                int scale, int scene, uint64_t before, uint64_t render_start,
                                const uint64_t updated[], const uint64_t drawn[],
                                uint64_t overlay, uint64_t queued, uint64_t presented, uint64_t hz) {
    if (!p->start) p->start = before;
    uint64_t prior = render_start;
    p->input += render_start - before;
    for (unsigned i = 0; i < players; i++) {
        if (frames[i]) {
            if (!p->first_number[i]) p->first_number[i] = frames[i]->number;
            p->last_number[i] = frames[i]->number;
            p->new_frames[i]++;
        }
        p->update[i] += updated[i] - prior;
        prior = updated[i];
    }
    for (unsigned i = 0; i < players; i++) {
        p->draw[i] += drawn[i] - prior;
        prior = drawn[i];
    }
    if (p->last_present) {
        uint64_t gap = presented - p->last_present;
        p->longest_gap = SDL_max(p->longest_gap, gap);
        p->late += gap * 1000 > hz * 21;
    }
    p->last_present = presented;
    p->pace += queued - overlay;
    p->swap += presented - queued;
    p->presents++;
    uint64_t elapsed = presented - p->start;
    if (elapsed < hz * 2) return;
    double ms = 1000.0 / (hz * p->presents);
    unsigned skipped[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    for (unsigned i = 0; i < players; i++) {
        if (p->new_frames[i]) skipped[i] = p->last_number[i] - p->first_number[i] + 1 - p->new_frames[i];
    }
    port_log("Split profile %u players scene %d %dx: %.1f FPS, %u/%u/%u/%u new frames, %u/%u/%u/%u skipped; "
             "%u late (max %.1f ms); mean input/acquire %.2f update %.2f/%.2f/%.2f/%.2f "
             "draw %.2f/%.2f/%.2f/%.2f pace %.2f swap %.2f ms",
             players, scene, scale, (double) p->presents * hz / elapsed,
             p->new_frames[0], p->new_frames[1], p->new_frames[2], p->new_frames[3],
             skipped[0], skipped[1], skipped[2], skipped[3],
             p->late, 1000.0 * p->longest_gap / hz, p->input * ms,
             p->update[0] * ms, p->update[1] * ms, p->update[2] * ms, p->update[3] * ms,
             p->draw[0] * ms, p->draw[1] * ms, p->draw[2] * ms, p->draw[3] * ms, p->pace * ms, p->swap * ms);
    *p = (SplitProfile) {.last_present = presented};
}

static void profile_frame(FrameProfile *p, const FrameSnapshot *frame, unsigned missed, int scene, int scale,
                          uint64_t before, uint64_t updated, uint64_t drawn, uint64_t queued,
                          uint64_t finished, uint64_t hz) {
    if (p->scene != scene || p->scale != scale) *p = (FrameProfile) {.scene = scene, .scale = scale};
    if (!p->start) p->start = before;
    double ms = 1000.0 / hz;
    if (frame) {
        if (p->last_game_ns) {
            uint64_t gap = frame->time_ns - p->last_game_ns;
            p->fast += gap < 12000000;
            p->slow += gap > 25000000;
            p->game_gap = SDL_max(p->game_gap, gap / 1e6);
        }
        if (p->last_present) {
            double gap = (finished - p->last_present) * ms;
            p->present_gap = SDL_max(p->present_gap, gap);
            p->early += gap < 12.0;
            p->late += gap > 21.0;
            p->late_driving += gap > 21.0 && frame->driving;
        }
        p->last_game_ns = frame->time_ns;
        p->last_present = finished;
        p->frames++;
        p->driving += frame->driving != 0;
        p->missed += missed;
    } else {
        p->repeats++;
    }
    p->update = SDL_max(p->update, (updated - before) * ms);
    p->draw = SDL_max(p->draw, (drawn - updated) * ms);
    p->pace = SDL_max(p->pace, (queued - drawn) * ms);
    p->swap = SDL_max(p->swap, (finished - queued) * ms);
    if (finished - p->start < hz * 2) return;
    port_log("Profile scene %d %dx: %.1f FPS, %u frames (%u driving), %u repeats, %u missed, "
             "%u short / %u long game gaps (max %.1f); "
             "%u early / %u late submits (%u driving, max %.1f); max update %.1f draw %.1f pace %.1f swap %.1f ms",
             scene, scale, (double) p->frames * hz / (finished - p->start),
             p->frames, p->driving, p->repeats, p->missed, p->fast, p->slow, p->game_gap,
             p->early, p->late, p->late_driving, p->present_gap, p->update, p->draw, p->pace, p->swap);
    *p = (FrameProfile) {.scene = scene, .scale = scale, .last_game_ns = p->last_game_ns,
                        .last_present = p->last_present};
}
#endif

u32 __nx_applet_exit_mode;
static Mutex s_log_lock;
static atomic_bool s_audio_has_signal;
static atomic_uint s_audio_levels = 100 | (100 << 8) | (100 << 16) | (50u << 24);
static atomic_uint s_audio_route = RACE_AUDIO_MENU_ROUTE;
static unsigned s_audio_players = 1; // changed while holding the SDL audio device lock
_Alignas(16) uint8_t __nx_exception_stack[0x4000];
uint64_t __nx_exception_stack_size = sizeof(__nx_exception_stack);

void __libnx_exception_handler(ThreadExceptionDump *ctx) {
    FILE *log = fopen(s_crash_log_path, "w");
    if (!log) return;
    fprintf(log, "Exception %#x, ESR %#x\nPC %#" PRIx64 " LR %#" PRIx64
                 " SP %#" PRIx64 " FAR %#" PRIx64 "\n",
            ctx->error_desc, ctx->esr, (uint64_t) ctx->pc.x, (uint64_t) ctx->lr.x,
            (uint64_t) ctx->sp.x, (uint64_t) ctx->far.x);
    for (int i = 0; i < 29; i++) fprintf(log, "x%d %#" PRIx64 "\n", i, (uint64_t) ctx->cpu_gprs[i].x);
    fclose(log);
}

void switch_log_line(const char *line) {
    fprintf(stderr, "%s\n", line);
    mutexLock(&s_log_lock);
    FILE *log = fopen(s_boot_log_path, "a");
    if (log) {
        fprintf(log, "%s\n", line);
        fclose(log);
    }
    mutexUnlock(&s_log_lock);
}

static int startup_error(PadState *pad, const char *message) {
    char copy[256];
    snprintf(copy, sizeof(copy), "%s", message);
    switch_log_line(message);
    SDL_Quit();
    consoleInit(NULL);
    printf("MKDS_RE_NX\n\n%s\n\nPress + to exit.\n", copy);
    while (appletMainLoop()) {
        padUpdate(pad);
        if (padGetButtonsDown(pad) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 1;
}

static void set_audio_levels(const SwitchOptions *options) {
    unsigned levels = (unsigned) options->value[OPTION_VOLUME] |
                      ((unsigned) options->value[OPTION_MUSIC] << 8) |
                      ((unsigned) options->value[OPTION_EFFECTS] << 16) |
                      ((unsigned) options->value[OPTION_LOCAL_EFFECTS] << 24);
    atomic_store_explicit(&s_audio_levels, levels, memory_order_relaxed);
}

static void set_audio_players(SDL_AudioDeviceID device, unsigned players) {
    SDL_LockAudioDevice(device);
    s_audio_players = players > 1 ? players : 1;
    atomic_store_explicit(&s_audio_route, RACE_AUDIO_MENU_ROUTE, memory_order_relaxed);
    SDL_UnlockAudioDevice(device);
}

static void audio_callback(void *userdata, Uint8 *stream, int size) {
    const SDL_AudioSpec *spec = userdata;
    int16_t *samples = (int16_t *) stream;
    int count = size / (int) sizeof(*samples);
    unsigned levels = atomic_load_explicit(&s_audio_levels, memory_order_relaxed);
    int volume = levels & 0xff;
    unsigned effects = (levels >> 16) & 0xff;
    unsigned players = s_audio_players;
    unsigned route = atomic_load_explicit(&s_audio_route, memory_order_relaxed);
    unsigned effects_players = route & RACE_AUDIO_EFFECTS_MASK;
    unsigned music_owner = players > 1 ? route >> RACE_AUDIO_MUSIC_SHIFT : 0;
    unsigned music = (levels >> 8) & 0xff;
    guest_snd_render_player(0, samples, count / 2, spec->freq, (music_owner == 0 ? music : 0) | (effects << 8));
    if (players > 1) {
        unsigned guest_effects = effects * (levels >> 24) / 100 / (players - 1);
        int16_t scratch[512];
        int mix[512];
        for (int offset = 0; offset < count; offset += 512) {
            int chunk = count - offset < 512 ? count - offset : 512;
            for (int i = 0; i < chunk; i++) mix[i] = samples[offset + i];
            for (unsigned player = 1; player < players; player++) {
                unsigned mix_levels = music_owner == player ? music : 0;
                if (effects_players & (1u << player)) mix_levels |= guest_effects << 8;
                // Advance muted players too so their music is at the right point when they take the lead.
                guest_snd_render_player(player, scratch, chunk / 2, spec->freq, mix_levels);
                if (mix_levels) {
                    for (int i = 0; i < chunk; i++) mix[i] += scratch[i];
                }
            }
            for (int i = 0; i < chunk; i++) {
                int sample = mix[i] * volume / 100;
                samples[offset + i] = sample > 32767 ? 32767 : sample < -32768 ? -32768 : sample;
            }
        }
    } else if (volume != 100) {
        for (int i = 0; i < count; i++) samples[i] = samples[i] * volume / 100;
    }
    if (atomic_load_explicit(&s_audio_has_signal, memory_order_relaxed)) return;
    for (int i = 0; i < count; i++) {
        if (samples[i]) {
            atomic_store_explicit(&s_audio_has_signal, true, memory_order_relaxed);
            break;
        }
    }
}

static uint64_t game_buttons(PadState *pad) {
    uint64_t held = padGetButtons(pad);
    const uint32_t style = padGetStyleSet(pad);
    if (style != HidNpadStyleTag_NpadJoyLeft && style != HidNpadStyleTag_NpadJoyRight) return held;
    const bool left = style == HidNpadStyleTag_NpadJoyLeft;
    const uint64_t faces[2][4] = {
        {HidNpadButton_X, HidNpadButton_A, HidNpadButton_Y, HidNpadButton_B},
        {HidNpadButton_Down, HidNpadButton_Left, HidNpadButton_Right, HidNpadButton_Up},
    };
    uint64_t mapped = held & (HidNpadButton_Plus | HidNpadButton_Minus);
    if (held & faces[left][0]) mapped |= HidNpadButton_A;
    if (held & faces[left][1]) mapped |= HidNpadButton_B;
    if (held & faces[left][2]) mapped |= HidNpadButton_X;
    if (held & faces[left][3]) mapped |= HidNpadButton_Y;
    if (held & HidNpadButton_AnySL) mapped |= HidNpadButton_L;
    if (held & HidNpadButton_AnySR) mapped |= HidNpadButton_R;
    if (held & (left ? HidNpadButton_Minus : HidNpadButton_Plus)) mapped |= HidNpadButton_Plus;
    HidAnalogStickState stick = padGetStickPos(pad, left ? 0 : 1);
    int x = left ? -stick.y : stick.y;
    int y = left ? stick.x : -stick.x;
    if (x > 12000) mapped |= HidNpadButton_Right;
    if (x < -12000) mapped |= HidNpadButton_Left;
    if (y > 12000) mapped |= HidNpadButton_Up;
    if (y < -12000) mapped |= HidNpadButton_Down;
    return mapped;
}

static uint64_t controller_buttons(uint64_t raw, uint64_t menu_buttons, enum SwitchController controller) {
    if (controller == CONTROLLER_FULL) return raw & switch_bindable_buttons(controller);
    // Name the four face positions as printed on the right Joy-Con.
    uint64_t held = menu_buttons & (HidNpadButton_Left | HidNpadButton_Right | HidNpadButton_Up |
                                   HidNpadButton_Down | HidNpadButton_L | HidNpadButton_R | HidNpadButton_Plus);
    if (menu_buttons & HidNpadButton_A) held |= HidNpadButton_X;
    if (menu_buttons & HidNpadButton_B) held |= HidNpadButton_A;
    if (menu_buttons & HidNpadButton_X) held |= HidNpadButton_Y;
    if (menu_buttons & HidNpadButton_Y) held |= HidNpadButton_B;
    if (raw & (HidNpadButton_StickL | HidNpadButton_StickR)) held |= HidNpadButton_StickL;
    return held;
}

typedef struct MinimapInput {
    bool held, full_course;
    uint64_t last_press;
} MinimapInput;

static void update_minimap_input(MinimapInput *map, bool held, uint64_t now, uint64_t double_click_ticks) {
    if (held && !map->held) {
        if (map->last_press && now - map->last_press <= double_click_ticks) {
            map->full_course = !map->full_course;
            map->last_press = 0;
        } else {
            map->last_press = now;
        }
    }
    map->held = held;
}

static void read_input(PortInput *input, uint16_t buttons, bool turbo_pressed, const int layout[8], int width, int height,
                       const SwitchOptions *options, bool driving, bool allow_cheats) {
    *input = (PortInput) {0};
    input->kart_bounce = options->value[OPTION_KART_BOUNCE] != 0;
    input->first_person = options->value[OPTION_FIRST_PERSON] != 0;
    input->buttons = buttons;
    if (driving && options->value[OPTION_AUTO_ACCEL] && !(input->buttons & PAD_B)) input->buttons |= PAD_A;
    if (allow_cheats) {
        static const struct { enum SwitchOption option; uint32_t flag; } cheats[] = {
            {OPTION_COMPLETE, SWITCH_CHEAT_COMPLETE},
            {OPTION_ALWAYS_TURBO, SWITCH_CHEAT_TURBO}, {OPTION_MUSHROOMS, SWITCH_CHEAT_MUSHROOMS},
            {OPTION_STAR, SWITCH_CHEAT_STAR}, {OPTION_OFFROAD, SWITCH_CHEAT_OFFROAD},
            {OPTION_MINI_TURBO, SWITCH_CHEAT_MINI_TURBO}, {OPTION_NO_SPIN, SWITCH_CHEAT_NO_SPIN},
            {OPTION_NO_SHRINK, SWITCH_CHEAT_NO_SHRINK}, {OPTION_NO_INK, SWITCH_CHEAT_NO_INK},
            {OPTION_FAST_ROULETTE, SWITCH_CHEAT_FAST_ROULETTE}, {OPTION_ITEM_OVERRIDE, SWITCH_CHEAT_ITEM_OVERRIDE},
            {OPTION_REFILL_ITEM, SWITCH_CHEAT_REFILL_ITEM},
            {OPTION_MOON_JUMP, SWITCH_CHEAT_MOON_JUMP}, {OPTION_FAST_RESPAWN, SWITCH_CHEAT_FAST_RESPAWN},
            {OPTION_PERFECT_START, SWITCH_CHEAT_PERFECT_START}, {OPTION_GHOST_TRAFFIC, SWITCH_CHEAT_GHOST_TRAFFIC},
            {OPTION_NO_CPU_ITEMS, SWITCH_CHEAT_NO_CPU_ITEMS},
            {OPTION_RAPID_FIRE, SWITCH_CHEAT_RAPID_FIRE}, {OPTION_CPU_ITEM_OVERRIDE, SWITCH_CHEAT_CPU_ITEM_OVERRIDE},
            {OPTION_MEGA_BOMBS, SWITCH_CHEAT_MEGA_BOMBS}, {OPTION_SHORT_FUSE, SWITCH_CHEAT_SHORT_FUSE},
            {OPTION_FAST_BLUE_SHELL, SWITCH_CHEAT_FAST_BLUE_SHELL},
            {OPTION_BLUE_SHELL_SHIELD, SWITCH_CHEAT_BLUE_SHELL_SHIELD},
            {OPTION_LONG_BOO, SWITCH_CHEAT_LONG_BOO}, {OPTION_LONG_BULLET_BILL, SWITCH_CHEAT_LONG_BULLET_BILL},
            {OPTION_GHOST_RACERS, SWITCH_CHEAT_GHOST_RACERS},
        };
        for (unsigned i = 0; i < sizeof(cheats) / sizeof(*cheats); i++) {
            if (options->value[cheats[i].option]) input->cheats |= cheats[i].flag;
        }
        if (turbo_pressed) input->cheats |= SWITCH_CHEAT_TURBO;
        input->item_override = options->value[OPTION_ITEM_OVERRIDE];
        input->refill_item = options->value[OPTION_REFILL_ITEM];
        input->cpu_item_override = options->value[OPTION_CPU_ITEM_OVERRIDE];
        input->speed_percent = options->value[OPTION_SPEED];
        input->lap_count = options->value[OPTION_LAP_COUNT];
        if (input->speed_percent > 100) input->cheats |= SWITCH_CHEAT_SPEED;
        input->player_size_percent = options->value[OPTION_PLAYER_SIZE];
        input->cpu_size_percent = options->value[OPTION_CPU_SIZE];
        if (input->player_size_percent != 100 || input->cpu_size_percent != 100) input->cheats |= SWITCH_CHEAT_KART_SIZE;
    }
    HidTouchScreenState touch;
    if (hidGetTouchScreenStates(&touch, 1) && touch.count > 0) {
        int tx = (int) touch.touches[0].x * width / 1280;
        int ty = (int) touch.touches[0].y * height / 720;
        int x = tx - layout[4], y = ty - layout[5];
        bool covered = layout[2] * layout[3] < layout[6] * layout[7] &&
                       tx >= layout[0] && tx < layout[0] + layout[2] && ty >= layout[1] && ty < layout[1] + layout[3];
        if (!covered && x >= 0 && x < layout[6] && y >= 0 && y < layout[7]) {
            input->touching = true;
            input->touch_x = x * 256 / layout[6];
            input->touch_y = y * 192 / layout[7];
        }
    }
}

static unsigned local_controller_count(PadState pads[SWITCH_MAX_LOCAL_PLAYERS]) {
    unsigned count = 0;
    for (unsigned player = 0; player < SWITCH_MAX_LOCAL_PLAYERS; player++) {
        padUpdate(&pads[player]);
        if (count == player && padIsNpadActive(&pads[player], HidNpadIdType_No1 + player)) count++;
    }
    return count;
}

static bool can_open_controller_applet(void) {
    if (hosversionGet() != MAKEHOSVERSION(22, 1, 0)) return true;

    // On 22.1.0, HID hit a system resource limit with the overlay loader running.
    Result status = pmdmntInitialize();
    if (R_FAILED(status)) {
        port_log("Could not check whether the overlay loader is running: %#x", status);
        return false;
    }
    u64 overlay_pid;
    status = pmdmntGetProcessId(&overlay_pid, 0x420000000007e51aULL);
    pmdmntExit();
    // PM ProcessNotFound means the overlay loader is inactive.
    if (status == MAKERESULT(15, 1)) return true;
    port_log("Using HOME controller pairing on 22.1.0 (overlay check %#x)", status);
    return false;
}

static unsigned pair_local_controllers(void) {
    HidLaControllerSupportArg arg;
    HidLaControllerSupportResultInfo result = {0};
    hidLaCreateControllerSupportArg(&arg);
    arg.hdr.player_count_min = 1;
    arg.hdr.player_count_max = SWITCH_MAX_LOCAL_PLAYERS;
    arg.hdr.enable_single_mode = false;
    port_log("Opening Switch controller setup");
    Result status = hidLaShowControllerSupport(&result, &arg);
    port_log("Local controllers: %#x (%d players)", status, result.player_count);
    return R_SUCCEEDED(status) && result.player_count > 0 && result.player_count <= SWITCH_MAX_LOCAL_PLAYERS
           ? (unsigned) result.player_count : 0;
}

static const struct LocalVideo {
    void (*init)(void);
    void (*reset)(void);
    void (*start_worker)(void);
    void (*stop_worker)(void);
    bool (*prepare)(const FrameSnapshot *, int);
    void (*stage_3d)(const FrameSnapshot *, int);
    void (*finish)(void);
    void (*update)(const FrameSnapshot *, int);
    void (*set_scale)(int);
    void (*set_wide)(float);
    void (*set_bottom_visible)(bool);
    void (*set_texture_filter)(int);
    void (*draw_region)(const int *, int, int, int);
    void (*draw_minimap)(const int *, int, int, bool);
} local_video[SWITCH_MAX_LOCAL_PLAYERS] = {
#define LOCAL_VIDEO(player) {player##_present_init, player##_present_reset, \
    player##_present_start_worker, player##_present_stop_worker, \
    player##_present_prepare, player##_present_stage_3d, player##_present_finish, player##_present_update, \
    player##_present_set_scale, player##_present_set_wide, \
    player##_present_set_bottom_visible, player##_gl3d_set_texture_filter, player##_present_draw_region, \
    player##_present_draw_minimap}
    [1] = LOCAL_VIDEO(player2),
    [2] = LOCAL_VIDEO(player3),
    [3] = LOCAL_VIDEO(player4),
#undef LOCAL_VIDEO
};

static void stop_local_guests(SDL_AudioDeviceID device, unsigned count, bool have_frame[]) {
    if (device) set_audio_players(device, 1);
    switch_local_net_set_players(0);
    guest_set_local_players(0);
    for (unsigned player = 1; player < count; player++) {
        guest_local_stop(player);
        local_video[player].reset();
        have_frame[player] = false;
        port_log("Stopped local Player %u", player + 1);
    }
}

static int local_scale(unsigned players, bool wireless_play, const SwitchOptions *options) {
    int split_scale = options->value[OPTION_LOCAL_RESOLUTION];
    int scale = players && split_scale ? split_scale : options->value[OPTION_RESOLUTION];
    return players || wireless_play ? SDL_min(scale, SWITCH_MULTIPLAYER_SCALE_MAX) : scale;
}

static const uint8_t *load_mod_rom(const char *path, uint32_t *size) {
    return port_rom_open(path) ? hapi_rom(size) : NULL;
}

static bool get_nro_path(const char *launched_path, char *path, size_t capacity) {
    int length;
    if (launched_path && !strncmp(launched_path, "sdmc:/", 6))
        length = snprintf(path, capacity, "%s", launched_path);
    else if (launched_path && *launched_path == '/')
        length = snprintf(path, capacity, "sdmc:%s", launched_path);
    else {
        length = snprintf(path, capacity, "%s/" MKDS_NRO_NAME, switch_data_dir());
        if (access(path, F_OK) != 0) length = snprintf(path, capacity, "%s/MKDS_RE_NX.nro", switch_data_dir());
    }
    struct stat st;
    return length >= 0 && (size_t) length < capacity && !strchr(path, '"') &&
           !stat(path, &st) && S_ISREG(st.st_mode);
}

static bool restart_with_mod(const char *launched_path, const char *name, SwitchOptions *options, SwitchMods *mods) {
    char path[512], args[sizeof(path) + 2];
    if (!get_nro_path(launched_path, path, sizeof(path))) {
        snprintf(mods->status, sizeof(mods->status), "Could not find the NRO to restart.");
        return false;
    }
    snprintf(args, sizeof(args), "\"%s\"", path);
    if (R_FAILED(envSetNextLoad(path, args))) {
        snprintf(mods->status, sizeof(mods->status), "This homebrew loader cannot restart the game.");
        return false;
    }
    SwitchOptions updated = *options;
    strcpy(updated.active_mod, name);
    if (!switch_options_save(&updated)) {
        snprintf(mods->status, sizeof(mods->status), "Could not save your mod selection.");
        return false;
    }
    *options = updated;
    return true;
}

#define MKDS_RETRY_NRO_ARG "--mkds-retry-nro-address"

// A heap or alias reservation survives an NRO reload. Only restart a HOME
// title whose forwarder explicitly names this NRO, never a title override.
static bool restart_forwarder(const char *launched_path, const char *marker) {
    char path[512], target[512] = {0};
    if (!get_nro_path(launched_path, path, sizeof(path)) ||
        R_FAILED(romfsMountFromCurrentProcess("forwarder"))) return false;
    FILE *file = fopen("forwarder:/nextNroPath", "rb");
    size_t size = 0;
    if (file) {
        size = fread(target, 1, sizeof(target), file);
        fclose(file);
    }
    romfsUnmount("forwarder");
    if (!size || size == sizeof(target) ||
        strcasecmp(target, target[0] == '/' ? path + 5 : path)) return false;

    // The new process gets fresh arguments. Leave a one-shot marker on SD
    // so a persistent mapping error cannot cause an endless restart loop.
    file = fopen(marker, "wx");
    if (!file || fclose(file)) return false;
    port_log("Retrying MKDS once in a new HOME process.");
    Result rc = appletRequestLaunchApplication(0, NULL);
    if (R_SUCCEEDED(rc)) return true;
    unlink(marker);
    port_log("Could not relaunch the MKDS forwarder (%#x)", rc);
    return false;
}

static bool nro_overlaps_game_memory(void) {
    extern void _start(void);
    const uintptr_t start = (uintptr_t) _start;
    if (start >= PORT_SWITCH_FIXED_END) return false;
    const NroHeader *header = (const NroHeader *) (start + sizeof(NroStart));
    if (header->magic != NROHEADER_MAGIC) return false;
    const uintptr_t size = ((uintptr_t) header->size + header->bss_size + 0xfff) & ~(uintptr_t) 0xfff;
    return start + size > PORT_SWITCH_FIXED_START;
}

int main(int argc, char **argv) {
    bool retried = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], MKDS_RETRY_NRO_ARG) == 0) retried = true;
    }
#ifdef MKDS_PROFILE
    bool sweep_split_scale = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "split-scale-sweep") == 0) sweep_split_scale = true;
    }
#endif
    PadState pads[SWITCH_MAX_LOCAL_PLAYERS];
    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);
    padInitializeDefault(&pads[0]);
    padInitialize(&pads[1], HidNpadIdType_No2);
    padInitialize(&pads[2], HidNpadIdType_No3);
    padInitialize(&pads[3], HidNpadIdType_No4);
    hidInitializeTouchScreen();
    const char *data_directory = switch_data_dir();
    mkdir(data_directory, 0777);
    snprintf(s_boot_log_path, sizeof(s_boot_log_path), "%s/boot.log", data_directory);
    snprintf(s_crash_log_path, sizeof(s_crash_log_path), "%s/crash.log", data_directory);
    char retry_marker[128];
    snprintf(retry_marker, sizeof(retry_marker), "%s/.forwarder-retry", data_directory);
    if (unlink(retry_marker) == 0) retried = true;
    if (!retried) {
        FILE *log = fopen(s_boot_log_path, "w");
        if (log) fclose(log);
    }
    port_log("MKDS_RE_NX starting");

    if (appletGetAppletType() == AppletType_LibraryApplet)
        return startup_error(&pads[0], "Hold R while launching a game to open full-memory hbmenu.");
    // Close the title normally. A mod restart returns to the loader after releasing the game mappings.
    __nx_applet_exit_mode = 1;
    // The full four-player window includes gaps. If a reload isn't available,
    // try the actual mappings before reporting an error.
    if (!retried && argc > 0 && envHasArgv() && nro_overlaps_game_memory()) {
        char path[512], args[2048];
        int length = snprintf(args, sizeof(args), "%s " MKDS_RETRY_NRO_ARG, (const char *) envGetArgv());
        if (length >= 0 && (size_t) length < sizeof(args) && get_nro_path(argv[0], path, sizeof(path)) &&
            R_SUCCEEDED(envSetNextLoad(path, args))) {
            port_log("The loader placed MKDS in the guest address range. Asking it to reload MKDS once.");
            __nx_applet_exit_mode = 0;
            return 0;
        }
    }
    if (!guest_load() || !port_mem_init()) {
        if (!retried && nx_low_map_failed() && argc > 0 &&
            restart_forwarder(argv[0], retry_marker)) return 0;
        return startup_error(&pads[0], "Could not map game memory. Close MKDS and reopen it from HOME.");
    }

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0)
        return startup_error(&pads[0], SDL_GetError());
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_Window *window = SDL_CreateWindow("MKDS_RE_NX", 0, 0, 1280, 720, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN);
    SDL_GLContext context = window ? SDL_GL_CreateContext(window) : NULL;
    if (!context) return startup_error(&pads[0], SDL_GetError());
    // The guest already drives a 59.826 Hz clock. A second swap wait can
    // leave a completed frame queued until the next display refresh.
    bool present_on_game_frame = SDL_GL_SetSwapInterval(0) == 0;
    if (!present_on_game_frame) SDL_GL_SetSwapInterval(1);
    port_log("Presentation: %s", present_on_game_frame ? "timed game frames" : "display paced");
    port_log("OpenGL ES renderer: %s (%s)", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    present_init();
    if (!switch_overlay_init()) return startup_error(&pads[0], "Could not initialize the settings overlay.");

    SwitchOptions options;
    switch_options_load(&options);
    SwitchMods mods = {0};
    switch_mod_scan(&mods, data_directory);
    OptionMenu menu = {0};
    bool mod_failed = false, restart = false;
    char data_path[SWITCH_MOD_PATH_SIZE];
    if (*options.active_mod) {
        int width, height;
        SDL_GL_GetDrawableSize(window, &width, &height);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        switch_overlay_draw(&menu, &options, &mods, "Loading mod...", width, height, -1,
                            -1, false, false, false, false, NULL, 0, NULL);
        SDL_GL_SwapWindow(window);
        bool cache_hit;
        uint64_t start = hapi_now_ns();
        const char *error = switch_mod_prepare(data_directory, options.active_mod, load_mod_rom,
                                               &mods.ctgp_nitro_110, &cache_hit);
        if (!error) port_log("Mod ROM: %s in %u ms", cache_hit ? "cache hit" : "patched",
                             (unsigned) ((hapi_now_ns() - start) / 1000000));
        if (error) {
            mods.ctgp_nitro_110 = false;
            mod_failed = true;
            port_log("Mod %s: %s", options.active_mod, error);
            snprintf(mods.status, sizeof(mods.status), "%s", error);
            options.active_mod[0] = '\0';
            menu.dirty = !switch_options_save(&options);
        }
    }
    if (*options.active_mod) {
        port_log("Active mod: %s", options.active_mod);
        snprintf(data_path, sizeof(data_path), "%s/Mods/%s.sav", data_directory, options.active_mod);
    } else {
        snprintf(data_path, sizeof(data_path), "%s/mkds.nds", data_directory);
        if (!port_rom_open(data_path))
            return startup_error(&pads[0], "Place the European Mario Kart DS ROM at /switch/MKDS_RE_NX/mkds.nds.");
        snprintf(data_path, sizeof(data_path), "%s/mkds.sav", data_directory);
    }
    port_save_set_path(data_path);
    enum SwitchModKind mod_kind = SWITCH_MOD_NONE;
    if (*options.active_mod) mod_kind = mods.ctgp_nitro_110 ? SWITCH_MOD_CTGP_NITRO_110 : SWITCH_MOD_ASSETS;
    guest_set_mod_kind(mod_kind);

    SDL_AudioSpec audio = {0};
    SDL_AudioSpec requested = {.freq = 48000, .format = AUDIO_S16SYS, .channels = 2, .samples = 1024,
                               .callback = audio_callback, .userdata = &audio};
    SDL_AudioDeviceID device = SDL_OpenAudioDevice(NULL, 0, &requested, &audio, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!device) return startup_error(&pads[0], SDL_GetError());
    port_log("Audio: %s, %d Hz", SDL_GetCurrentAudioDriver(), audio.freq);

    extern void *host_low_alloc(size_t size);
    PortInput *input = host_low_alloc(SWITCH_MAX_LOCAL_PLAYERS * sizeof(*input));
    if (!input) return startup_error(&pads[0], "Could not allocate the game input buffer.");
    *input = (PortInput) {0};
    guest_input_set(input);
    gl3d_set_texture_filter(options.value[OPTION_FILTER]);
    set_audio_levels(&options);
    port_log("3D resolution: %dx", options.value[OPTION_RESOLUTION]);
    float camera_aspect = options.value[OPTION_SOLO_WIDESCREEN] ? WIDESCREEN_ASPECT : DS_SCREEN_ASPECT;
    set_race_camera(camera_aspect);
    gpu2d_start_worker();
    present_start_worker();
    guest_start_game();
    bool have_frame = false, have_audio = false;
    unsigned local_count = 0;
    bool loaded[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    bool failed[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    bool have_local_frame[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    int guest_scenes[SWITCH_MAX_LOCAL_PLAYERS];
    bool suppress_local_input[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    bool race_grid = false;
    bool multiplayer_bottom[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    FourPlayerResolution four_resolution = {0};
    bool driving = false;
    MinimapInput minimaps[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    bool controller_setup = false, lan_unavailable = false;
    unsigned controllers_ready = 0;
    uint64_t blocked_buttons = 0;
    uint64_t previous_buttons = 0;
    uint64_t previous_controller_buttons[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    bool blocked_touch = false;
    int last_scene = -1;
    const FrameSnapshot *display_frames[SWITCH_MAX_LOCAL_PLAYERS] = {0};
    const uint64_t counter_hz = SDL_GetPerformanceFrequency();
    uint64_t fps_start = SDL_GetPerformanceCounter();
    uint64_t mod_notice_until = mod_failed ? fps_start + 8 * counter_hz : 0;
    unsigned fps_frames = 0;
    int fps = -1;
    uint64_t last_swap = fps_start;
#ifdef MKDS_PROFILE
    FrameProfile profile = {0};
    SplitProfile split_profile = {0};
    uint64_t last_frame_number = 0;
    uint64_t split_benchmark_start = 0;
    int last_split_scale = 0, last_split_scene = -1;
#endif
    while (appletMainLoop()) {
        SDL_PumpEvents();
        uint64_t player_held[SWITCH_MAX_LOCAL_PLAYERS];
        uint64_t all_held = 0;
        uint16_t player_game[SWITCH_MAX_LOCAL_PLAYERS], all_game = 0;
        uint64_t capture_buttons = 0;
        enum SwitchController capture_controller = CONTROLLER_FULL;
        bool turbo_pressed = false, exit_pressed = false;
        bool menu_shortcut = false, screen_shortcut = false, screen_held = false;
        bool multiplayer_shortcut[SWITCH_MAX_LOCAL_PLAYERS] = {0};
        bool map_held[SWITCH_MAX_LOCAL_PLAYERS] = {0};
        for (unsigned player = 0; player < SWITCH_MAX_LOCAL_PLAYERS; player++) {
            PadState *pad = &pads[player];
            padUpdate(pad);
            player_held[player] = game_buttons(pad);
            uint32_t style = padGetStyleSet(pad);
            enum SwitchController controller = style == HidNpadStyleTag_NpadJoyLeft || style == HidNpadStyleTag_NpadJoyRight
                                                   ? CONTROLLER_SIDEWAYS : CONTROLLER_FULL;
            uint64_t held_buttons = controller_buttons(padGetButtons(pad), player_held[player], controller);
            uint64_t pressed = held_buttons & ~previous_controller_buttons[player];
            previous_controller_buttons[player] = held_buttons;
            bool primary = !local_count || player == 0;
            bool player_driving = local_count && player ? display_frames[player] && display_frames[player]->driving : driving;
            uint32_t enabled = CONTROL_GAME_MASK | CONTROL_BIT(CONTROL_SCREEN);
            if (last_scene == 2) enabled |= CONTROL_BIT(CONTROL_MAP);
            if (primary) enabled |= CONTROL_BIT(CONTROL_SETTINGS);
            if (!player && !menu.open) enabled |= CONTROL_BIT(CONTROL_EXIT);
            if (!local_count && player_driving && options.value[OPTION_TURBO]) enabled |= CONTROL_BIT(CONTROL_TURBO);
            uint32_t actions = switch_resolve_controls(&options.bindings, controller, held_buttons, enabled, player_driving,
                                                       options.value[OPTION_SWAP_SHOULDERS]);
            if (actions & CONTROL_BIT(CONTROL_SETTINGS)) {
                menu_shortcut |= (pressed & switch_binding(&options.bindings, controller, CONTROL_SETTINGS)) != 0;
            }
            if (actions & CONTROL_BIT(CONTROL_SCREEN)) {
                bool screen_pressed = (pressed & switch_binding(&options.bindings, controller, CONTROL_SCREEN)) != 0;
                multiplayer_shortcut[player] = screen_pressed;
                if (primary) {
                    screen_shortcut |= screen_pressed;
                    screen_held = true;
                }
            }
            map_held[local_count ? player : 0] |= (actions & CONTROL_BIT(CONTROL_MAP)) != 0;
            turbo_pressed |= (actions & CONTROL_BIT(CONTROL_TURBO)) != 0;
            exit_pressed |= (actions & CONTROL_BIT(CONTROL_EXIT)) != 0 &&
                            (pressed & switch_binding(&options.bindings, controller, CONTROL_EXIT)) != 0;
            if (!player) {
                capture_buttons = held_buttons;
                capture_controller = controller;
            }
            player_game[player] = switch_game_controls(actions);
            all_game |= player_game[player];
            all_held |= player_held[player];
        }
        uint64_t held = local_count ? player_held[0] : all_held;
        uint16_t game_held = local_count ? player_game[0] : all_game;
        uint64_t down = held & ~previous_buttons;
        previous_buttons = held;
        if (exit_pressed && !controller_setup) break;
        int group_request = guest_group_state(0);
        bool wireless_play = display_frames[0] && display_frames[0]->net;
        bool multiplayer = local_count || wireless_play || group_request != SWITCH_GROUP_IDLE;
        float next_aspect = local_count == 2 ? STACKED_RACE_ASPECT :
            (local_count || options.value[OPTION_SOLO_WIDESCREEN]) ? WIDESCREEN_ASPECT : DS_SCREEN_ASPECT;
        if (next_aspect != camera_aspect) {
            camera_aspect = next_aspect;
            set_race_camera(camera_aspect);
        }
        bool request_local = !menu.open && !controller_setup && group_request == SWITCH_GROUP_LOCAL_REQUESTED;
        bool request_lan = !menu.open && group_request == SWITCH_GROUP_LAN_REQUESTED;
        bool finish_setup = controller_setup && (down & HidNpadButton_B);
        unsigned paired = 0;
        if (controller_setup) {
            controllers_ready = local_controller_count(pads);
            if (!finish_setup && controllers_ready >= 2 && (down & HidNpadButton_A)) {
                paired = controllers_ready;
                finish_setup = true;
            }
        }
        if (request_local || request_lan) {
            if (local_count) stop_local_guests(device, local_count, have_local_frame);
            local_count = 0;
            lan_unavailable = false;
        }
        if (request_local) {
            switch_lan_stop();
            if (!can_open_controller_applet()) {
                paired = local_controller_count(pads);
                controllers_ready = paired;
                controller_setup = paired < 2;
                if (controller_setup) port_log("Waiting for controllers paired through HOME");
            } else {
                *input = (PortInput) {0};
                guest_input_set(input);
                guest_set_paused(true);
                if (have_frame) SDL_PauseAudioDevice(device, 1);
                glFinish();
                paired = pair_local_controllers();
                guest_set_paused(false);
                if (have_frame) SDL_PauseAudioDevice(device, 0);
                controllers_ready = paired;
                controller_setup = paired == 1;
                all_held = 0;
                for (unsigned player = 0; player < SWITCH_MAX_LOCAL_PLAYERS; player++) {
                    padUpdate(&pads[player]);
                    all_held |= game_buttons(&pads[player]);
                }
                held = previous_buttons = all_held;
            }
            finish_setup = !controller_setup;
        }
        if (finish_setup || request_lan) {
            for (unsigned player = 1; player < paired; player++) {
                port_log("Loading local Player %u", player + 1);
                if (!failed[player]) failed[player] = !guest_local_load(player);
                if (failed[player]) {
                    port_log("Could not load local Player %u", player + 1);
                    paired = player >= 2 ? player : 0;
                    break;
                }
                if (!loaded[player]) {
                    local_video[player].init();
                    local_video[player].start_worker();
                    local_video[player].set_texture_filter(options.value[OPTION_FILTER]);
                    loaded[player] = true;
                }
            }
            local_count = paired >= 2 ? paired : 0;
            camera_aspect = local_count == 2 ? STACKED_RACE_ASPECT :
                (local_count || options.value[OPTION_SOLO_WIDESCREEN]) ? WIDESCREEN_ASPECT : DS_SCREEN_ASPECT;
            set_race_camera(camera_aspect);
            guest_set_local_players(local_count);
            switch_local_net_set_players(local_count);
            if (local_count) port_log("Starting %u-player group at %dx resolution", local_count,
                                      local_scale(local_count, false, &options));
            bool lan_host = request_lan && switch_lan_start();
            if (lan_host) port_log("Starting Switch-to-Switch group");
            lan_unavailable = request_lan && !lan_host;
            if (lan_unavailable) port_log("Switch-to-Switch could not open LAN transport");
            for (unsigned player = 1; player < local_count; player++) {
                guest_local_share_unlocks(player);
                guest_set_group_state(player, SWITCH_GROUP_ACCEPTED);
                input[player] = (PortInput) {0};
                guest_local_input(player, &input[player]);
                guest_local_start(player);
                display_frames[player] = NULL;
                suppress_local_input[player] = true;
                guest_scenes[player] = -1;
            }
            set_audio_players(device, local_count);
            if (finish_setup && !local_count) switch_lan_start();
            guest_set_group_state(0, local_count || lan_host ? SWITCH_GROUP_ACCEPTED : SWITCH_GROUP_IDLE);
            controller_setup = false;
            blocked_buttons = game_held;
            previous_buttons = held;
            blocked_touch = true;
            continue;
        }
        bool toggle_menu = !controller_setup && !menu.binding && (menu_shortcut || (menu.open && (down & HidNpadButton_B)));
        if (toggle_menu) {
            menu.open = !menu.open;
            if (menu.open) {
                switch_mod_scan(&mods, data_directory);
                switch_menu_input(&menu, &options, 0, capture_buttons, capture_controller, mods.count, multiplayer);
                *input = (PortInput) {0};
                guest_input_set(input);
                guest_set_paused(true);
                for (unsigned player = 1; player < local_count; player++) guest_local_pause(player, true);
                if (have_frame) SDL_PauseAudioDevice(device, 1);
            } else {
                blocked_buttons = game_held;
                for (unsigned player = 1; player < local_count; player++) suppress_local_input[player] = true;
                blocked_touch = true;
                if (menu.dirty) {
                    menu.dirty = !switch_options_save(&options);
                    if (menu.dirty) port_log("Could not save settings.");
                }
                guest_set_paused(false);
                for (unsigned player = 1; player < local_count; player++) guest_local_pause(player, false);
                if (have_frame) SDL_PauseAudioDevice(device, 0);
                fps_start = SDL_GetPerformanceCounter();
                fps_frames = 0;
                fps = -1;
            }
        } else if (menu.open) {
            enum SwitchOption changed = switch_menu_input(&menu, &options, down, capture_buttons,
                                                          capture_controller, mods.count, multiplayer);
            if (changed == OPTION_MOD_SELECT) {
                const char *name = menu.row ? mods.files[menu.row - 1] : "";
                if (!strcasecmp(name, options.active_mod)) name = "";
                if ((*name || *options.active_mod) && restart_with_mod(argc ? argv[0] : NULL, name, &options, &mods)) {
                    menu.dirty = false;
                    restart = true;
                    break;
                }
            } else if (changed == OPTION_LAYOUT && last_scene == 2 && !local_count) {
                options.value[OPTION_SOLO_WIDESCREEN] = 0;
            } else if (changed == OPTION_RESOLUTION || changed == OPTION_LOCAL_RESOLUTION) {
                int scale = local_scale(local_count, multiplayer, &options);
                present_set_scale(scale);
                for (unsigned player = 1; player < local_count; player++) local_video[player].set_scale(scale);
                port_log("3D resolution: %dx", scale);
            } else if (changed == OPTION_FILTER) {
                gl3d_set_texture_filter(options.value[OPTION_FILTER]);
                for (unsigned player = 1; player < SWITCH_MAX_LOCAL_PLAYERS; player++) {
                    if (loaded[player]) local_video[player].set_texture_filter(options.value[OPTION_FILTER]);
                }
            } else if (changed >= OPTION_VOLUME && changed <= OPTION_LOCAL_EFFECTS) {
                set_audio_levels(&options);
            } else if (changed == OPTION_MINIMAP) {
                memset(minimaps, 0, sizeof(minimaps));
            }
        }

        int width, height, layouts[SWITCH_MAX_LOCAL_PLAYERS][8];
        SDL_GL_GetDrawableSize(window, &width, &height);
#ifdef MKDS_PROFILE
        uint64_t before = SDL_GetPerformanceCounter();
        unsigned missed = 0;
#endif
        const FrameSnapshot *frame = guest_frame_acquire();
        if (frame) display_frames[0] = frame;
        const FrameSnapshot *local_frames[SWITCH_MAX_LOCAL_PLAYERS] = {frame};
        if (frame) {
            driving = frame->driving;
            if (frame->scene != last_scene) {
                last_scene = frame->scene;
                lan_unavailable = false;
                port_log("Scene %d, game frame %llu", last_scene, (unsigned long long) frame->number);
                if (last_scene == 0) {
                    switch_lan_stop();
                    if (local_count) stop_local_guests(device, local_count, have_local_frame);
                    guest_set_group_state(0, SWITCH_GROUP_IDLE);
                    local_count = 0;
                } else if (last_scene == 6 && !local_count) {
                    if (switch_lan_start()) port_log("Switch-to-Switch discovery listening");
                }
            }
            for (unsigned player = 1; player < local_count; player++) {
                local_frames[player] = guest_local_frame(player);
                if (local_frames[player]) display_frames[player] = local_frames[player];
                if (local_frames[player] && local_frames[player]->scene != guest_scenes[player]) {
                    guest_scenes[player] = local_frames[player]->scene;
                    port_log("Player %u scene %d", player + 1, guest_scenes[player]);
                }
            }
            bool next_grid = last_scene == 2 && (local_count >= SWITCH_SHARED_MAP_PLAYERS ||
                             (local_count == 2 && display_frames[1] && display_frames[1]->scene == 2));
            if (next_grid && !race_grid) port_log("%u-player race grid active", local_count);
            race_grid = next_grid;
            unsigned previous_route = atomic_load_explicit(&s_audio_route, memory_order_relaxed);
            unsigned route = switch_race_audio_route(display_frames, local_count, previous_route);
            if (route != previous_route) {
                atomic_store_explicit(&s_audio_route, route, memory_order_relaxed);
                if (local_count && last_scene == 2) {
                    unsigned owner = route >> RACE_AUDIO_MUSIC_SHIFT;
                    port_log("One Switch race music: Player %u, lap %u", owner + 1, display_frames[owner]->race_lap);
                }
            }
        }
        wireless_play = display_frames[0] && display_frames[0]->net;
        bool wide_race = camera_aspect > DS_SCREEN_ASPECT && last_scene == 2 && !local_count;
        bool wide_two_player = race_grid && local_count == 2;
        unsigned race_panels[SWITCH_MAX_LOCAL_PLAYERS] = {0};
        unsigned visible_race_panels = 0;
        for (unsigned player = 0; player < (local_count ? local_count : 1); player++) {
            race_panels[player] = gpu2d_race_panel_layers(display_frames[player]);
            visible_race_panels |= race_panels[player];
        }
        bool player_panels = wide_two_player && (visible_race_panels & RACE_PANEL_STANDINGS);
        bool four_player_race = race_grid && local_count == SWITCH_MAX_LOCAL_PLAYERS;
        int map_mode = options.value[OPTION_MINIMAP];
        bool peek_bottom[SWITCH_MAX_LOCAL_PLAYERS] = {0};
        bool any_map_peek = false;
        if (!menu.open && (!four_player_race || map_mode == MINIMAP_CENTER || map_mode == MINIMAP_HIDDEN)) {
            for (unsigned player = 0; player < (local_count ? local_count : 1); player++) {
                peek_bottom[player] = map_held[player] && !race_panels[player];
                any_map_peek |= peek_bottom[player];
            }
        }
        bool show_wide_bottom = wide_race && screen_held && !menu.open;
        bool screen_changed = false;
        bool can_swap = !menu.open && !toggle_menu && !controller_setup;
        // Widescreen uses hold-to-peek instead of latching a screen swap.
        bool wireless_race = !local_count && wireless_play && last_scene == 2 && !wide_race;
        if (!race_grid && !wireless_race) memset(multiplayer_bottom, 0, sizeof(multiplayer_bottom));
        if (can_swap && (race_grid || wireless_race)) {
            for (unsigned player = 0; player < SWITCH_MAX_LOCAL_PLAYERS; player++) {
                if (!multiplayer_shortcut[player] || (local_count && player >= local_count)) continue;
                multiplayer_bottom[local_count ? player : 0] ^= true;
                screen_changed = true;
                if (!local_count) break;
            }
        }
        if (can_swap && screen_shortcut && !local_count && !wireless_play && !wide_race &&
            group_request == SWITCH_GROUP_IDLE) {
            options.value[OPTION_SWAP_SCREENS] ^= 1;
            menu.dirty = true;
            screen_changed = true;
        }
        if (screen_changed) blocked_touch = true;
        bool right_map = wide_two_player && !visible_race_panels && !any_map_peek && !menu.open &&
                         !multiplayer_bottom[0] && !multiplayer_bottom[1];
        if (local_count) {
            switch_local_layout(local_count, race_grid, player_panels, width, height, layouts);
            for (unsigned player = 0; player < local_count; player++) {
                if (multiplayer_bottom[player] || (race_grid && peek_bottom[player]) ||
                    (race_grid && (race_panels[player] & RACE_PANEL_STANDINGS) && !layouts[player][6])) {
                    switch_show_bottom_in_view(layouts[player]);
                } else if (race_grid && !player_panels && race_panels[player] == RACE_PANEL_CHOICES) {
                    switch_show_race_panel(layouts[player], true);
                }
            }
        } else if (show_wide_bottom || peek_bottom[0]) {
            switch_screen_layout(LAYOUT_BOTTOM_ONLY, width, height, layouts[0]);
        } else if (wide_race) {
            const int fullscreen[8] = {0, 0, width, height};
            memcpy(layouts[0], fullscreen, sizeof(fullscreen));
        } else {
            switch_display_layout(&options, width, height, layouts[0]);
            if (wireless_race && multiplayer_bottom[0]) {
                switch_screen_layout(layouts[0][2] ? LAYOUT_BOTTOM_ONLY : LAYOUT_TOP_ONLY, width, height, layouts[0]);
            }
        }
        if (!local_count && !menu.open && race_panels[0] && layouts[0][2] > 0 && !layouts[0][6]) {
            switch_show_race_panel(layouts[0], race_panels[0] == RACE_PANEL_CHOICES);
        }
        unsigned race_hud = 0;
        if (last_scene == 2 && !local_count && !menu.open && layouts[0][2] > 0 && !layouts[0][6]) {
            if (options.value[OPTION_SOLO_RACE_HUD]) {
                race_hud = SWITCH_HUD_MAP;
                if (options.value[OPTION_RANK_LIST]) race_hud |= SWITCH_HUD_RANK_LIST;
                if (options.value[OPTION_RACE_TIMER]) race_hud |= SWITCH_HUD_TIMER;
            }
            if (options.value[OPTION_RACE_TIMER] && options.value[OPTION_SMALL_RACE_TIMER] &&
                display_frames[0] && display_frames[0]->race_lap) {
                race_hud |= SWITCH_HUD_SMALL_TIMER;
            }
        }

        bool center_map = four_player_race && map_mode == MINIMAP_CENTER && !menu.open &&
                          !visible_race_panels && !any_map_peek && !multiplayer_bottom[0];
        uint64_t now = SDL_GetPerformanceCounter();
        bool show_minimap[SWITCH_MAX_LOCAL_PLAYERS] = {0};
        if (four_player_race && map_mode != MINIMAP_CENTER) {
            for (unsigned player = 0; player < local_count; player++) {
                bool held_map = map_held[player];
                if (map_mode != MINIMAP_HOLD_OR_PIN) {
                    minimaps[player].full_course = map_mode == MINIMAP_ALWAYS;
                    show_minimap[player] = !menu.open && layouts[player][2] && !race_panels[player] &&
                        (map_mode == MINIMAP_ALWAYS || (map_mode == MINIMAP_HOLD && held_map));
                    continue;
                }
                if (menu.open) {
                    minimaps[player].held = held_map;
                    minimaps[player].last_press = 0;
                } else {
                    update_minimap_input(&minimaps[player], held_map, now, counter_hz * 3 / 10);
                    show_minimap[player] = layouts[player][2] && !race_panels[player] &&
                                            (held_map || minimaps[player].full_course);
                }
            }
        } else {
            memset(minimaps, 0, sizeof(minimaps));
        }
        if (controller_setup) {
            *input = (PortInput) {0};
            guest_input_set(input);
        } else if (!menu.open) {
            blocked_buttons &= game_held;
            read_input(input, game_held & ~blocked_buttons, turbo_pressed, layouts[0], width, height, &options,
                       driving, !local_count);
            if (blocked_touch) {
                HidTouchScreenState state;
                blocked_touch = hidGetTouchScreenStates(&state, 1) && state.count > 0;
                input->touching = false;
            }
            if (center_map || right_map) input->buttons |= SWITCH_MAP_CENTER;
            else if (four_player_race && layouts[0][2] && !race_panels[0])
                input->buttons |= minimaps[0].full_course ? SWITCH_MAP_FULL : SWITCH_MAP_NEARBY;
            else if (race_hud) input->buttons |= SWITCH_MAP_SOLO_HUD;
            guest_input_set(input);
            for (unsigned player = 1; player < local_count; player++) {
                bool joining = guest_group_state(player) == SWITCH_GROUP_ACCEPTED;
                suppress_local_input[player] &= player_held[player] != 0;
                if (joining) input[player] = (PortInput) {0};
                else read_input(&input[player], suppress_local_input[player] ? 0 : player_game[player], false,
                                layouts[player], width, height, &options,
                                display_frames[player] && display_frames[player]->driving, false);
                if (blocked_touch) input[player].touching = false;
                if (four_player_race && !center_map && layouts[player][2] && !race_panels[player]) {
                    input[player].buttons |= minimaps[player].full_course ? SWITCH_MAP_FULL : SWITCH_MAP_NEARBY;
                }
                guest_local_input(player, &input[player]);
            }
        }
        now = SDL_GetPerformanceCounter();
        int split_scale = local_scale(local_count, wireless_play, &options);
        bool adaptive_four = four_player_race && split_scale == SWITCH_MULTIPLAYER_SCALE_MAX;
        if (adaptive_four) {
            if (!four_resolution.scale) {
                // Start at the smallest scale that covers the height of each view.
                four_resolution.scale = SDL_clamp((layouts[0][3] + 191) / 192, 1, split_scale);
                port_log("Four-player resolution target: up to %dx, starting at %dx", split_scale, four_resolution.scale);
            }
            split_scale = four_resolution.scale;
        } else {
            four_resolution = (FourPlayerResolution) {0};
        }
#ifdef MKDS_PROFILE
        if (last_scene != 2) split_benchmark_start = 0;
        if (sweep_split_scale && local_count == 2 && last_scene == 2 &&
            (split_benchmark_start || (frame && frame->driving))) {
            if (!split_benchmark_start) split_benchmark_start = now;
            uint64_t elapsed = (now - split_benchmark_start) / counter_hz;
            split_scale = elapsed < 8 ? 2 : elapsed < 16 ? 1 : elapsed < 24 ? 4 : split_scale;
        }
        if (local_count && (last_split_scale != split_scale || last_split_scene != last_scene)) {
            last_split_scale = split_scale;
            last_split_scene = last_scene;
            split_profile = (SplitProfile) {0};
            profile = (FrameProfile) {0};
        }
#endif
        bool update_fps = !menu.open && now - fps_start >= counter_hz;
        if (present_on_game_frame && !frame && !toggle_menu && !screen_changed) {
            bool redraw = (menu.open || controller_setup) && (down || now - last_swap >= counter_hz / 60);
            if (!redraw) {
                SDL_Delay(1);
                continue;
            }
        }
        bool preparing[SWITCH_MAX_LOCAL_PLAYERS] = {0};
        if (frame) {
            float render_aspect = wide_race || race_grid ? camera_aspect : DS_SCREEN_ASPECT;
            present_set_wide(render_aspect);
            present_set_bottom_visible((!wide_race && !race_grid) || layouts[0][6] || race_hud ||
                                       center_map || right_map || show_minimap[0]);
            for (unsigned player = 1; player < local_count; player++) {
                if (!local_frames[player]) continue;
                local_video[player].set_wide(race_grid ? render_aspect : DS_SCREEN_ASPECT);
                local_video[player].set_bottom_visible(!race_grid || layouts[player][6] || show_minimap[player]);
                preparing[player] = local_video[player].prepare(local_frames[player], split_scale);
            }
#ifdef MKDS_PROFILE
            if (last_frame_number) missed = frame->number - last_frame_number - 1;
            last_frame_number = frame->number;
#endif
            // At 8x, submit 3D while the worker builds the DS screen layers.
            if ((local_count >= SWITCH_SHARED_MAP_PLAYERS || split_scale == SWITCH_SOLO_SCALE_MAX) &&
                present_prepare(frame, split_scale)) {
                present_stage_3d(frame, split_scale);
                for (unsigned player = 1; player < local_count; player++) {
                    if (preparing[player]) local_video[player].stage_3d(local_frames[player], split_scale);
                }
                present_finish();
            } else {
                present_update(frame, split_scale);
            }
            if (!menu.open) fps_frames++;
            if (!have_frame) {
                port_log("First game frame: %llu", (unsigned long long) frame->number);
                if (!menu.open) SDL_PauseAudioDevice(device, 0);
                have_frame = true;
            }
        }
#ifdef MKDS_PROFILE
        uint64_t updated_views[SWITCH_MAX_LOCAL_PLAYERS] = {SDL_GetPerformanceCounter()};
#endif
        for (unsigned player = 1; player < local_count; player++) {
            if (local_frames[player]) {
                if (preparing[player]) local_video[player].finish();
                else local_video[player].update(local_frames[player], split_scale);
                have_local_frame[player] = true;
            }
#ifdef MKDS_PROFILE
            updated_views[player] = SDL_GetPerformanceCounter();
#endif
        }
        if (!have_audio && atomic_load_explicit(&s_audio_has_signal, memory_order_relaxed)) {
            port_log("Game audio is producing PCM samples");
            have_audio = true;
        }
#ifdef MKDS_PROFILE
        uint64_t updated = SDL_GetPerformanceCounter();
        uint64_t drawn_views[SWITCH_MAX_LOCAL_PLAYERS] = {0};
#endif
        if (local_count && have_frame) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            present_draw_region(layouts[0], 0, width, height);
            if (show_minimap[0]) present_draw_minimap(layouts[0], width, height, minimaps[0].full_course);
#ifdef MKDS_PROFILE
            drawn_views[0] = SDL_GetPerformanceCounter();
#endif
            for (unsigned player = 1; player < local_count; player++) {
                if (have_local_frame[player]) {
                    local_video[player].draw_region(layouts[player], 0, width, height);
                    if (show_minimap[player]) {
                        local_video[player].draw_minimap(layouts[player], width, height, minimaps[player].full_course);
                    }
                }
#ifdef MKDS_PROFILE
                drawn_views[player] = SDL_GetPerformanceCounter();
#endif
            }
            if (center_map || right_map) present_draw_shared_minimap(width, height, right_map);
        } else if (have_frame) {
            present_draw(layouts[0], width, height, 1.0f);
        } else {
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        if (race_hud && !present_draw_solo_race_hud(layouts[0], width, height, race_hud)) race_hud = 0;
        if (update_fps) {
            uint64_t elapsed = now - fps_start;
            fps = (int) ((fps_frames * counter_hz + elapsed / 2) / elapsed);
            fps_start = now;
            fps_frames = 0;
        }
        const char *mod_notice = now < mod_notice_until ? "Mod could not be loaded. See Settings > Mods." : NULL;
        switch_overlay_draw(&menu, &options, &mods, mod_notice, width, height, fps,
                            controller_setup ? (int) controllers_ready : -1,
                            lan_unavailable, last_scene == 9, race_grid, race_hud, display_frames,
                            local_count ? local_count : 1, layouts);
#ifdef MKDS_PROFILE
        uint64_t drawn = SDL_GetPerformanceCounter();
#endif
        if (present_on_game_frame && frame && !menu.open && !toggle_menu && !adaptive_four) pace_game_frame(frame);
#ifdef MKDS_PROFILE
        uint64_t queued = SDL_GetPerformanceCounter();
#endif
        SDL_GL_SwapWindow(window);
        last_swap = SDL_GetPerformanceCounter();
        if (adaptive_four && frame && frame->driving && !menu.open) {
            tune_four_player_resolution(&four_resolution, local_frames, last_swap - now, counter_hz);
        } else if (adaptive_four) {
            four_resolution = (FourPlayerResolution) {.scale = four_resolution.scale};
        }
#ifdef MKDS_PROFILE
        if (local_count && have_frame && !menu.open) {
            profile_split_frame(&split_profile, local_count, local_frames, split_scale, last_scene,
                                before, now, updated_views, drawn_views, drawn, queued, last_swap, counter_hz);
        } else if (have_frame && !menu.open) {
            profile_frame(&profile, frame, missed, last_scene, split_scale, before, updated, drawn, queued, last_swap,
                          counter_hz);
        } else {
            profile = (FrameProfile) {0};
            split_profile = (SplitProfile) {0};
        }
#endif
    }

    SDL_CloseAudioDevice(device);
    guest_set_paused(true);
    stop_local_guests(0, local_count, have_local_frame);
    switch_lan_stop();
    for (unsigned player = 1; player < SWITCH_MAX_LOCAL_PLAYERS; player++) {
        if (loaded[player]) local_video[player].stop_worker();
    }
    if (menu.dirty && !switch_options_save(&options)) port_log("Could not save settings.");
    if (restart) guest_stop_game();
    guest_save_flush();
    present_stop_worker();
    gpu2d_stop_worker();
    switch_overlay_quit();
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    free(mods.files);
    if (restart) {
        switch_sockets_shutdown();
        if (nx_unmap_low_all()) __nx_applet_exit_mode = 0;
        else return startup_error(&pads[0], "Restart failed. Reopen MKDS_RE_NX to apply your mod selection.");
    }
    return 0;
}
