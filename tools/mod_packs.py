"""MKP2 collections and MKP1 imports."""
import io
import re
import struct
import tempfile
import zipfile
import zlib
from pathlib import Path
from datetime import datetime
import soundfile
from build_content import PARTS, EVENTS, portrait, resample
from export_sd import NAMES
from voice_recipes import RECIPES

MB = 1024**2
LIMIT = (2*MB, MB, 10*MB)
AUDIO = ('.wav', '.ogg', '.flac', '.mp3')
KART = ['body.nsbmd','body.nsbtx','tire.nsbmd','tire.nsbtx','offsets']
KART_NAMES = ['Pipe Frame','Arcade','Retro','World','Red Fire 1','Red Fire 2','Red Fire 3']


def require(ok, message):
    if not ok:
        raise ValueError(message)


def model(blob, magic):
    require(len(blob)>=20 and blob[:4]==magic, 'This is not a compatible DS model, texture or animation.')
    size, _, count = struct.unpack_from('<IHH',blob,8)
    require(20<=size<=len(blob)<=size+3 and 0<count<=(size-16)//4, 'Incomplete DS file.')
    for (pos,) in struct.iter_unpack('<I',blob[16:16+4*count]):
        require(16+4*count<=pos<=size-8 and 8<=struct.unpack_from('<I',blob,pos+4)[0]<=size-pos,
                'Broken DS file. Try another download.')
    return blob + bytes(-len(blob)%4)


def decode(kind, raw):
    payload = raw[16:]
    require(len(raw)<=LIMIT[kind] and raw[:16]==struct.pack('<4sIII',b'MKP1',kind,len(payload),zlib.crc32(payload)),
            'Damaged or incompatible '+NAMES[kind])
    return decode_section(kind,payload,18,7)


def decode_section(kind,payload,d,k):
    n = (d*48,(k+1)*20,d*96)[kind]
    require(len(payload)>n,'Missing model or sound data.')
    table, data = payload[:n], payload[n:]
    require(data, 'Empty pack.')
    rows = []
    if kind==2:
        for start,size in struct.iter_unpack('<II',table):
            require(size<=48000 and start+size<=len(data),'Broken voice clip.')
            rows.append(data[start:start+size])
        return [rows[i:i+12] for i in range(0,d*12,12)]
    cursor = 0
    for row in struct.iter_unpack('<5I' if kind else '<16s8I',table[20*kind:]):
        if not kind:
            label,base,*row = row
            name = label.split(b'\0')[0].decode('ascii')
            require(0<base+1<=12 and 0<len(name)<=15,'Invalid character.')
        tail = 224 if kind else 544
        require(row[0]==cursor and row[-1]+tail<=len(data),'Broken model table.')
        parts = []
        for j,(a,b) in enumerate(zip(row,row[1:])):
            require(a<=b and b%4==0,'Broken model length.')
            if kind and j>=2 and row[2]==row[4]:
                parts.append(b'')
            else:
                magic = b'BCA0' if not kind and j>=2 else (b'BMD0',b'BTX0')[j%2]
                parts.append(model(data[a:b],magic))
        cursor = row[-1]+tail
        parts.append(data[row[-1]:cursor])
        rows.append(parts if kind else [name,base,parts])
    require(cursor==len(data),'Unexpected extra model data.')
    return rows


def section(kind, rows):
    table, data, seen = bytearray(20 if kind==1 else 0), bytearray(), {}
    for row in rows:
        if kind==2:
            require(len(row)==12,'Expected twelve voice events.')
            for clip in row:
                if clip not in seen:
                    seen[clip] = len(data),len(clip)
                    data.extend(clip)
                table.extend(struct.pack('<II',*seen[clip]))
        else:
            if not kind:
                name,base,row = row
                table.extend(struct.pack('<16sI',name.encode('ascii'),base))
            for part in row:
                table.extend(struct.pack('<I',len(data)))
                data.extend(part)
        require(len(data)+len(table)<=24*MB, 'Pack too large. Try a smaller download.')
    return table+data


def encode(kind, rows):
    require(len(rows)==(18,7,18)[kind],'Wrong number of slots.')
    payload = section(kind,rows)
    raw = struct.pack('<4sIII',b'MKP1',kind,len(payload),zlib.crc32(payload))+payload
    decode(kind,raw)
    return raw


def read_files(path):
    if path.suffix.lower()!='.zip':
        require(path.stat().st_size<=32*MB,'Choose a file smaller than 32 MB.')
        return {path.name:path.read_bytes()}
    files = {}
    with zipfile.ZipFile(path) as archive:
        require(len(archive.infolist())<=4096,'Too many files in this ZIP.')
        total = 0
        for item in archive.infolist():
            name = item.filename.replace('\\','/')
            if item.is_dir() or '__MACOSX/' in name or Path(name).name.startswith('.'):
                continue
            if not name.lower().endswith(AUDIO+('.xdelta','.mkpack','.nsbmd','.nsbtx','.nsbca','.png','offsets','name.txt')):
                continue
            total += item.file_size
            require(total<=96*MB and item.file_size<=32*MB,'ZIP too large. Pick a smaller set of files.')
            require(name not in files,'Duplicate files in the ZIP.')
            files[name] = archive.read(item)
    return files


def groups(files):
    """Offer each complete model individually even in a multi-item ZIP."""
    lower = {k.lower():k for k in files}
    require(len(lower)==len(files),'Duplicate filenames. Choose a different ZIP.')
    result = []
    for key in lower:
        if not key.endswith('.nsbmd'):
            continue
        prefix = key[:-6]
        folder = key[:-len(Path(key).name)]
        # Some drivers ship one shared animation for all four race states.
        # Don't silently fill gaps in a partially named animation set.
        suffixes = PARTS
        if prefix+'.nsbca' in lower and not any(prefix+x in lower for x in PARTS[2:]):
            suffixes = PARTS[:2]+['.nsbca']*4
        if all(prefix+x in lower for x in suffixes):
            parts = [files[lower[prefix+x]] for x in suffixes]
            for x in ('portrait.png','name.txt'):
                parts.append(files.get(lower.get(folder+x)))
            result.append((0,lower[key],parts))
        elif prefix==folder+'body' and folder+'body.nsbtx' in lower and folder+'offsets' in lower:
            result.append((1,lower[key],[files.get(lower.get(folder+x),b'') for x in KART]))
    return result


def audio(blob):
    with soundfile.SoundFile(io.BytesIO(blob)) as src:
        require(src.channels in (1,2) and 8000<=src.samplerate<=192000,'Use mono or stereo audio at 8–192 kHz.')
        return resample(bytes(src.buffer_read(src.samplerate*3,dtype='int16')),src.channels,src.samplerate,'Clip')


def assignments(names):
    stems = {n:Path(n).stem.lower() for n in names}
    for recipe in RECIPES.values():
        hits = {}
        for event,key in zip(EVENTS,recipe):
            k = key.lower()
            options = [n for n,s in stems.items() if s==k or s.startswith(k+'_') or s.endswith(' - '+k)]
            if options:
                hits[event] = min(options,key=lambda n:len(stems[n]))
        if len(hits)==12:
            return hits
    return {s:n for n,s in stems.items() if s in EVENTS and list(stems.values()).count(s)==1}


def save(target, raw, original):
    unpack(raw)
    folder = target.parent
    folder.mkdir(parents=True,exist_ok=True)
    require((target.read_bytes() if target.exists() else None)==original,
            'The SD card changed. Please open it again.')
    if original==raw:
        return
    if original is not None:
        backup = folder/'Backups'/datetime.now().strftime('%Y%m%d-%H%M%S-%f')
        backup.mkdir(parents=True)
        (backup/target.name).write_bytes(original)
        require((backup/target.name).read_bytes()==original,'Could not verify backup.')
    with tempfile.NamedTemporaryFile(dir=folder,delete=False) as f:
        temp = Path(f.name)
        f.write(raw)
    try:
        require(temp.read_bytes()==raw,'Could not verify the new file.')
        temp.replace(target)
    finally:
        temp.unlink(missing_ok=True)


def pack(drivers,karts,voices):
    d,k = len(drivers),len(karts)
    require(len(voices)==d and (d or k),'Add a driver or kart first.')
    require(d<=60 and k<=7,'One pack holds up to 60 drivers and 7 karts.')
    for base in range(12):
        require(sum(x[1]==base for x in drivers)<=18,'Choose another base driver. Local play supports 18 per base.')
    sections = [section(0,drivers) if d else b'',
                section(1,[parts for _,parts in karts]) if k else b'',
                section(2,voices) if any(any(row) for row in voices) else b'']
    labels = b''.join(struct.pack('<12s',name.encode('ascii')) for name,_ in karts)
    data = struct.pack('<5I',d,k,*map(len,sections))+labels.ljust(84,b'\0')+b''.join(sections)
    raw = struct.pack('<4sI',b'MKP2',zlib.crc32(data))+data
    unpack(raw)
    return raw


def unpack(raw):
    require(112<=len(raw)<=24*MB and raw[:8]==struct.pack('<4sI',b'MKP2',zlib.crc32(raw[8:])),
            'Invalid, damaged or oversized collection. Maximum size is 24 MB.')
    d,k,a,b,c = struct.unpack_from('<5I',raw,8)
    require(d<=60 and k<=7 and (d or k) and bool(d)==bool(a) and bool(k)==bool(b)
            and (d or not c) and 112+a+b+c==len(raw),'Invalid collection sizes.')
    drivers = decode_section(0,raw[112:112+a],d,k) if a else []
    bodies = decode_section(1,raw[112+a:112+a+b],d,k) if b else []
    voices = decode_section(2,raw[-c:],d,k) if c else [[b'']*12 for _ in drivers]
    names = [raw[28+i*12:40+i*12].split(b'\0')[0].decode('ascii') for i in range(k)]
    require(all(0<len(x)<=11 and x.isprintable() for x in names),'Bad kart name.')
    require(all(sum(row[1]==base for row in drivers)<=18 for base in range(12)),'Too many drivers on one base.')
    return drivers,[[n,p] for n,p in zip(names,bodies)],voices


def legacy(folder):
    def read(kind):
        path = folder/NAMES[kind]
        if not path.exists():
            return []
        require(path.stat().st_size<=LIMIT[kind],'Old pack too large.')
        return decode(kind,path.read_bytes())
    drivers,bodies,voices = read(0),read(1),read(2)
    kept = [i for i,row in enumerate(drivers) if row[0]!='Spare']
    return ([drivers[i] for i in kept],[[n,p] for n,p in zip(KART_NAMES,bodies)],
            [voices[i] if voices else [b'']*12 for i in kept])

