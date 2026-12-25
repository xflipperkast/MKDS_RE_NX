"""Pack local driver voices for the Switch software mixer (Python 3.12)."""
import io, sys, zipfile, re, struct
from pathlib import Path
sys.path.insert(0, "build/rosterdeps")
import numpy as np
import soundfile as sf
from ndspy import rom, soundArchive

RATE = 16000
packs = {}
for path in Path("Custom Stuff").glob("* - *.zip"):
    with zipfile.ZipFile(path) as z:
        for name in z.namelist():
            if name.endswith((".wav", ".ogg")):
                packs[Path(name).stem] = z.read(name)

def read(key):
    matches = [k for k in packs if k == key or k.startswith(key+"_") or k.endswith(" - "+key)]
    if not matches:
        raise KeyError(key)
    return sf.read(io.BytesIO(packs[min(matches, key=len)]), always_2d=True)

def boo_wave():
    import audioop
    game = rom.NintendoDSRom(next(Path("../Archive").glob("Vanilla*/MARIO*.nds")).read_bytes())
    sdat = soundArchive.SDAT(next(x for x in game.files if x[:4]==b"SDAT"))
    waves = sdat.waveArchives[sdat.banks[40][1].waveArchiveIDs[0]][1].waves
    for wave in waves:
        assert int(wave.waveType)==2
        # Nitro ADPCM encodes the low nibble first.
        samples = np.frombuffer(wave.data[4:],dtype=np.uint8)
        state = struct.unpack_from("<hB",wave.data)
        raw,_ = audioop.adpcm2lin(((samples>>4)|(samples<<4)).tobytes(),2,state)
        yield np.frombuffer(raw,dtype="<i2").astype(float)[:,None]/32768, wave.sampleRate

