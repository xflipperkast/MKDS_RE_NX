"""Prepare one Switch build's assets without editing the project's packed files."""
import argparse
import io
from pathlib import Path
import re
import shutil
import struct
import subprocess
import wave

ROOT = Path(__file__).resolve().parents[1]
ROSTER = Path('decomp/include/roster_assets.h')
KARTS = Path('decomp/include/kart_skins.h')
VOICES = Path('port/platform/roster_pcm.inc')
EMPTY = {
    ROSTER: 'const RosterDriver rosterDrivers[18] = {0};\nconst unsigned char rosterBytes[544] = {0};\n',
    KARTS: 'static const unsigned skinOffsets[KART_SKIN_COUNT][5] = {0};\nstatic const unsigned char skinBytes[224] = {0};\n',
    VOICES: 'static const VoiceClip voiceClips[18][12] = {0};\nstatic const char voicePCM[2] = {0};\n',
}
EVENTS = 'select kart spin hit wipeout fail boost item success first finish loss'.split()
PARTS = ['.nsbmd', '.nsbtx', '_drive.nsbca', '_spin.nsbca', '_win.nsbca', '_lose.nsbca']
ROW = re.compile(r'\{"([^"]+)", (\d+), \{([\d, ]+)\}\}')


def portrait(path):
    try:
        from PIL import Image, ImageOps
    except ImportError:
        # WSL users can reuse Pillow from the Windows Python installation.
        if shutil.which('wslpath') and shutil.which('py.exe'):
            script = subprocess.check_output(['wslpath','-w',str(Path(__file__).resolve())],text=True).strip()
            code = ("import io,runpy,sys; pack=runpy.run_path(sys.argv[1])['portrait']; "
                    "sys.stdout.buffer.write(pack(io.BytesIO(sys.stdin.buffer.read())))")
            result = subprocess.run(['py.exe','-3.11','-P','-c',code,script],
                                    input=path.read_bytes(),stdout=subprocess.PIPE)
            if result.returncode == 0 and len(result.stdout) == 544:
                return result.stdout
        raise ValueError('PNG portraits need Pillow in your build environment (python3 -m pip install Pillow)')
    with Image.open(path, formats=['PNG']) as src:
        im = ImageOps.pad(src.convert('RGBA'), (32, 32), method=Image.Resampling.NEAREST)
    visible = [a >= 128 for a in im.getchannel('A').getdata()]
    if not any(visible):
        raise ValueError(f'{path} is fully transparent')
    image = im.convert('RGB').quantize(15)
    colors = image.getpalette()
    palette = [0] + [(r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)
                     for r, g, b in zip(colors[::3], colors[1::3], colors[2::3])]
    pixels = [i+1 if show else 0 for i, show in zip(image.getdata(), visible)]
    tile = bytes(pixels[y*32+x] | (pixels[y*32+x+1] << 4)
                 for j in range(0,32,8) for i in range(0,32,8)
                 for y in range(j,j+8) for x in range(i,i+8,2))
    return tile + struct.pack('<16H', *(palette + [0]*16)[:16])


def voice(path):
    with wave.open(str(path), 'rb') as wav:
        channels, rate = wav.getnchannels(), wav.getframerate()
        if channels not in (1, 2) or wav.getsampwidth() != 2 or not 8000 <= rate <= 192000:
            raise ValueError(f'{path} needs 16-bit mono or stereo PCM WAV, 8–192 kHz')
        raw = wav.readframes(rate*3)
    return resample(raw, channels, rate, path)


