"""Exercise driver replacements and switching variants without original source ZIPs."""
from pathlib import Path
import re
import struct
import tempfile
import wave
import zlib
import build_content as c


def png():
    def chunk(tag, data):
        return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data))
    return (b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',2,2,8,6,0,0,0))+
            chunk(b'IDAT',zlib.compress(b'\0\xff\0\0\xff\0\0\0\0'*2))+chunk(b'IEND',b''))


def assets(text):
    return bytes(map(int, re.findall(r'\d+',text.split('aligned(32))) = {')[1])))


def fixture(folder):
    folder.mkdir(parents=True)
    (folder/'portrait.png').write_bytes(png())
    (folder/'name.txt').write_text('Test Pilot')
    with wave.open(str(folder/'select.wav'),'wb') as wav:
        wav.setparams((1,2,16000,0,'NONE',''))
        wav.writeframes(struct.pack('<1000h',*range(-500,500)))
    raw = assets((c.ROOT/c.ROSTER).read_text())
    row = c.ROW.findall((c.ROOT/c.ROSTER).read_text())[2]
    offsets = list(map(int,row[2].split(',')))
    for i,ext in enumerate(c.PARTS):
        (folder/('MyDriver'+ext)).write_bytes(raw[offsets[i]:offsets[i+1]])


def test():
    with tempfile.TemporaryDirectory() as temp:
        dest = Path(temp)/'scratch'
        root = Path(temp)/'project'
        for file in c.EMPTY:
            (dest/file).parent.mkdir(exist_ok=True,parents=True)
        c.prepare('vanilla',dest,root)
        for file,stub in c.EMPTY.items():
            assert (dest/file).read_text() == stub
            (root/file).parent.mkdir(exist_ok=True,parents=True)
            (root/file).write_bytes((c.ROOT/file).read_bytes())
        c.prepare('no-voices',dest,root)
        assert (dest/c.VOICES).read_text()==c.EMPTY[c.VOICES]
        folder = root/'Custom Stuff/Drivers/King Boo'
        fixture(folder)
        c.prepare('custom',dest,root)
        packed = (dest/c.ROSTER).read_text()
        name,base,offsets = c.ROW.findall(packed)[5]
        start,texture,*_,icon = map(int,offsets.split(','))
        data = assets(packed)
        assert name=='Test Pilot' and base=='11'
        assert data[start:texture]==(folder/'MyDriver.nsbmd').read_bytes()
        assert data[icon] and data[icon+64]==0 and len(data[icon:icon+544])==544
        expected = c.read_voices((root/c.VOICES).read_text())
        expected[5][0] = c.voice(folder/'select.wav')
        assert len(expected[5][0])==1000
        assert c.read_voices((dest/c.VOICES).read_text())==expected
        (folder/'MyDriver.nsbmd').unlink()
        try:
            c.replace(folder,name,[b'']*7,[b'']*12)
        except ValueError as error:
            assert 'Missing: .nsbmd' in str(error)
        else:
            raise AssertionError('Incomplete model accepted')
        c.prepare('full',dest,root)
        for file in c.EMPTY:
            assert (dest/file).read_bytes()==(c.ROOT/file).read_bytes()
    print('Content variants and replacements passed')


if __name__ == '__main__':
    test()

