"""Import complete player models from a locally supplied MKDS patch."""
import io
import lzma
from pathlib import Path
import tempfile
import pyxdelta
from ndspy import rom, narc, lz10
from mod_packs import require, PARTS, MB


def varint(n):
    result = bytes([n & 127])
    while n > 127:
        n >>= 7
        result = bytes([128 | (n & 127)]) + result
    return result


def normalized(raw):
    """Expand optional XZ sections for pyxdelta. Keep window checksums intact."""
    f = io.BytesIO(raw)
    def take(n):
        b = f.read(n)
        require(len(b)==n,'Truncated patch.')
        return b

    def number():
        n = 0
        for _ in range(5):
            byte = take(1)[0]
            n = n*128+(byte&127)
            if byte<128:
                return n
        raise ValueError('Bad patch number.')

    magic = b'\xd6\xc3\xc4\0'
    require(take(4)==magic,'Choose an Xdelta 3 patch.')
    flags = take(1)[0]
    require(not flags&~5,'Unsupported Xdelta code table.')
    secondary = take(1)[0] if flags&1 else 0
    require(secondary in (0,2),'Unsupported Xdelta compression.')
    if flags&4:
        take(number())
    out = bytearray(magic+b'\0')
    streams = [None]*3
    total = 0
    while f.tell()<len(raw):
        flag = take(1)[0]
        require(flag in (0,1,4,5),'Unsupported window type.')
        out.append(flag)
        if flag&1:
            length,start = number(),number()
            require(start+length<=160*MB,'Invalid ROM range.')
            out.extend(varint(length)+varint(start))
        length = number()
        end = f.tell()+length
        size = number()
        total += size
        require(0<size<=64*MB and total<=160*MB,'Patch is too large.')
        mask = take(1)[0]
        require(mask<=7 and (not mask or secondary==2),'Invalid patch compression.')
        lengths = [number() for _ in streams]
        checksum = take(4) if flag&4 else b''
        sections = []
        for i,n in enumerate(lengths):
            if mask & (1<<i):
                stop = f.tell()+n
                count = number()
                require(0<count<=64*MB and stop>f.tell(),'Invalid XZ section.')
                if streams[i] is None or streams[i].eof:
                    streams[i] = lzma.LZMADecompressor(memlimit=128*MB)
                data = streams[i].decompress(take(stop-f.tell()),max_length=count+1)
                require(len(data)==count and not streams[i].unused_data,'Broken compressed patch.')
            else:
                data = take(n)
            sections.append(data)
        require(f.tell()==end,'Broken patch window.')
        body = varint(size)+b'\0'+b''.join(varint(len(b)) for b in sections)+checksum+b''.join(sections)
        out.extend(varint(len(body))+body)
        require(len(out)<=160*MB,'Patch is too large.')
    return out


def models(path):
    game = rom.NintendoDSRom(path.read_bytes())
    raw = game.getFileByName('data/KartModelSub.carc')
    require(raw[0]==16 and 0<int.from_bytes(raw[1:4],'little')<=16*MB,'No supported DS character archive.')
    archive = narc.NARC(lz10.decompress(raw))
    result = {}
    for i,blob in enumerate(archive.files):
        name = archive.filenames.filenameOf(i)
        if name and Path(name).name.upper().startswith('P_'):
            result[name] = bytes(blob)
    return result


def region_hint(raw):
    header = raw[:512].lower()
    if any(token in header for token in (b'(usa)', b'(us)', b'(u)', b'amce')):
        return 'US'
    if any(token in header for token in (b'(europe)', b'(eu)', b'(e)', b'amcp')):
        return 'European'
    return 'matching'


def extract(base,raw):
    require(base.stat().st_size<=160*MB,'Select a clean MKDS ROM.')
    with base.open('rb') as f:
        require(f.read(16)[12:15]==b'AMC','Choose a Mario Kart DS .nds file.')
    with tempfile.TemporaryDirectory() as folder:
        patch = Path(folder)/'input.xdelta'
        target = Path(folder)/'output.nds'
        patch.write_bytes(normalized(raw))
        require(pyxdelta.decode(str(base),str(patch),str(target)),
                f'Patch failed. Check the original {region_hint(raw)} ROM and revision required by the creator. Your pack is unchanged.')
        before, after = models(base), models(target)
    result = {}
    for key in after:
        if not key.lower().endswith('.nsbmd'):
            continue
        names = [key[:-6]+suffix for suffix in PARTS]
        if all(n in after for n in names) and any(before.get(n)!=after[n] for n in names):
            result.update({n:after[n] for n in names})
    require(result,'The patch contains no changed, complete player character models.')
    return result
