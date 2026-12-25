"""Run with WSL after test_mod_installer.py build/installer-test."""
from pathlib import Path
import tempfile
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
src = (root/'decomp/src/Main/Menu/select_character.c').read_text()
def function(name):
    start = src.index(name)
    return src[start:src.index('\n}',start)+2]

code = """
#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
#include "roster.h"
#include "content_pack.h"
RosterDriver rosterDrivers[60];
unsigned rosterCount,skinCount;
typedef struct {int mCharacterIndex;} SelectCharacterRow;
typedef struct {
    int mTableIndex, mTableRowCount, mTableIndexByKey[4];
    SelectCharacterRow mRows[12];
} SelectCharacter;
static SelectCharacter pick, *gSelectCharacter=&pick;
static int vanillaCount=8;
static SelectCharacterRow vanillaRows[12];
#define CHARACTER_HEYHO 12
#define SetSelectCharacterRowCellsVisible(x)
#define SetSelectCharacterBracketsResting()
#define SetupSelectCharacterRow(x)
#define LayoutRoster()
""" + src[src.index("static int rosterPage;"):src.index("static SelectCharacterRow vanillaRows")] + function("static void SetExtraDriverTargets(") + function("static void SetRosterPage(") + """
int main(int argc, char **argv) {
    for (rosterCount=0;rosterCount<=60;rosterCount++) {
        unsigned pages=port_switch_page_count(), visited=0;
        SetRosterPage(0);
        assert(CyclePage(-1)==ShyGuyPage());
        if (!rosterCount) assert(CyclePage(1)==ShyGuyPage());
        for (unsigned p=1;p<pages;p++) {
            SetRosterPage(CyclePage(1));
            assert(rosterPage==p && pick.mTableRowCount>0 && pick.mTableRowCount<=12);
            if (p==ShyGuyPage()) {
                assert(pick.mTableRowCount==8 && pick.mRows[7].mCharacterIndex==12);
                continue;
            }
            visited+=pick.mTableRowCount;
            if (pick.mTableRowCount<8) for(int row=0;row<pick.mTableRowCount;row++) {
                pick.mTableIndex=row;
                SetExtraDriverTargets();
                for(int j=0;j<4;j++) assert(pick.mTableIndexByKey[j]>=-1 && pick.mTableIndexByKey[j]<pick.mTableRowCount);
            }
        }
        assert(visited==rosterCount && CyclePage(1)==0);
        for(unsigned i=0;i<rosterCount;i++) {
            rosterDrivers[i].character=i%12;
            for(unsigned s=0;s<8;s++) {
                unsigned wire=RosterUnpack(RosterPack(RosterWireId(rosterDrivers+i),s));
                assert(wire%8==s && RosterFromWire(wire/8,i%12)==rosterDrivers+i);
            }
        }
    }
    for(int i=1;i<argc;i++) {
        FILE *f=fopen(argv[i],"rb"); assert(f);
        fseek(f,0,SEEK_END);
        unsigned size=ftell(f);
        rewind(f);
        unsigned char *p=malloc(size);
        assert(fread(p,1,size,f)==size);
        fclose(f);
        assert(collection_valid(p,size));
        assert(!collection_valid(p,size-1));
        p[8]=61;
        uint32_t crc=crc32(0,p+8,size-8);
        memcpy(p+4,&crc,4);
        assert(!collection_valid(p,size));
        free(p);
    }
}
"""
with tempfile.TemporaryDirectory() as work:
    exe = Path(work)/'check'
    subprocess.run(['cc','-DPORT_SWITCH','-DMKDS_SD_PACKS','-fsanitize=undefined,bounds','-I',root/'decomp/include',
                    '-I',root/'port/platform/switch','-x','c','-','-lz','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe,*sys.argv[1:]],check=True,cwd=root)
print('0–60 drivers, Shy Guy, wireless and collection checks passed')

