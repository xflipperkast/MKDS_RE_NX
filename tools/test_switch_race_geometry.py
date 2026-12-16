"""Check billboard FIFO words and Switch course visibility with a host C compiler."""
from pathlib import Path
import subprocess
import tempfile

decomp = Path(__file__).resolve().parents[1] / "decomp"


def function(path, signature):
    source = (decomp / path).read_text()
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2]


test = """
#include <assert.h>
#include <string.h>
#define PORT_SWITCH
typedef unsigned u32;
typedef int s32;
typedef struct { s32 x, y, z; } Vec3;
typedef struct { Vec3 row[4]; } MtxFx43;

static u32 gSbcBillboardPackedOps[] = {0x1b171012}, gSbcBillboardOpArgs[] = {1, 2};
static u32 gSbcBillboardMatrix[9] = {1,2,3,4,5,6,7,8,9};
static struct { int mFlag; } NNS_G3dGlb;
#define G3D_GLB_FLAG_USE_BASE_SRT_CAMERA 1
#define G3D_GLB_FLAG_USE_CAMERA 2
static MtxFx43 world, view;
#define NNS_G3dGlbGetInvWV() (&world)
#define NNS_G3dGlbGetInvV() (&view)
static u32 fifo[31], count;
#define PORT_IO_WRITE(reg, word) (fifo[count++] = (word))
#define MIi_CpuSend32(src, reg, size) send_words(src, size)
static void send_words(const void *src, unsigned size) {
    assert(count + size / 4 <= 31);
    memcpy(fifo + count, src, size);
    count += size / 4;
}
""" + function("libs/NitroSystem/g3d/src/model_draw_state.c", "static void SendBillboardTransform(") + """
#define TO_FIXED12(x) ((x) * 4096)
#define MAP_OBJECT_FAR_VALUE TO_FIXED12(9999)
#define RACE_KIND_START_GP 3
typedef struct { int mCameraFar, mFogEnabled, mFogSlope, mFogOffset, mMapObjectDrawDistanceMax; } CourseMapSettings;
typedef struct { CourseMapSettings mSettings; } CourseMapSettingsSection;
typedef struct { int mDrawDistance; } MapObject;
static struct { int mRaceKind; } setup, *gRaceSetup = &setup;
static struct { CourseMapSettings *mSettings; } course, *gCourseMap = &course;
""" + function("src/Main/Course/course_map_shapes.c", "u32 LoadCourseMapSettingsData(") + """
""" + function("src/Main/MapObjects/map_object.c", "void SetMapObjectDrawDistance(") + """
int main(void) {
    Vec3 pos = {10,11,12}, scale = {13,14,15};
    world.row[0].x = 21;
    view.row[0].x = 22;
    for (int mode = 0; mode < 3; mode++) {
        count = 0;
        NNS_G3dGlb.mFlag = mode;
        SendBillboardTransform(gSbcBillboardMatrix, &pos, &scale);
        assert(count == (mode ? 31 : 18));
        assert(fifo[0] == (mode ? 0x171012 : 0x1b171012) && fifo[1] == 1 && fifo[2] == 2);
        if (mode) assert(fifo[3] == 20 + mode && fifo[15] == 0x1b19);
        for (int i = 0; i < 15; i++) assert(fifo[count - 15 + i] == i + 1);
    }
    CourseMapSettingsSection section = {{TO_FIXED12(150), 1, 5, 50 * 512, 0}};
    for (int restart = 0; restart < 2; restart++) {
        LoadCourseMapSettingsData(&section);
        assert(course.mSettings->mCameraFar == TO_FIXED12(300));
        assert(course.mSettings->mFogOffset == 100 * 512 && course.mSettings->mFogSlope == 4);
    }
    section.mSettings.mCameraFar = 0;
    LoadCourseMapSettingsData(&section);
    assert(!course.mSettings->mCameraFar && course.mSettings->mFogSlope == 5);
    MapObject obj;
    // Snowman (SMAN) on Frappe Snowland.
    SetMapObjectDrawDistance(&obj, TO_FIXED12(1000));
    assert(obj.mDrawDistance == TO_FIXED12(2000));
    SetMapObjectDrawDistance(&obj, TO_FIXED12(6000));
    assert(obj.mDrawDistance == MAP_OBJECT_FAR_VALUE);
    SetMapObjectDrawDistance(&obj, 0);
    assert(!obj.mDrawDistance);
}
"""

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "geometry"
    subprocess.run(["cc", "-O2", "-x", "c", "-", "-o", exe], input=test, text=True, check=True)
    subprocess.run([exe], cwd=tmp, check=True)