def convert(src):
    x, rate = src if isinstance(src,tuple) else read(src)
    x = x.mean(axis=1)
    x -= x.mean()
    active = np.where(np.abs(x) > np.max(np.abs(x))*.024)[0]
    x = x[max(0,active[0]-rate//100):active[-1]+rate//18]
    if rate > RATE:
        h = np.arange(-32,33)
        lowpass = np.sinc(.92*RATE/rate*h)*np.hamming(len(h))
        x = np.convolve(x,lowpass/lowpass.sum(),'same')
    x = np.interp(np.arange(0,len(x),rate/RATE),np.arange(len(x)),x)
    x = x[:RATE*3]
    x[:45] *= np.linspace(0,1,45)
    x[-100:] *= np.linspace(1,0,100)
    return x/max(.001,np.max(np.abs(x)))

def segment(key,start,end):
    x,rate = key if isinstance(key,tuple) else read(key)
    return x[int(start*rate):int(end*rate)],rate

def numbered(prefix,indices):
    return [prefix+str(i) for i in indices]

def bob_voices():
    """Read the mono DSP ADPCM waves from the supplied Wii voice groups."""
    def decode(wave):
        def word(offset):
            return struct.unpack_from(">I", wave, offset)[0]
        assert wave[:4] == b"RWAV"
        info = word(16)+8
        data = word(24)+8
        assert wave[info] == 2 and wave[info+2] == 1
        rate = struct.unpack_from(">H",wave,info+4)[0]
        nibbles = word(info+12)
        channel = info+word(info+word(info+16))
        coef = info+word(channel+4)
        coefficients = struct.unpack_from(">16h",wave,coef)
        prev, older = struct.unpack_from(">hh",wave,coef+36)
        pcm = []
        start = data+word(channel)
        nibbles = min(nibbles, (len(wave)-start)*2)
        for frame in range(0,nibbles,16):
            p = start+frame//2
            header = wave[p]
            pred = (header>>4)*2
            a,b = coefficients[pred:pred+2]
            for i in range(2,min(16,nibbles-frame)):
                value = (wave[p+i//2] >> (0 if i%2 else 4)) & 15
                value = (value-16 if value>=8 else value) << (header&15)
                value += (1024+a*prev+b*older)>>11
                prev, older = max(-32768,min(32767,value)),prev
                pcm.append(prev)
        return np.array(pcm,dtype=float)[:,None]/32768,rate

    with zipfile.ZipFile(next(Path("Custom Stuff").glob("bob-omb*voice*.zip"))) as z:
        def group(num):
            blob = z.read(next(n for n in z.namelist() if Path(n).name.startswith(str(num)+"-")))
            archive = blob.index(b"RWAR")
            table = archive+int.from_bytes(blob[archive+16:archive+20],"big")
            data = archive+int.from_bytes(blob[archive+24:archive+28],"big")
            labels = re.findall(rb"VO/BMR/([A-Z0-9_/]+)",blob[:archive])
            assert len(labels)==int.from_bytes(blob[table+8:table+12],"big")
            for i,label in enumerate(labels):
                offset,length = struct.unpack_from(">II",blob,table+16+i*12)
                yield label.decode(),blob[data+offset:data+offset+length]
        sounds = dict(pair for n in (369,197,257,51) for pair in group(n))
        def menu(num):
            return sf.read(io.BytesIO(z.read(next(n for n in z.namelist() if n.endswith(f"Audio[{num}].wav")))),always_2d=True)
        return [menu(61),menu(62)] + [decode(sounds[key]) for key in
            ("DMG/SPN","DMG/S","DMG/L","STR/FAIL","DSH","ITM/TRW","ITM/SCES","GOL/TOP","GOL/GOD","GOL/BAD")]

def build():
    # Order: character, kart, spin, hit, wipeout, failed start, boost,
    # item, success, first place, good finish, loss.
    _, laugh = boo_wave()
    chuckle = segment(laugh,0,.68)
    short = segment(laugh,.22,.59)
    boo_drop = (laugh[0],12000)
    wig = segment("0x720",0,1.15)
    wig_short = segment("0xF6A0",0,.67)
    wig_hit = segment("0x210E0",0,.31)
    wig_fall = segment("0x210E0",.32,1.13)
    clips = {
        2: ["Toadette_SelectVoice1","Toadette_SelectVoice2"]+
           numbered("Toadette",[10,9,7,13,6,11,16,1,2,3]),
        3: ["VO_RS_JP_ACT.rwav","Dash 2","VO_RS_DMG_SPN.rwav","VO_RS_DMG_S.rwav",
            "VO_RS_DMG_L.rwav","VO_RS_STR_FAIL.rwav","Dash 1","VO_RS_ATK.rwav",
            "VO_RS_ITM_SCES.rwav","VO_RS_GOL_TOP.rwav","VO_RS_GOL_GOD.rwav","VO_RS_GOL_BAD.rwav"],
        4: ["It's a me, Mario","Let's a go","Doh","Ooph","Mamma Mia","Hrumph","Yahoo","Yah",
            "Haha","Here we go","Yippee","Mamma Mia"],
        5: [laugh,chuckle,boo_drop,short,boo_drop,short,chuckle,short,chuckle,laugh,chuckle,boo_drop],
        6: ["SeMenuVoiceChoropoo_1"]+numbered("SeVoiceChoropoo_",[4,6,3,7,1,5,8,12,17,14,13]),
        7: ["SeMenuVoiceBrosHammer_1"]+numbered("SeVoiceBrosHammer_",[2,10,8,11,14,3,6,4,13,7,12]),
        8: ["pVO_M_LK_SELECT_CHAR","Joy_L","Spin","DamS","DamL","Surprise_L","LK_RA_DASS",
            "Thrw","Sucs","Top","RankIn","LK_RD_LAFA"],
        9: [wig,wig_short,wig_fall,wig_hit,wig_fall,wig_hit,wig_short,wig_hit,wig_short,
            "0xF6A0",wig,wig_fall],
    }
    with zipfile.ZipFile('tools/extra_drivers.zip') as z:
        def events(driver, indexes):
            samples = []
            for n in indexes:
                data = z.read(f'audio/{driver}_{n}')
                x = np.frombuffer(data[4:],dtype='<i2').astype(float)
                samples.append((x[:,None], int.from_bytes(data[:4],'little')))
            return samples
        clips[12] = events(12,[7,6,3,1,3,1,5,0,2,4,5,3])
        clips[13] = events(13,[8,7,2,4,0,4,5,1,3,5,3,0])
        clips[14] = clips[3]
        clips[15] = events(15,[5,8,0,4,0,4,7,1,2,3,7,0])
        clips[16] = ["JA_SE_DCT_VO_"+name for name in (
            "LAUGH_1_01","EXCITE_1_01","QUESTION_3_01","QUESTION_1_02","FLAT_3_01",
            "FLAT_2_02","EXCITE_2_01","EXCITE_3_02","LAUGH_2_01","LAUGH_3_01","EXCITE_1_03","FLAT_1_01")]
        clips[17] = bob_voices()
    bank = bytearray()
    ranges = {}
    lines = []
    for driver,keys in clips.items():
        assert len(keys)==12
        offsets = []
        for key in keys:
            pcm = np.rint(convert(key)*126).astype('i1').tobytes()
            if pcm not in ranges:
                ranges[pcm] = (len(bank),len(pcm))
                bank.extend(pcm)
            offsets.append('{%d,%d}'%ranges[pcm])
        lines.append('    [%d] = {%s},'%(driver,','.join(offsets)))
    with Path("port/platform/roster_pcm.inc").open("w") as out:
        print("// Generated by tools/pack_voices.py. Signed mono PCM at 16000 Hz.",file=out)
        print("static const VoiceClip voiceClips[18][12] = {",*lines,"};",sep="\n",file=out)
        print("static const char voicePCM[] =",file=out)
        for i in range(0,len(bank),64):
            print('"'+''.join('\\%03o'%v for v in bank[i:i+64])+'"',file=out)
        print(';',file=out)
    print(len(ranges),"unique clips,",len(bank),"bytes")

if __name__=="__main__":
    build()

