"""Verify that QR2, direct matching and routed traffic share one UDP mapping."""
from pathlib import Path
import subprocess
import tempfile

router = (Path(__file__).resolve().parents[1] / "port/platform/wfc.c").read_text()
src = """
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct { u32 ip, port; } HostNetAddr;
static int opens, queries;
#define WFC_LOG 0
#define port_log(...) ((void)0)
#define now_ms() opens
#define hapi_inet_open(tcp) (++opens)
#define hapi_inet_close(fd) ((void)0)
static int hapi_inet_endpoint(int fd, HostNetAddr *out) {
    queries++;
    *out = (HostNetAddr){0x0101a8c0, 55000 + fd};
    return 1;
}
""" + router[router.index("#define UDP_PORTS"):router.index("static void on_udp(")] + router[
    router.index("static UdpPort *wfc_udp_port(u16 sport) {"):router.index("static void poll_udp(")
] + """
int main(void) {
    u32 ip, port;
    assert(!port_wfc_endpoint(0, &ip, &port));
    assert(port_wfc_endpoint(3000, &ip, &port) && port == 55001 && ip == 0x0101a8c0);
    assert(wfc_udp_port(3000)->sock == 1);
    assert(port_wfc_endpoint(3000, &ip, &port) && port == 55001 && queries == 1);
    for (int i = 0; i < UDP_PORTS; ++i) assert(wfc_udp_port(4000+i));
    assert(port_wfc_endpoint(3000, &ip, &port) && port != 55001 && queries == 2);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "endpoint"
    subprocess.run(["cc", "-O2", "-x", "c", "-", "-o", exe], input=src, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)
