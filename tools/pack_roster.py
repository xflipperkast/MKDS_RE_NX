from pathlib import Path
import sys,zipfile,struct
sys.path.insert(0,"build/rosterdeps")
from ndspy import rom,narc,lz10
from PIL import Image
root=Path("Custom Stuff")
out=Path("decomp/include/roster_assets.h")
def archive(r,n):
 a=narc.NARC(lz10.decompress(r.getFileByName("data/"+n+".carc")))
 return {a.filenames.filenameOf(i).split('/')[-1]:bytes(x) for i,x in enumerate(a.files)}
def game(n):
 return rom.NintendoDSRom(Path(n).read_bytes())
def portrait(r,c):
 a=archive(r,'Main2D_us')
 t=a["player_character_M.nce.ncgr"][48+c*512:48+(c+1)*512]
 p=a["player_character_M_o.NCLR"][40+c*32:40+(c+1)*32]
 assert len(t)==512 and len(p)==32
 return t,p
def png(path):
 im=Image.open(path).convert("RGBA")
 q=im.convert("RGB").quantize(15)
 pal=q.getpalette()+[0]*45
 p=[0]+[(pal[i]>>3)|((pal[i+1]>>3)<<5)|((pal[i+2]>>3)<<10) for i in range(0,45,3)]
 def pixel(x,y):return q.getpixel((x,y))+1 if im.getpixel((x,y))[3]>100 and im.getpixel((x,y))!=im.getpixel((0,0)) else 0
 t=bytes(pixel(x,y)+16*pixel(x+1,y) for j in range(0,32,8) for i in range(0,32,8) for y in range(j,j+8) for x in range(i,i+8,2))
 return t,struct.pack("<16H",*p)
slots=[
 ("SNES Mario",0,"snes mario new"),("SNES Luigi",7,"snes luigi"),("Toadette",2,"Toadette"),("Rosalina",10,"Rosalina.zip"),
 ("SM64 Mario",0,2),("King Boo",11,"k boo"),("Monty Mole",2,"Monty Mole.zip"),("Hammer Bro",7,0),
 ("Lakitu",0,1),("Wiggler",11,3),("Kanga Yoshi",6,4),("TV Toad",2,"Toad (Super Show).zip")]
slots.extend([("Baby Mario",9,12),("Baby Luigi",2,13),("Rosalina II",4,14),
              ("Talking Flower",2,15),("E. Gadd",8,16),("Bob-omb",10,17)])
base=game(next(Path('../Archive').glob('Vanilla*/MARIO*.nds')))
vanilla=archive(base,'KartModelSub')
# Original 16x16 badge designs for drivers supplied without menu portraits.
badges={}
for line in Path('tools/roster_icons.txt').read_text().splitlines():
 if line.isdigit():
  badge=badges[int(line)]=[]
 else:
  assert len(line)==16,line
  badge.append(line)
def badge_icon(rows):
 assert len(rows)==16
 colors=[0,0x231632,0xfffaf0,0xfd283e,0xffcb24,0xffbe87,0x914029,0x20b652,0x35d5ed,0x395beb,0xff719f,0xee873a,0xb9aee1]
 p=struct.pack('<16H',*[(c>>19)|((c>>11&31)<<5)|((c>>3&31)<<10) for c in colors],0,0,0)
 t=bytes('.kwrysbgtupoa'.index(rows[y//2][x//2])*17 for j in range(0,32,8) for i in range(0,32,8) for y in range(j,j+8) for x in range(i,i+8,2))
 return t,p
portraits={"Rosalina":"rosalina", "Rosalina II":"rosalina",
           "King Boo":"king_boo", "Hammer Bro":"hammer_bro"}
data=bytearray()
rows=[]
for idx,(name,c,src) in enumerate(slots):
 t,p=portrait(base,c)
 if isinstance(src,int):
  # Only the driver resources are kept from the five standalone patches.
  with zipfile.ZipFile('tools/extra_drivers.zip' if src>=12 else 'tools/roster_patch_assets.zip') as z:
   if src==15:
    icon=z.read('15/icon')
    t,p=icon[:512],icon[512:]
   a={Path(n).name:z.read(n) for n in z.namelist() if n.startswith(f'{src}/P_')}
   if src==4:
    icon=z.read('4/portrait.bin')
    t,p=icon[:512],icon[512:]
 elif src.endswith('.zip'):
  z=zipfile.ZipFile(root/src)
  a={Path(n).name:z.read(n) for n in z.namelist() if Path(n).name.startswith('P_')}
 else:
  a={x.name:x.read_bytes() for x in (root/src).rglob('P_*') if 'menu' not in str(x).lower()}
  if idx==1:t,p=png(root/src/'Icons/css.png')
  if idx==2:t,p=png(root/src/'UI/ToadetteIcon.png')
 if name in portraits:
  icon=Path(f"tools/{portraits[name]}_portrait.bin").read_bytes()
  assert len(icon)==544
  t,p=icon[:512],icon[512:]
 elif idx in badges:t,p=badge_icon(badges[idx])
 offsets=[]
 for suffix,magic in zip(['.nsbmd','.nsbtx','_drive.nsbca','_spin.nsbca','_win.nsbca','_lose.nsbca'],[b'BMD0',b'BTX0']+[b'BCA0']*4):
  b=next(v for k,v in a.items() if k.endswith(suffix))
  if name=="E. Gadd":
   import egadd_model
   if suffix=='.nsbmd':b=egadd_model.model(b)
   if suffix=='.nsbtx':b=egadd_model.texture(b)
  assert b[:4]==magic and int.from_bytes(b[8:12],'little')==len(b),(name,suffix,len(b),b[:16])
  offsets.append(len(data))
  data.extend(b)
  while len(data)%4:data.append(0)
 offsets.append(len(data))
 data.extend(t+p)
 rows.append('    {"%s", %d, {%s}},'%(name,c,', '.join(map(str,offsets))))
with out.open('w') as f:
 f.write('// Generated from local Custom Stuff by tools/pack_roster.py\n')
 f.write('const RosterDriver rosterDrivers[18] = {\n'+'\n'.join(rows)+'\n};\n')
 f.write('const unsigned char rosterBytes[] __attribute__((aligned(32))) = {\n')
 for i in range(0,len(data),32):f.write(','.join(map(str,data[i:i+32]))+',\n')
 f.write('};\n')
