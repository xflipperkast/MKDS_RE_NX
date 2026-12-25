"""Export personal SD packs from packed inputs. No Switch compiler needed."""
import argparse
from pathlib import Path
import re
import struct
import zlib
import build_content as c

NAMES = ['characters.mkpack', 'karts.mkpack', 'voices.mkpack']


def pack(kind, text):
    if kind == 2:
        table, data, seen = bytearray(), bytearray(), {}
        for row in c.read_voices(text):
            for pcm in row:
                if pcm not in seen:
                    seen[pcm] = (len(data), len(pcm))
                    data.extend(pcm)
                table.extend(struct.pack('<II', *seen[pcm]))
        if not data:
            raise ValueError('No packed voices found')
    else:
        header, body = text.split('aligned(32))) = {')
        data = bytes(map(int,re.findall(r'\d+',body)))
        if kind == 0:
            table = b''.join(struct.pack('<16s8I', name.encode('ascii'), int(base),
                                         *map(int,offsets.split(',')))
                             for name,base,offsets in c.ROW.findall(header))
            if len(table) != 18*48:
                raise ValueError('Expected 18 characters')
        else:
            rows = re.findall(r'\{([0-9, ]+)\}',header)
            table = bytes(20)+b''.join(struct.pack('<5I',*map(int,r.split(','))) for r in rows if ',' in r)
            if len(table) != 8*20:
                raise ValueError('Expected seven karts')
    payload = table+data
    if len(payload)+16 > (2,1,10)[kind]*1024*1024:
        raise ValueError(f'{NAMES[kind]} is too large')
    return struct.pack('<4sIII', b'MKP1',kind,len(payload),zlib.crc32(payload))+payload


def import_packs(directory):
    """Load a trusted personal pack set for edits without any source archives."""
    inputs = {}
    for kind,name in enumerate(NAMES):
        path = directory/name
        if not path.is_file():
            continue
        raw = path.read_bytes()
        payload = raw[16:]
        if raw[:16] != struct.pack('<4sIII',b'MKP1',kind,len(payload),zlib.crc32(payload)):
            raise ValueError(f'Bad pack header or checksum: {path}')
        if kind == 2:
            data = payload[1728:]
            sounds = []
            for start,size in struct.iter_unpack('<II',payload[:1728]):
                if size > 48000 or start+size > len(data):
                    raise ValueError(f'Invalid voice offset: {path}')
                sounds.append(data[start:start+size])
            if len(sounds) != 216:
                raise ValueError(f'Incomplete voice table: {path}')
            inputs[kind] = c.write_voices([sounds[i:i+12] for i in range(0,216,12)])
            continue
        rows = []
        if kind == 0:
            for slot,base,*parts in struct.iter_unpack('<16s8I',payload[:864]):
                label = slot.split(b'\0')[0].decode('ascii')
                if not re.fullmatch(r"[A-Za-z0-9 .'-]{1,15}",label):
                    raise ValueError(f'Invalid slot name in {path}')
                rows.append('{"%s", %d, {%s}}' % (label,base,', '.join(map(str,parts))))
            data = payload[864:]
        else:
            for row in struct.iter_unpack('<5I',payload[20:160]):
                rows.append('{'+','.join(map(str,row))+'}')
            data = payload[160:]
        inputs[kind] = '\n'.join(rows)+'aligned(32))) = {'+','.join(map(str,data))
        if pack(kind,inputs[kind]) != raw:
            raise ValueError(f'Incompatible pack layout: {path}')
    return inputs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--custom', action='store_true',help='apply Custom Stuff/Drivers replacements')
    parser.add_argument('--from-sd', type=Path, help='edit an existing Custom folder instead of packed source files')
    parser.add_argument('--output', type=Path, default=c.ROOT/'build/Custom')
    args = parser.parse_args()
    if args.from_sd and args.output.resolve() == args.from_sd.resolve():
        parser.error('Choose an output directory separate from the original packs')
    inputs = import_packs(args.from_sd) if args.from_sd else {i:(c.ROOT/f).read_text() for i,f in enumerate((c.ROSTER,c.KARTS,c.VOICES))
              if (c.ROOT/f).is_file()}
    if not inputs:
        parser.error('No packed inputs. See Custom Stuff/CUSTOMSTUFFREADME.md')
    if args.custom or args.from_sd:
        if 0 not in inputs:
            parser.error('Driver replacements require characters.mkpack or roster_assets.h')
        inputs[0],voices = c.customize(c.ROOT/'Custom Stuff/Drivers',inputs[0],inputs.get(2,''))
        if any(any(row) for row in c.read_voices(voices)):
            inputs[2] = voices
    files = {i:pack(i,text) for i,text in inputs.items()}
    args.output.mkdir(parents=True,exist_ok=True)
    for i,name in enumerate(NAMES):
        path = args.output/name
        if i not in files:
            print('Missing input, skipping',name,'(any old output remains unchanged)')
            continue
        path.write_bytes(files[i])
        print(path,len(files[i]),'bytes')


if __name__ == '__main__':
    main()

