"""Round-trip Switch bars through the game's 16-frame signal history."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
wm = (root / "port/platform/wm7.c").read_text()
wcm = (root / "decomp/src/00/Lib/NitroWiFi/rssi_link_level.c").read_text()
src = """
#include <assert.h>
#include "types.h"
static u64 clock_ns;
static int signal, queries;
static int hapi_inet_bars(void) { queries++; return signal; }
static u64 now_ns(void) { return clock_ns; }
u8 gWcmRssiIndex, gWcmRssi[16];
""" + wm[wm.index("static u8 wfc_signal_bars"):wm.index("static void wfc_scan_result")] + wcm[
    wcm.index("u8 WCMi_GetRssiAverage"):
] + """
int main(void) {
    WCMi_ShelterRssi(50);
    assert(WcmGetLinkLevel() == 0);
    for (int i = 0; i < 8; i++) {
        signal = i % 4;
        clock_ns += 1000000000ull;
        for (int j = 0; j < 16; j++) WCMi_ShelterRssi(wfc_frame_rssi(wfc_signal_bars()));
        assert(WcmGetLinkLevel() == signal && queries == i + 1);
    }
    signal = -1;
    clock_ns += 1000000000ull;
    assert(wfc_signal_bars() == 3);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "signal"
    subprocess.run(["cc", "-O2", "-I", root / "decomp/include", "-x", "c", "-", "-o", exe],
                   input=src, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)
