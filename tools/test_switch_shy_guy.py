"""Verify the vanilla Shy Guy picker with a full roster and the Time Trials menu route."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
picker = (root / "decomp/src/Main/Menu/select_character.c").read_text()
trial = (root / "decomp/src/01/Menu/mission_run_screen_registers.c").read_text()
battle = (root / "decomp/src/Main/Menu/battle_select_race_rule_registers.c").read_text()


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2]


test = """
#include <assert.h>
#include "switch_controls.h"
#include "switch_local.h"
typedef int BOOL, s32;
enum { FALSE, TRUE, MODE_GRAND_PRIX, MODE_VS, MODE_BATTLE, MODE_TIME_ATTACK, MODE_WIFI,
       CONNECTION_KIND_NONE, CONNECTION_KIND_MEMBER_SELECT, CONNECTION_KIND_WL_MENU,
       BOOT_TYPE_MULTIBOOT, SELECT_CHARACTER_MODE_WIFI_SESSION, SELECT_CHARACTER_STATE_CHOOSE,
       SELECT_CHARACTER_STATE_WAIT_MOVE, MENU_SCREEN_RESULT_NEXT, MENU_SCREEN_RESULT_BACK,
       MENU_SCREEN_RESULT_LEAVE, SELECT_CHARACTER_RESULT_TIME_UP, SCREEN_TIME_ATTACK_TOP_MENU,
       SCREEN_SELECT_CHARACTER_TIME_ATTACK, SCREEN_SELECT_KART_TIME_ATTACK, SCREEN_SELECT_CUP_GRID_TIME_ATTACK,
       SCREEN_SELECT_CUP_M_TIME_ATTACK, SCREEN_SELECT_RACE_RULE_BATTLE, SCREEN_NONE, SCREEN_SELECT_GAME,
       ENTRY_TRANSITION_FRESH };
#define CHARACTER_HEYHO 12
typedef struct { int mMode, mState, mCharacterIndex, mTableRowCount; } SelectCharacter;
static SelectCharacter pick, *gSelectCharacter = &pick;
static struct { int mConnectionKind; } startup, *gStartupWork = &startup;
static struct { int mBootType; } boot, *gBootInfo = &boot;
static struct { int mMode, mEntryTransition; SelectCharacter mEntries[8]; } setup;
static int gConnectionWork, result, screen;
unsigned g_switch_mod_kind;
#define GetRaceSetupCopy() (&setup)
#define GetOwnEntryIndex() 0
#define ShyGuyMenuPreviewReady() 1
#define AdvanceSelectCharacter() result
#define AdvanceSelectCupGrid() result
#define SwitchMenuScreen(next, flags) (screen = (next))
#define TimeAttackSetMenuEntryKind(value) ((void)0)
#define TimeAttackSetRaceSetupRequested(value) ((void)0)
""" + function(picker, "static BOOL CanSelectShyGuy(") + """
""" + function(picker, "BOOL IsLocalShyGuySelected(") + """
""" + function(picker, "int port_switch_shy_guy_pick(") + """
""" + function(trial, "void UpdateTimeAttackSelectCharacter(") + """
""" + function(trial, "void UpdateTimeAttackSelectCupGrid(") + """
""" + function(battle, "void UpdateBattleSelectCharacter(") + """
int main(void) {
    startup.mConnectionKind = CONNECTION_KIND_NONE;
    pick.mState = SELECT_CHARACTER_STATE_CHOOSE;
    for (pick.mTableRowCount = 8; pick.mTableRowCount <= 12; ++pick.mTableRowCount) {
        for (setup.mMode = MODE_GRAND_PRIX; setup.mMode <= MODE_TIME_ATTACK; ++setup.mMode) {
            pick.mCharacterIndex = 0;
            assert(port_switch_shy_guy_pick() == SWITCH_SHY_GUY_AVAILABLE);
            pick.mCharacterIndex = CHARACTER_HEYHO;
            assert(port_switch_shy_guy_pick() == SWITCH_SHY_GUY_PREVIEW);
        }
    }
    assert(port_switch_shy_guy_pick() == SWITCH_SHY_GUY_UNAVAILABLE);
    setup.mMode = MODE_TIME_ATTACK;
    setup.mEntries[0].mCharacterIndex = CHARACTER_HEYHO;
    result = MENU_SCREEN_RESULT_NEXT;
    UpdateTimeAttackSelectCharacter();
    assert(screen == SCREEN_SELECT_CUP_GRID_TIME_ATTACK);
    result = MENU_SCREEN_RESULT_BACK;
    UpdateTimeAttackSelectCupGrid();
    assert(screen == SCREEN_SELECT_CHARACTER_TIME_ATTACK && setup.mEntryTransition == ENTRY_TRANSITION_FRESH);
    setup.mEntries[0].mCharacterIndex = 0;
    UpdateTimeAttackSelectCupGrid();
    assert(screen == SCREEN_SELECT_KART_TIME_ATTACK);
    result = MENU_SCREEN_RESULT_NEXT;
    UpdateTimeAttackSelectCharacter();
    assert(screen == SCREEN_SELECT_KART_TIME_ATTACK);
    setup.mMode = MODE_BATTLE;
    setup.mEntries[0].mCharacterIndex = CHARACTER_HEYHO;
    UpdateBattleSelectCharacter();
    assert(screen == SCREEN_SELECT_RACE_RULE_BATTLE);
    g_switch_mod_kind = SWITCH_MOD_CTGP_NITRO_110;
    assert(port_switch_shy_guy_pick() == SWITCH_SHY_GUY_UNAVAILABLE);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "shy-guy"
    subprocess.run(["cc", "-DPORT_SWITCH", "-O2", "-I", root / "port/platform/include",
                    "-x", "c", "-", "-o", exe], input=test, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)
