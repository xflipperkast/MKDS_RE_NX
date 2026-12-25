"""Verify the second custom page, its cursor bounds and the packed kart data."""
from pathlib import Path
import re, subprocess, sys, tempfile, zipfile

root = Path(__file__).resolve().parents[1]
src = (root/'decomp/src/Main/Menu/select_character.c').read_text()
start = src.index('static void SetExtraDriverTargets(')
code = """
#include <assert.h>
typedef struct { int mTableIndex, mTableIndexByKey[4]; } SelectCharacter;
SelectCharacter pick, *gSelectCharacter=&pick;
""" + src[start:src.index('\n}',start)+2] + """
int main(void) {
    for(int i=0;i<6;i++) {
        pick.mTableIndex=i;
        SetExtraDriverTargets();
        int *keys=pick.mTableIndexByKey;
        for(int k=0;k<4;k++) assert(keys[k]>=-1 && keys[k]<6);
        assert(keys[i<3?1:0]==(i+3)%6);
        assert(keys[2]==(i%3==2?-1:i+1));
        assert(keys[3]==(i%3==0?-1:i-1));
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path=Path(tmp)/'cursor'
    subprocess.run(['cc','-x','c','-','-o',path],input=code,text=True,check=True)
    subprocess.run([path],check=True)
header=(root/'decomp/include/kart_skins.h').read_text()
data=bytes(map(int,re.findall(r'\d+',header.split('aligned(32))) = {')[1])))
rows=re.findall(r'^    \{([\d, ]+)\}',header,re.M)
assert len(rows)==7
with zipfile.ZipFile(root/'tools/kart_skins.zip') as archive:
    for i,row in enumerate(rows,1):
        positions=list(map(int,row.split(',')))
        positions.append(positions[-1]+224)
        for start,end,part in zip(positions,positions[1:],('body.nsbmd','body.nsbtx','tire.nsbmd','tire.nsbtx','offsets')):
            key=f'{i}/{part}'
            if start==end:
                assert part.startswith('tire') and key not in archive.namelist()
            elif part=='offsets':
                import struct
                geometry=data[start:end]
                assert geometry[:16]==archive.read(key)[:16]
                if i in (1,3):
                    assert geometry[:68]==archive.read(key)[:68]
                wheels=list(struct.iter_unpack('<iii',geometry[20:68]))
                for left,right in (wheels[:2],wheels[2:]):
                    assert left==(-right[0],right[1],right[2])
                if i>=5:
                    assert wheels[0]==(20704,11728,14704)
                    assert wheels[2]==(20704,11728,-24608)
                for x,y,z in struct.iter_unpack('<iii',geometry[68:]):
                    assert x==0
                    if i>=5:
                        assert 1400<=y<=1650 and -1050<=z<=0
                    else:
                        assert 600<=y<=900 and -800<=z<=400
            else:
                assert data[start:end]==archive.read(key)
if len(sys.argv)>1:
    assert data in Path(sys.argv[1]).read_bytes()
print("Checked all six cursor positions and all seven kart skins")
