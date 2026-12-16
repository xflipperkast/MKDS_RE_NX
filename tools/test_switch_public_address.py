"""Replay a QR2 address challenge with the port's own scanner."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
qr = (root / "decomp/src/00/Lib/GameSpy/query_reporting.c").read_text()
scanner = (root / "port/guest/libc2.c").read_text().split("int sscanf(", 1)[1]
program = """
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#define sscanf guest_sscanf
typedef struct {
    u32 mPublicIp;
    u16 mPublicPort;
    void (*mPublicAddressCallback)(u32, u16, void *);
    void *mUserData;
} QueryRecord;
static int calls;
static void updated(u32 addr, u16 port, void *data) { calls++; }
int sscanf(""" + scanner.split("\n}", 1)[0] + "\n}\n" + qr[
    qr.index("void handle_public_address("):qr.index("void qr_build_partial_query_reply(")
] + """
int main(void) {
    QueryRecord r = {.mPublicAddressCallback=updated};
    handle_public_address(&r, "C0000201ABCD");
    assert(calls == 1 && r.mPublicIp == 0x010200c0u && r.mPublicPort == 0xabcd);
    handle_public_address(&r, "c0000201abcd");
    handle_public_address(&r, "C0000201AB");
    handle_public_address(&r, "C0000201zzzz");
    handle_public_address(&r, "C00002010000");
    assert(calls == 1);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "qr2"
    subprocess.run(["cc", "-I", root / "decomp/include", "-x", "c", "-", "-o", exe],
                   input=program, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)
