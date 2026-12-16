"""Exercise Switch settings, wireless widescreen and race overlays with a host C compiler."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
platform = root / "port/platform"
switch = platform / "switch"
main = (switch / "main.c").read_text()
present = (platform / "gl/present.c").read_text()
overlay = (switch / "overlay.c").read_text()


def section(source, start, end):
    first = source.index(start)
    return source[first:source.index(end, first)]


test = r"""
#include <assert.h>
#define __SWITCH__
#include "options.c"
const char *const switch_controller_keys[CONTROLLER_COUNT] = {"full", "side"};
const char *const switch_control_keys[CONTROL_COUNT] = {0};
uint64_t switch_bindable_buttons(enum SwitchController controller) { return 0; }
bool switch_mod_name_valid(const char *name) { return false; }
bool host_write_file(const char *path, const void *data, uint32_t size) {
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(data, 1, size, f) == size);
    return fclose(f) == 0;
}
static SwitchOptions options;
static struct { int net, race_lap; } frame = {1, 1}, *display_frames[] = {&frame};
static struct { bool open; } menu;
static int layouts[1][8] = {{0, 0, 1280, 720}};
static int last_scene = 2, local_count, group_request;
#define set_race_camera(aspect) ((void)0)
""" + section(main, "#define DS_SCREEN_ASPECT", "static char s_boot_log_path") + """
static float camera_aspect;
static bool wide(bool screen_held, bool *peek, bool *swap) {
""" + section(main, "bool wireless_play =", "bool request_local =") + section(
    main, "bool wide_race =", "bool wide_two_player =") + section(
    main, "bool show_wide_bottom =", "bool screen_changed =") + section(
    main, "bool wireless_race =", "if (!race_grid && !wireless_race)") + """
    *peek = show_wide_bottom;
    *swap = wireless_race;
    return wide_race;
}
static unsigned hud(void) {
""" + section(main, "unsigned race_hud = 0;", "bool center_map =") + """
    return race_hud;
}
static struct { bool a_on_top, snap; } s_shown = {true, true};
static bool s_bottom_visible = true, s_alt;
static int timer, standings, map;
#define has_transparent_map(snap) true
#define bind_map_overlay(...) ((void)0)
#define set_plain(...) ((void)0)
#define glDisable(...) ((void)0)
static void draw_quad_uvv(float x, float y, float w, float h, int width, int height,
                          float u0, float u1, float v0, float v1) {
    if (u0 == 0) standings++;
    else if (v0 == 0) timer++;
    else map++;
}
""" + section(present, "bool present_draw_solo_race_hud(", "#endif") + """
typedef struct { bool driving; SwitchSpeedometer speedometer; } FrameSnapshot;
#define gpu2d_engine_a_on_top(frame) true
#define draw_speedometer(meter, right, top, scale) (speed++)
static int speed;
static void draw_speed(const SwitchOptions *options, unsigned race_hud) {
    FrameSnapshot snapshot = {.driving = true};
    const FrameSnapshot *frames[] = {&snapshot};
    int (*screens)[8] = layouts;
    int players = 1;
    bool race_grid = false, two_player_panels = false;
    float s_x, s_y, s_scale, solo_readout_bottom;
    for (unsigned player = 0; player < players; player++) {
""" + overlay[overlay.rindex("const FrameSnapshot *frame =", 0, overlay.index("if (race_hud & SWITCH_HUD_SMALL_TIMER)")):
              overlay.index("for (unsigned player =", overlay.index("if (race_hud & SWITCH_HUD_SMALL_TIMER)"))] + """
}
int main(void) {
    switch_options_load(&options);
    assert(options.value[OPTION_SPEEDOMETER] && options.value[OPTION_RACE_TIMER] && options.value[OPTION_RANK_LIST]);
    bool peek, swap;
    assert(wide(true, &peek, &swap) && peek && !swap && camera_aspect == WIDESCREEN_ASPECT);
    assert(wide(false, &peek, &swap) && !peek && !swap);
    last_scene = 1;
    assert(!wide(true, &peek, &swap) && !peek && !swap && !hud());
    last_scene = 2;
    switch_option_adjust(&options, OPTION_SOLO_WIDESCREEN, 1, true);
    assert(!wide(true, &peek, &swap) && !peek && swap && camera_aspect == DS_SCREEN_ASPECT);
    local_count = 2;
    assert(!wide(true, &peek, &swap) && camera_aspect == STACKED_RACE_ASPECT && !hud());
    local_count = 0;
    for (int i = 0; i < 32; ++i) {
        options.value[OPTION_SOLO_RACE_HUD] = !!(i & 1);
        options.value[OPTION_RACE_TIMER] = !!(i & 2);
        options.value[OPTION_SMALL_RACE_TIMER] = !!(i & 4);
        options.value[OPTION_RANK_LIST] = !!(i & 8);
        options.value[OPTION_SPEEDOMETER] = !!(i & 16);
        assert(switch_options_save(&options));
        SwitchOptions saved = options;
        switch_options_load(&options);
        assert(!memcmp(saved.value, options.value, sizeof(saved.value)));
        timer = standings = map = speed = 0;
        draw_speed(&options, hud());
        assert(speed == !!(i & 16));
        if (hud()) assert(present_draw_solo_race_hud(layouts[0], 1280, 720, hud()));
        assert(timer == ((i & 2) && (i & 5)));
        assert(standings == ((i & 1) && (i & 8)));
        assert(map == (i & 1));
    }
    layouts[0][6] = 256;
    assert(!hud());
}
"""

with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path / "switch.h").write_text(
        "enum { HidNpadButton_Minus=1, HidNpadButton_Plus=2, HidNpadButton_StickR=4, HidNpadButton_X=8 };\n")
    directory = path / "sdmc:/switch/MKDS_RE_NX"
    directory.mkdir(parents=True)
    (directory / "settings.ini").write_text("solo_widescreen=1\nsolo_race_hud=1\n")
    exe = path / "display"
    subprocess.run(["cc", "-O2", "-I", tmp, "-I", switch, "-I", platform / "include", "-x", "c", "-", "-o", exe],
                   input=test, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)
