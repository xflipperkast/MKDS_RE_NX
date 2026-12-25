"""Build the professor's head in the original driver's animated head joint."""
import math
import struct
from ndspy.texture import NSBTX

# Swatches on both face frames so the driver looks the same during spin-outs.
COLORS = (0xffc48c, 0xffede0, 0xffffff, 0xcd835e, 0x214c54, 0x48979a,
          0x89d7ce, 0x963c30, 0xf57852, 0xe9a475, 0x357377)

def texture(src):
    tex = NSBTX(src)
    dict(tex.textures)['P_main'].isColor0Transparent = False
    for frame in ('P_face.1', 'P_face.2'):
        t = dict(tex.textures)[frame]
        assert t.width == t.height == 32 and t.format == 3
        t.data1 = bytes((x//2 + (y//8%2)*8)*17 for y in range(32) for x in range(16))
        pal = dict(tex.palettes)[frame+'_pl']
        for i, rgb in enumerate(COLORS):
            pal.colors[i] = tuple((rgb >> shift) & 31 for shift in (19,11,3)) + (0,)
    return tex.save()

def encode(commands):
    data = bytearray()
    for i in range(0,len(commands),4):
        group = commands[i:i+4]
        data.extend(bytes(op for op,_ in group).ljust(4,b'\0'))
        for _,arg in group:
            data.extend(arg)
    return data

def body(src):
    # The source mixes the hat and neck with the coat. Keep the two neck
    # anchors, drop the hat strips and rewrite relative positions as absolute.
    state = {20:struct.pack('<I',2)}
    v = [0]*3
    out = []
    i = 0
    while i < len(src):
        ops = src[i:i+4]
        i += 4
        for op in ops:
            n = {0:0,20:4,33:4,34:4,35:8,37:4,38:4,40:4,64:4,65:0}[op]
            arg = src[i:i+n]
            i += n
            if op in (20,33,34):
                state[op] = arg
            elif op == 64:
                mode = arg
                vertices = []
            elif op == 65:
                if mode == bytes(4):
                    vertices = [p for j in range(0,len(vertices),3)
                                if all(vertices[j+k] for k in range(3)) for p in vertices[j:j+3]]
                if not any(vertices):
                    continue
                assert all(vertices)
                out.append((64,mode))
                last = {}
                for params,pos in vertices:
                    for code in (20,34,33):
                        if last.get(code) != params[code]:
                            out.append((code,params[code]))
                    out.append((35,struct.pack('<hhhxx',*pos)))
                    last = params
                out.append((65,b''))
            elif op:
                if op == 35:
                    v[:] = struct.unpack('<hhhxx',arg)
                elif op == 40:
                    for j in range(3):
                        v[j] += ((int.from_bytes(arg,'little') >> (10*j) & 1023)^512)-512
                else:
                    v[0],v[op-36] = struct.unpack('<hh',arg)
                hat = state[20][0] == 6 and v[1] < -200
                vertices.append(None if hat else (state.copy(),tuple(v)))
    return out

def head():
    # Local axes are forward, down, sideways. All dimensions use DS vertex units.
    out = []  # Scene commands already select the head joint for this shape.
    def strip(color,points):
        out.append((64,struct.pack('<I',2)))
        out.append((34,struct.pack('<hh',32+64*(color%8),64+128*(color//8))))
        for xyz,normal in points:
            length = math.hypot(*normal)
            val = sum((round(x*511/length)&1023)<<(10*j) for j,x in enumerate(normal))
            out.append((33,struct.pack('<I',val)))
            out.append((35,struct.pack('<hhhxx',*map(round,xyz))))
        out.append((65,b''))
    def ring(n):
        for i in range(n+1):
            yield math.cos(i*math.tau/n),math.sin(i*math.tau/n)
    def oval(center,size,color,n=8,levels=4):
        for row in range(levels):
            points = []
            for x,z in ring(n):
                for h in (row,row+1):
                    t = math.pi*h/levels
                    unit = (x*math.sin(t),-math.cos(t),z*math.sin(t))
                    points.append(([c+r*u for c,r,u in zip(center,size,unit)],
                                   [u/r for r,u in zip(size,unit)]))
            strip(color,points)
    oval((85,-490,0),(880,575,830),0,12,6)
    for side in (-1,1):
        oval((-205,-498,side*754),(178,185,120),0,6,3)
        oval((-210,-496,side*850),(95,93,30),9,6,2)
        # Angled circular frames with a contrasting spiral on each lens.
        normal = (.90,-.16,.41*side)
        def lens(u,v,d):
            return ((878+.90*d-.41*side*u+.144*v,-647+v-.16*d,
                     side*355+.41*side*d+.90*u+.066*side*v),normal)
        for outer,inner,d1,d2,color in [(190,185,-102,20,4),(185,157,20,27,10),(157,0,27,33,5)]:
            strip(color,[lens(x*r,y*r,d) for x,y in ring(10) for r,d in ((outer,d1),(inner,d2))])
        points = []
        for j in range(15):
            t = j*.64
            for r in (150-j*9,120-j*9):
                points.append(lens(math.cos(t)*r,math.sin(t)*r,39))
        strip(6,points)
    oval((962,-466,0),(165,114,142),0)
    # Smile and single tooth follow the front curvature of the cheeks.
    def mouth(y,z,depth):
        # Interpolate on the two lower rings of the 12-sided head.
        h = (y+490)/575
        radius = 1-h*math.tan(math.pi/12) if h < .5 else math.cos(math.pi/6)-(h-.5)
        x = 85+880*(radius-abs(z)/830*math.tan(math.pi/12))
        return ((x+depth,y,z),(1,.65,0))
    for half in (0,1):
        points = []
        for z in range(-240,241,60):
            bottom = -80-abs(z)*.94
            rows = (-335+abs(z)*.12,min(-203,bottom),bottom)
            points.extend(mouth(y,z,8) for y in rows[half:half+2])
        strip(7,points)
    strip(8,[mouth(y,z,12) for z in range(-120,121,60)
             for y in (-182+abs(z)*.24,-88-abs(z)*.88)])
    strip(2,[mouth(y,z,18) for z in (-65,0,55) for y in (-332,-229)])
    # Swept white tuft.
    for y,r,dx,ty,tr,tx in [(-993,151,15,-1265,85,-50),(-1265,85,-50,-1288,48,-42),(-1288,48,-42,-1750,0,34)]:
        strip(2,[((cx+rr*x,cy,rr*z),(x,-.25,z)) for x,z in ring(7)
                 for cy,rr,cx in ((ty,tr,tx),(y,r,dx))])
    return out

def model(src):
    assert len(src)==6464 and src[860:864]==bytes.fromhex('40222123')
    coat = body(src[860:4776])
    face = head()
    a,b = encode(coat),encode(face)
    result = bytearray(src[:860])+a+b
    for offset,base in [(8,0),(24,20),(68,68),(84,68)]:
        struct.pack_into('<I',result,offset,len(result)-base)
    struct.pack_into('<I',result,840,len(a))
    struct.pack_into('<II',result,852,16+len(a),len(b))
    counts = [0,0]
    for code,arg in coat+face:
        if code==64:
            mode = arg[0]
            count = 0
        elif code==35:
            count += 1
        elif code==65:
            counts[0] += count
            counts[1] += count//3 if mode==0 else count-2
    struct.pack_into('<HHH',result,104,*counts,counts[1])
    return bytes(result)

