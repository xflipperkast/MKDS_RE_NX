"""Change HID state across game ticks while the renderer is stalled."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
platform = root / "port/platform"
main = (platform / "switch/main.c").read_text()
controls = (platform / "switch/controls.c").read_text()
frame = (platform / "frame.c").read_text()
poll = main[main.index("static uint64_t game_buttons"):main.index("typedef struct MinimapInput")]
tick = frame[frame.index("    PortInput in;", frame.index("static void update_input_registers")):
             frame.index("    g_switch_cheat_input =")]
bits = sorted(set(re.findall(r"HidNpadButton_\w+", controls + poll)))
with tempfile.TemporaryDirectory() as tmp:
    directory = Path(tmp)
    (directory / "switch.h").write_text("enum {" + ",".join(
        f"{name}=1ULL<<{i}" for i, name in enumerate(bits)) + "};")
    source = r"""
#include <assert.h>
#define __SWITCH__
#include "switch/controls.c"
#include "switch_controls.h"
#define PORT_SWITCH
#define SWITCH_MAX_LOCAL_PLAYERS 4
enum { HidNpadStyleTag_NpadJoyLeft=1, HidNpadStyleTag_NpadJoyRight, HidNpadIdType_No2=1 };
typedef struct { int x,y; } HidAnalogStickState;
typedef struct { int index; } PadState;
static uint64_t held[4];
static uint64_t padGetButtons(PadState *p) { return held[p->index]; }
#define padGetStyleSet(p) 0
#define padGetStickPos(p,i) ((HidAnalogStickState){0})
#define padInitializeDefault(p) ((p)->index=0)
#define padInitialize(p,n) ((p)->index=(n))
#define padUpdate(p) ((void)0)
""" + poll + r"""
static PortInput published;
void port_input_get(PortInput *p) { *p = published; }
#define hapi_refresh_input switch_refresh_input
static uint16_t tick(void) {
""" + tick + r"""
#endif
    return in.buttons;
}
int main(void) {
    published.buttons = PAD_LEFT | SWITCH_MAP_SOLO_HUD;
    published.poll_race = true;
    held[0] = HidNpadButton_Right;
    assert(tick() == (PAD_RIGHT | SWITCH_MAP_SOLO_HUD));
    held[0] = 0;
    assert(tick() == SWITCH_MAP_SOLO_HUD);
    held[2] = HidNpadButton_R;
    published.swap_shoulders = published.auto_accel = true;
    assert(tick() == (PAD_L | PAD_A | SWITCH_MAP_SOLO_HUD));
    published.blocked_buttons = PAD_L;
    held[2] |= HidNpadButton_B;
    assert(tick() == (PAD_B | SWITCH_MAP_SOLO_HUD));
    published.bindings.chord[CONTROLLER_FULL][CONTROL_DRIFT] = HidNpadButton_X;
    held[2] = HidNpadButton_X;
    assert(tick() == (PAD_R | PAD_X | PAD_A | SWITCH_MAP_SOLO_HUD));
    published.poll_race = false;
    assert(tick() == published.buttons);
}
"""
    subprocess.run(["cc", "-I", tmp, "-I", platform, "-I", platform / "include",
                    "-I", root / "decomp/include", "-x", "c", "-", "-o", directory / "test"],
                   input=source, text=True, check=True)
    subprocess.run([directory / "test"], cwd=tmp, check=True)
