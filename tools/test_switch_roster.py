"""Exercise the actual kart selector and verify the packed NRO assets."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(__file__).resolve().parents[1]
def read(path):
    return (root / "decomp" / path).read_text()

def function(text, sig):
    pos = text.index(sig)
    return text[pos:text.index("\n}", pos)+2]

table = read("src/Main/Graphics/message_index.c")
moves = read("src/Main/Menu/select_kart_entry_list.c")
source = """
#include <assert.h>
typedef unsigned u32;
typedef unsigned char u8;
typedef int BOOL, s32;
enum { FALSE, TRUE, KART_INDEX_HEYHO = 36 };
typedef struct { u8 mValues[36][12]; } File;
typedef struct { File *mFileData; } KartAppear;
typedef struct { int mKartTableIndex, mKartIndex, mCharacterIndex; KartAppear *mKartAppear; } SelectKart;
SelectKart picker, *gSelectKart=&picker;
#define IsBackupFlagSet(i) 1
#define GetKartAppearLimit() 1
#define GetCharacterKartIndexByMode(i) ((i)==12 ? 36 : 2)
static int useExtras;
static unsigned kartSkin;
enum { KART_SKIN_COUNT=8 };
#define HasExtraKarts() useExtras
#define SetKartSkin(i) (kartSkin=(i))
#define SetSelectKartPositionDigits()
"""
source += re.search(r"const u32 gKartIndexTable[^;]+;",table).group() + "\n"
source += function(read("include/Main/Graphics/message_index.h"), "static inline int KartSelectionSize")+"\n"
source += function(read("src/Main/Save/buddy_record_time.c"), "BOOL IsKartAppearWithinLimit")+"\n"
for sig in ["s32 FindKartTableIndex", "u32 GetKartIndexAtTableIndex", "int CountKartsWithinAppearLimit", "s32 GetKartPositionWithinAppearLimit"]:
    source += function(table,sig)+"\n"
for sig in ["static BOOL MoveExtraKart","void MoveSelectKartNext","void MoveSelectKartPrev"]:
    source += function(moves,sig)+"\n"
source += """
int main(void) {
    File file={0};
    KartAppear appear={&file};
    picker=(SelectKart){36,36,12,&appear};
    assert(CountKartsWithinAppearLimit(&appear,12)==1);
    MoveSelectKartPrev();
    assert(picker.mKartIndex==36);
    for(int i=0;i<36;i++) file.mValues[i][i%12]=1;
    assert(CountKartsWithinAppearLimit(&appear,12)==37);
    for(int i=0;i<37;i++){
        assert(GetKartPositionWithinAppearLimit(&appear,12,picker.mKartIndex)==i+1);
        MoveSelectKartNext();
    }
    assert(picker.mKartIndex==36);
    MoveSelectKartPrev();
    assert(picker.mKartIndex==35);
    picker=(SelectKart){0,2,0,&appear};
    for(int i=0;i<36;i++) file.mValues[i][0]=1;
    assert(CountKartsWithinAppearLimit(&appear,0)==36);
    MoveSelectKartPrev();
    assert(picker.mKartIndex==35);
    MoveSelectKartNext();
    assert(picker.mKartIndex==2);
    useExtras=1;
    for(int shy=0;shy<=1;shy++) {
        int base=shy?36:2;
        picker=(SelectKart){FindKartTableIndex(base),base,shy?12:0,&appear};
        for(int i=7;i>=1;i--) {
            MoveSelectKartPrev();
            assert(kartSkin==i && picker.mKartIndex==base);
        }
        MoveSelectKartPrev();
        assert(!kartSkin && picker.mKartIndex==35);
        for(int i=1;i<=7;i++) {
            MoveSelectKartNext();
            assert(kartSkin==i && picker.mKartIndex==base);
        }
        MoveSelectKartNext();
        assert(!kartSkin && picker.mKartIndex==base);
    }
    file=(File){0};
    for(int i=1;i<=7;i++) {
        MoveSelectKartNext();
        assert(kartSkin==i && picker.mKartIndex==36);
    }
    MoveSelectKartNext();
    assert(!kartSkin && picker.mKartIndex==36);
}
"""
with tempfile.TemporaryDirectory() as d:
    exe = Path(d)/"kart"
    subprocess.run(["cc","-DPORT_SWITCH","-x","c","-","-o",exe],input=source,text=True,check=True)
    subprocess.run([exe],check=True,timeout=5)
if len(sys.argv)>1:
    binary=Path(sys.argv[1]).read_bytes()
    assets=read("include/roster_assets.h")
    data=bytes(map(int, re.findall(r"\d+",assets.split("aligned(32))) = {")[1])))
    assert binary[16:20]==b"NRO0" and data in binary
    icons=set()
    for name,offsets in re.findall(r'\{"([^"]+)", \d+, \{([^}]+)\}',assets):
        assert name.encode() in binary
        offsets=list(map(int,offsets.split(',')))
        for start,end,magic in zip(offsets,offsets[1:],[b'BMD0',b'BTX0']+[b'BCA0']*4):
            assert data[start:start+4]==magic
            assert int.from_bytes(data[start+8:start+12],'little')==end-start
        if name == "E. Gadd":
            import struct, zipfile
            model = data[offsets[0]:offsets[1]]
            with zipfile.ZipFile(root/"tools/extra_drivers.zip") as archive:
                # The supplied driver only changes the texture on Mario's mesh.
                original = archive.read("16/P_KA.nsbmd")
                assert model[860:] != original[860:]
            # Both display lists must be contiguous and fit the model.
            start = 68 + struct.unpack_from("<I", model, 80)[0] + 64
            cursor = start + 32
            for shape in (start, start+16):
                offset, size = struct.unpack_from("<II", model, shape+8)
                assert shape+offset == cursor and size and size%4 == 0
                cursor += size
            assert cursor == len(model)
        icons.add(data[offsets[-1]:offsets[-1]+544])
        if name in ("Rosalina", "Rosalina II", "King Boo", "Hammer Bro"):
            stem = "rosalina" if name.startswith("Rosalina") else name.lower().replace(" ", "_")
            assert data[offsets[-1]:offsets[-1]+544] == (root/f"tools/{stem}_portrait.bin").read_bytes()
    assert len(icons)==17  # Both Rosalina variants share one portrait.
print("Roster checks passed")
