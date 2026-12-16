"""Verify the GameSpy command wire layout and batched delivery."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1] / "decomp"


def section(path, start, end):
    source = (root / path).read_text()
    offset = source.index(start)
    return source[offset:source.index(end, offset)]


dwc = "src/00/Lib/DWC/matchmaking.c"
code = """
#include <assert.h>
#include <string.h>
#include "types.h"
#define DWC_MATCHING_VERSION 3
#define MIi_CpuCopy32(src,dst,n) memcpy(dst,src,n)
#define MI_CpuCopy8 MIi_CpuCopy32
""" + section("include/00/Lib/DWC/match_send.h", "typedef struct MatchingSignatureText", "// The twelve bytes") + section(
    "include/00/Lib/DWC/matchmaking.h", "typedef struct MatchingReceiveHeader", "void DWCi_QR2ClientMsgCallback"
) + """
static MatchingSignatureText gMatchingSignature = {"SBCM"};
static struct { u16 mOwnPort; u32 mOwnAddress, mOwnProfileId; } session, *gWiFiMatching = &session;
static u8 wire[128];
static int used, calls;
static int capture(void *data, int size) {
    memcpy(wire + used, data, size);
    used += size;
    return 0;
}
#define ServerBrowserSendMessageToServerA(list,ip,port,p,n) capture(p,n)
static int DWCi_ProcessRecvMatchCommand(u8 cmd,u32 pid,u32 ip,u16 port,u32 *body,int n) {
    assert(cmd == 6 + calls && n == 2 && body[0] == 0x11223344 && body[1] == 0x55667788);
    calls++;
    return 1;
}
""" + section(dwc, "u32 DWCi_SendSBMsgCommand(", "s32 DWCi_SendGPBuddyMsgCommand(") + section(
    dwc, "void DWCi_QR2ClientMsgCallback(", "void DWCi_NNProgressCallback("
) + """
typedef void Gt2Connection;
typedef void Gt2ConnectionCallbacks;
static int gti2NewOutgoingConnection(void *socket, void **conn, u32 ip, u16 port) {
    assert(ip == 0xfe0201cb && port == 0xfedc);
    return 5;
}
""" + section("src/00/Lib/GameSpy/connection_control.c", "int gt2ConnectIPv4(", "    pendingConn->mTimeSinceCreateLimit") + """
    return 0;
}
#define connectPeer(ip,port) gt2ConnectIPv4(NULL,NULL,ip,port,NULL,0,5000,NULL,0)
int main(void) {
    assert(connectPeer(0xfe0201cb,0xfedc) == 5);
    assert(connectPeer(0x010000e0,1234) == 4);
    assert(connectPeer(0,1234) == 4);
    assert(connectPeer(0xfe0201cb,0) == 4);
    u32 words[] = {0x11223344,0x55667788};
    for (int i=0; i<2; ++i) assert(!DWCi_SendSBMsgCommand(6+i,0,0,words,2));
    assert(used == 56 && !memcmp(wire,"SBCM",4) && wire[9] == 8);
    assert(!memcmp(wire+20,words,8) && !memcmp(wire+48,words,8));
    DWCi_QR2ClientMsgCallback(wire,used,NULL);
    assert(calls == 2);
    DWCi_QR2ClientMsgCallback(wire,27,NULL);
    assert(calls == 2);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "packets"
    subprocess.run(["cc", "-O2", "-I", root / "include", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)
