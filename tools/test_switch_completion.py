"""Check the completion cheat against empty and partial saves, including menu transitions."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]


def function(file, signature):
    source = (root / "decomp/src/Main/Save" / file).read_text()
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2]


test = """
#include <assert.h>
#include <string.h>
#include "switch_controls.h"
#include "switch_local.h"
#include "Main/System/scene_numbers.h"
#include "Main/Save/course_time_record.h"
#include "Main/Save/mission_record.h"

#define CONNECTION_KIND_NONE 0
#define MI_CpuCopy8(src, dst, size) memcpy(dst, src, size)
static int scene;
static int GetCurrentSceneNumber(void) { return scene; }
static struct { int mConnectionKind; } startup, *gStartupWork = &startup;
static struct { u8 mFlags[4]; u16 mPlayerName[10]; } first = {{1,0,0,0x40},{42}};
static struct { TimeRecord mRecords[4][8]; } gp;
static struct { typeof(first) *mFirstBlock; typeof(gp) *mGrandPrixRecordBlock; }
    buffers = {&first, &gp}, *gBackupBuffers = &buffers;
unsigned g_switch_cheat_input, g_switch_mod_kind;
static void UnpackGrandPrixRecord(TimeRecord *src, TimeRecord *dst) { *dst = *src; }
s32 GetMissionRecord(s32 row, s32 column, UnpackedMissionRecord *record) {
    *record = (UnpackedMissionRecord){row == 1 && column == 1, 3};
    return 1;
}
""" + function("backup_reset.c", "bool port_switch_complete_menu(") + """
""" + function("backup_reset.c", "u32 SwitchGetBackupFlags(") + """
""" + function("grand_prix_record_get.c", "u32 GetGrandPrixRecord(") + """
""" + function("buddy_record_time.c", "BOOL GetMissionRecordValue(") + """
int main(void) {
    gp.mRecords[0][0] = (TimeRecord){.mFilled=1, .mCupRank=2, .mGrade=4, .mMinute=8};
    typeof(gp) original = gp;
    int value;
    TimeRecord record;
    scene = SCENE_MENU_1;
    assert(SwitchGetBackupFlags() == 0x40000001);
    g_switch_cheat_input = SWITCH_CHEAT_COMPLETE;
    assert(SwitchGetBackupFlags() == 0x40ffffff);
    scene = SCENE_RECORD;
    for (int c = 0; c < 8; c++) for (int e = 0; e < 4; e++) {
        GetGrandPrixRecord(c, e, &record);
        assert(record.mFilled && record.mGrade == 7 && !record.mCupRank && record.mTotalPoints == 40);
        if (!c && !e) assert(record.mMinute == 8);
        else assert(record.mName[0] == 42);
    }
    for (int r = 1; r <= 7; r++) for (int c = 1; c <= 9; c++)
        assert(GetMissionRecordValue(r, c, &value) && value == 7);
    for (scene = SCENE_TITLE; scene <= SCENE_ENDING; scene++) {
        if (scene == SCENE_TITLE || scene == SCENE_MENU_1 || scene == SCENE_MENU_4 || scene == SCENE_RECORD) continue;
        assert(!port_switch_complete_menu());
        GetGrandPrixRecord(0, 0, &record);
        assert(record.mGrade == 4 && record.mCupRank == 2);
    }
    scene = SCENE_MENU_1;
    startup.mConnectionKind = 1;
    assert(!port_switch_complete_menu());
    startup.mConnectionKind = 0;
    g_switch_cheat_input = 0;
    assert(SwitchGetBackupFlags() == 0x40000001 && !memcmp(&gp, &original, sizeof(gp)));
    assert(GetMissionRecordValue(1, 1, &value) && value == 3);
    assert(!GetMissionRecordValue(7, 9, &value));
    g_switch_mod_kind = SWITCH_MOD_CTGP_NITRO_110;
    assert(SwitchGetBackupFlags() == 0x40ffffff);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "completion"
    subprocess.run(["cc", "-DPORT_SWITCH", "-O2", "-I", root / "port/platform/include",
                    "-I", root / "decomp/include", "-x", "c", "-", "-o", exe],
                   input=test, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)
