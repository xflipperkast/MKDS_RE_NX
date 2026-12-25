"""Run the preview/race geometry function for every selectable driver and body."""
from pathlib import Path
import tempfile, subprocess

root = Path(__file__).resolve().parents[1]
src = (root/'decomp/src/Main/Kart/karts.c').read_text()
start = src.index('static void SkinGeometry(')
code = """
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "roster.h"
#include "roster_assets.h"
#include "kart_skins.h"

typedef struct { int x,y,z; } Vec3;
typedef struct { char name[16]; int scale; Vec3 wheel[4],mCharacterOffsets[13]; } KartOffsetData;
const RosterDriver *rosterSelected;
#define MI_CpuCopy8(src,dst,n) memcpy(dst,src,n)
""" + src[start:src.index('\n}',start)+2] + """
int main(void) {
    _Static_assert(sizeof(KartOffsetData)==224, "offset size");
    for (int skin=1; skin<KART_SKIN_COUNT; ++skin) {
        KartOffsetData stock, actual;
        rosterSelected=NULL;
        SkinGeometry(&stock,skin,NULL);
        for (int n=0; n<31; ++n) {
            rosterSelected=n<13 ? NULL : &rosterDrivers[n-13];
            int slot=rosterSelected ? rosterSelected->character : n;
            assert(slot>=0 && slot<13);
            SkinGeometry(&actual,skin,rosterSelected);
            Vec3 seat=actual.mCharacterOffsets[slot];
            assert(seat.x==0);
            assert(!memcmp(&actual,&stock,68));
            if (skin>=5 && n==17) {
                assert(seat.y==1136 && seat.z==-96);
                continue;
            }
            if (skin>=5) {
                assert(seat.y>=1400 && seat.y<=1650);
                assert(seat.z>=-1050 && seat.z<=0);
            } else {
                assert(seat.y>=600 && seat.y<=900);
                assert(seat.z>=-800 && seat.z<=400);
            }
            int fit=(n==29 ? 0 : (n==25 || n==30) ? 2 : slot);
            assert(!memcmp(&seat,&stock.mCharacterOffsets[fit],sizeof seat));
        }
    }
    puts("Checked 31 drivers across 7 bodies (217 combinations)");
}
"""
with tempfile.TemporaryDirectory() as d:
    exe = Path(d)/"seats"
    subprocess.run(["cc","-DPORT_SWITCH","-I",root/"decomp/include","-x","c","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)

