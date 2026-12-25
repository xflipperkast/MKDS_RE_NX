"""Exercise the menu sharing byte and per-entry race lookups with shuffled participants."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1] / "decomp"
sharing = (root / "src/Main/Menu/shuffled_indices.c").read_text()
karts = (root / "src/Main/Kart/karts.c").read_text()
picker = (root / "src/Main/Menu/select_character.c").read_text()
kart_menu = (root / "src/Main/Menu/select_kart_data.c").read_text()

def function(source, signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start)+2]

source = """
#include <assert.h>
#include <stddef.h>
#include "roster.h"
#include "roster_assets.h"
typedef unsigned u32;
typedef int s32;
typedef unsigned char u8;
enum { CONNECTION_KIND_MEMBER_SELECT=1, CONNECTION_KIND_WL_MENU, CONNECTION_STATE_SYNCED,
       BOOT_TYPE_MULTIBOOT, RACE_KIND_DEMO, MODE_MISSION_RUN, MODE_WIFI,
       SHY_GUY_COLOR_COUNT=8, SWITCH_MOD_NONE=0, CONNECTION_KIND_NONE=0 };
static struct { int mConnectionKind; } startup, *gStartupWork=&startup;
static struct { int mBootType; } boot, *gBootInfo=&boot;
static struct { unsigned mShuffledIndices[8]; } menu, *gMenuShared=&menu;
static struct { unsigned mEntryIndex,mRaceKind,mMode; } setup, *gRaceSetup=&setup;
static struct { unsigned mState,mParticipantMask;
    struct { struct { u8 mUnk_07; } mReceivedRecords[8]; } mDataSharing;
} connection, *gConnectionWork=&connection;
unsigned kartSkin,g_switch_mod_kind;
const RosterDriver *rosterSelected;
#define BOOL int
#define FALSE 0
enum { MODE_VS=10, MODE_BATTLE, MODE_GRAND_PRIX, MODE_TIME_ATTACK,
       SELECT_CHARACTER_MODE_WIFI_SESSION, SELECT_KART_MODE_WIFI_SESSION };
static struct { int mMode; } pick, body, *gSelectCharacter=&pick, *gSelectKart=&body;
#define GetRaceSetupCopy() (&setup)
#define SelectKartMB_IsMultiBootChildWrapper() (boot.mBootType==BOOT_TYPE_MULTIBOOT)
#define GetOwnEntryIndex() 0
#define GetShyGuyColor(i) menu.mShuffledIndices[i]
#define GetParticipantIndexByPos(i) (7-(i))
"""
source += sharing[sharing.index("enum { SHY_GUY_SHARED_COLOR_BASE"):sharing.index("#endif", sharing.index("void SyncShyGuyColors"))]
source += function(karts,"static unsigned RaceSkin(") + "\n"
source += function(karts,"const RosterDriver *RosterRaceDriver(")
source += function(picker,"static BOOL CanSelectShyGuy(")
source += function(picker,"static BOOL HasRosterPages(")
source += function(kart_menu,"int HasExtraKarts(")
source += """
int main(void) {
    startup.mConnectionKind=CONNECTION_KIND_WL_MENU;
    connection.mState=CONNECTION_STATE_SYNCED;
    connection.mParticipantMask=0xe0;
    setup.mMode=MODE_VS;
    assert(HasRosterPages() && HasExtraKarts());
    pick.mMode=SELECT_CHARACTER_MODE_WIFI_SESSION;
    body.mMode=SELECT_KART_MODE_WIFI_SESSION;
    assert(!HasRosterPages() && !HasExtraKarts());
    pick.mMode=body.mMode=0;
    for(unsigned d=0;d<=18;d++) for(unsigned s=0;s<8;s++) {
        rosterSelected=d ? &rosterDrivers[d-1] : NULL;
        kartSkin=s;
        assert(RosterUnpack(GetSharedShyGuyColor())==d*8+s);
    }
    for(unsigned code=0;code<256;code++) assert(RosterUnpack(code)<19*8);
    assert(!RosterUnpack(0) && !RosterUnpack(1) && !RosterUnpack(0x87));
    connection.mDataSharing.mReceivedRecords[6].mUnk_07=RosterPack(4,5);
    connection.mDataSharing.mReceivedRecords[5].mUnk_07=192+2*8+6;
    connection.mDataSharing.mReceivedRecords[4].mUnk_07=RosterPack(2,1);
    SyncShyGuyColors();
    SyncRaceRoster();
    assert(menu.mShuffledIndices[2]==6);
    assert(RaceSkin(0)==7 && RaceSkin(1)==5 && RaceSkin(2)==2 && RaceSkin(3)==0);
    assert(RosterRaceDriver(0,10)==&rosterDrivers[17]);
    assert(RosterRaceDriver(1,10)==&rosterDrivers[3]);
    assert(!RosterRaceDriver(1,0) && !RosterRaceDriver(3,7));
    startup.mConnectionKind=4;
    assert(!HasRosterPages() && !HasExtraKarts());
    assert(!GetSharedShyGuyColor() && !RaceSkin(0) && !RaceSkin(1));
    assert(!RosterRaceDriver(0,10) && !RosterRaceDriver(1,10));
    SyncRaceRoster();
    startup.mConnectionKind=CONNECTION_KIND_MEMBER_SELECT;
    assert(!RaceSkin(1));
    setup.mMode=MODE_WIFI;
    assert(!HasRosterPages() && !HasExtraKarts());
    assert(!RaceSkin(0) && !RosterRaceDriver(0,10));
    setup.mMode=0;
    g_switch_mod_kind=1;
    assert(!RaceSkin(0) && !RosterRaceDriver(0,10));
}
"""
with tempfile.TemporaryDirectory() as work:
    exe = Path(work) / "sharing"
    subprocess.run(["cc", "-DPORT_SWITCH", "-I", root/"include", "-x", "c", "-", "-o", exe],
                   input=source, text=True, check=True)
    subprocess.run([exe], check=True, cwd=work)
print("Multiplayer driver and kart sharing checks passed")