def resample(raw, channels, rate, path):
    samples = [sum(frame)/channels for frame in struct.iter_unpack('<'+'h'*channels, raw)]
    peak = max(map(abs, samples), default=0)
    if not peak:
        raise ValueError(f'{path} is empty or silent')
    result = bytearray()
    for i in range(len(samples)*16000//rate):
        j, f = divmod(i*rate, 16000)
        value = samples[j] + (samples[min(j+1,len(samples)-1)]-samples[j])*f/16000
        result.append(round(value*126/peak) & 255)
    if not result:
        raise ValueError(f'{path} is too short')
    return bytes(result)


def read_voices(text):
    bank = bytes(int(x,8) for x in re.findall(r'\\([0-7]{3})', text))
    clips = [[b'']*12 for _ in range(18)]
    for index, row in re.findall(r'\[(\d+)\] = \{(.*)\},', text):
        pairs = re.findall(r'\{(\d+),(\d+)\}', row)
        if len(pairs) != 12:
            raise ValueError('Invalid packed voice row')
        clips[int(index)] = [bank[int(a):int(a)+int(n)] for a,n in pairs]
    return clips


def write_voices(clips):
    bank, ranges = bytearray(), {}
    out = io.StringIO()
    print('static const VoiceClip voiceClips[18][12] = {', file=out)
    for index,row in enumerate(clips):
        offsets = []
        for pcm in row:
            if pcm not in ranges:
                ranges[pcm] = (len(bank),len(pcm))
                bank.extend(pcm)
            offsets.append('{%d,%d}' % ranges[pcm])
        print(f'    [{index}] = {{' + ','.join(offsets) + '},', file=out)
    print('};\nstatic const char voicePCM[] =', file=out)
    for i in range(0,len(bank),64):
        print('"' + ''.join('\\%03o'%v for v in bank[i:i+64]) + '"', file=out)
    return out.getvalue() + '"";\n'


def replace(folder, name, parts, clips):
    files = [p for p in folder.iterdir() if not p.name.startswith('.')]
    if not files:
        raise ValueError(f'{folder} is empty')
    model = {}
    seen = set()
    for path in files:
        key = path.name.lower()
        if key in seen or not path.is_file():
            raise ValueError(f'Expected unique files directly in {folder}: {path.name}')
        seen.add(key)
        if key == 'portrait.png':
            parts[6] = portrait(path)
        elif key == 'name.txt':
            name = path.read_text(encoding='utf-8-sig').strip()
            if not re.fullmatch(r"[A-Za-z0-9 .'-]{1,14}", name):
                raise ValueError(f'{path} needs 1–14 simple letters, digits, spaces or . - \'')
        elif key.endswith('.wav') and key[:-4] in EVENTS:
            clips[EVENTS.index(key[:-4])] = voice(path)
        else:
            index = next((i for i,suffix in enumerate(PARTS) if key.endswith(suffix)), None)
            if index is None or index in model:
                raise ValueError(f'Unknown or duplicate file: {path}')
            blob = path.read_bytes()
            magic = [b'BMD0', b'BTX0', b'BCA0'][min(index,2)]
            if blob[:4] != magic or len(blob)<16 or int.from_bytes(blob[8:12],'little') != len(blob):
                raise ValueError(f'Invalid DS asset: {path}')
            model[index] = blob + bytes(-len(blob)%4)
    if model:
        missing = [s for i,s in enumerate(PARTS) if i not in model]
        if missing:
            raise ValueError(f'{folder} needs the complete model set. Missing: {", ".join(missing)}')
        parts[:6] = [model[i] for i in range(6)]
    print(f'{folder.name} -> {name}: {", ".join(sorted(seen))}')
    return name


def customize(folder, roster, voices):
    header, data = roster.split('aligned(32))) = {')
    rows = ROW.findall(header)
    if len(rows) != 18:
        raise ValueError('Expected the bundled 18-driver roster')
    if not folder.is_dir():
        raise ValueError(f'Create {folder}/King Boo/ and add portrait.png or select.wav first')
    folders = {}
    for p in folder.iterdir():
        if p.name.startswith('.'):
            continue
        key = p.name.casefold()
        if key in folders or not p.is_dir() or key not in {r[0].casefold() for r in rows}:
            raise ValueError(f'Unknown or duplicate slot: {p}. Use a driver folder listed in Custom Stuff/CUSTOMSTUFFREADME.md')
        folders[key] = p
    if not folders:
        raise ValueError(f'No driver folders in {folder}')
    raw = bytes(map(int,re.findall(r'\d+',data)))
    clips = read_voices(voices)
    packed = bytearray()
    lines = ['const RosterDriver rosterDrivers[18] = {']
    for i,(name,base,offsets) in enumerate(rows):
        starts = list(map(int,offsets.split(',')))
        parts = [raw[a:b] for a,b in zip(starts, starts[1:]+[starts[-1]+544])]
        if name.casefold() in folders:
            name = replace(folders[name.casefold()],name,parts,clips[i])
        offsets = []
        for part in parts:
            offsets.append(str(len(packed)))
            packed.extend(part)
        lines.append('    {"%s", %s, {%s}},' % (name,base,', '.join(offsets)))
    lines.extend(['};','const unsigned char rosterBytes[] __attribute__((aligned(32))) = {'])
    lines.extend(','.join(map(str,packed[i:i+32]))+',' for i in range(0,len(packed),32))
    return '\n'.join(lines)+'\n};\n', write_voices(clips)


def prepare(mode, dest, root=ROOT):
    if dest.resolve() == root.resolve():
        raise ValueError('Use a separate build directory')
    for file, stub in EMPTY.items():
        target = dest/file
        if mode in ('sd','vanilla') or (mode == 'no-voices' and file == VOICES):
            target.write_text(stub)
        elif not (root/file).is_file():
            raise ValueError(f'Missing {file}. Use --vanilla or supply the packed assets.')
        else:
            target.write_bytes((root/file).read_bytes())
    if mode == 'custom':
        roster, voices = customize(root/'Custom Stuff/Drivers', (dest/ROSTER).read_text(), (dest/VOICES).read_text())
        (dest/ROSTER).write_text(roster)
        (dest/VOICES).write_text(voices)
    print('Switch content:',mode)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('mode', choices=['sd','full','vanilla','no-voices','custom'])
    parser.add_argument('dest', type=Path)
    args = parser.parse_args()
    try:
        prepare(args.mode,args.dest)
    except (ValueError, OSError, wave.Error, EOFError) as error:
        parser.error(str(error))

