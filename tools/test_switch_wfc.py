"""Exercise the Switch login handle and idle TCP session with a simulated clock."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1] / "decomp"
source = (root / "src/00/Lib/GameSpy/socket_calls.c").read_text()
wrapper = source[source.index("s32 CheckRcode("):source.index("s32 closesocket(")]
test = """
#include <assert.h>
#include "00/Lib/NitroWiFi/socket_validity.h"
static s32 GSINitroErrno, result;
static s32 SOC_Socket(s32 domain, s32 type, s32 protocol) { return result; }
""" + wrapper + """
int main(void) {
    result = (s32)0xa201a924u;
    assert(OpenNetSocket(2, 1, 0) == result);
    assert(GSINitroErrno == 0);
    result = -0x31;
    assert(OpenNetSocket(2, 1, 0) == -1);
    assert(GSINitroErrno == result);
    assert(CheckRcode(-0x1a, -1) == -1);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "wfc"
    subprocess.run(["cc", "-DPORT_SWITCH", "-I", root / "include", "-x", "c",
                    "-", "-o", exe], input=test, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)

    router = (root.parent / "port/platform/wfc.c").read_text()
    types = router[router.index("#define TCP_CONNS"):router.index("static void tcp_segment(")]
    start = router.index("static void poll_tcp(void) {")
    poll = router[start:router.index("// ----------------", start)]
    test = """
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "types.h"
""" + types + """
static u64 clock_ms;
static u64 now_ms(void) { return clock_ms; }
static void tcp_free(Tcp *t) { t->state = T_FREE; }
#define WFC_LOG 0
#define port_log(...) ((void)0)
#define tcp_reset(...) ((void)0)
#define tcp_segment(...) ((void)0)
#define hapi_inet_state(...) 0
#define hapi_inet_send(...) 0
static int incoming;
static int hapi_inet_recv(int sock, u8 *buf, u32 capacity, void *from) {
    int n = incoming;
    incoming = 0;
    return n;
}
#define OUT_FRAMES 32
static int s_out_count;
""" + poll + """
int main(void) {
    static Tcp sockets[TCP_CONNS];
    s_tcp = sockets;
    sockets[0] = (Tcp){.state=T_OPEN, .port=29900, .mss=1200, .ds_wnd=4096};
    sockets[1] = (Tcp){.state=T_OPEN, .remote_eof=true, .fin_sent=true};
    sockets[2] = (Tcp){.state=T_CONNECTING};
    sockets[3] = (Tcp){.state=T_OPEN, .in_len=1};
    clock_ms = 120001;
    poll_tcp();
    assert(sockets[0].state == T_OPEN);
    assert(sockets[1].state == T_FREE);
    assert(sockets[2].state == T_FREE);
    assert(sockets[3].state == T_FREE);
    clock_ms = 600000;
    incoming = 1;
    poll_tcp();
    assert(sockets[0].state == T_OPEN);
    assert(sockets[0].out_len == 1 && sockets[0].last_ms == clock_ms);
    clock_ms += 120001;
    poll_tcp();
    assert(sockets[0].state == T_FREE);
}
"""
    subprocess.run(["cc", "-I", root / "include", "-x", "c", "-", "-o", exe],
                   input=test, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True, timeout=5)
