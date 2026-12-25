"""Offline Windows installer for MKDS RE NX."""
import io
import re
import sys
import tkinter as tk
from tkinter import ttk, filedialog, messagebox
from pathlib import Path
import wave
import winsound
from PIL import Image, ImageDraw, ImageTk
from ndspy import texture, color
import driver_delta, struct
import mod_packs as m


def icon(name):
    image = Image.new('RGBA',(32,32))
    draw = ImageDraw.Draw(image)
    draw.rounded_rectangle((1,1,30,30),7,'#146bc1','white',2)
    draw.text((16,15),name[0].upper(),anchor='mm',font_size=21,fill='white')
    png = io.BytesIO()
    image.save(png,'PNG')
    return m.portrait(io.BytesIO(png.getvalue()))


def play(clip):
    buf = io.BytesIO()
    with wave.open(buf,'wb') as sound:
        sound.setparams((1,1,16000,0,'NONE',''))
        sound.writeframes(bytes(x^128 for x in clip))
    winsound.PlaySound(buf.getvalue(),winsound.SND_MEMORY)


def combo(parent, values, index=0, width=48):
    box = ttk.Combobox(parent,values=values,state='readonly',width=width)
    box.current(index)
    box.bind('<MouseWheel>',lambda e:'break')
    return box


def destination(path):
    if path.name.lower()=='custom':
        return path
    if path.name.lower()=='mkds_re_nx':
        return path/'Custom'
    if path.name.lower()=='switch':
        return path/'MKDS_RE_NX/Custom'
    return path/'switch/MKDS_RE_NX/Custom'


BASES = ['Mario','DK','Toad','Bowser','Peach','Wario','Yoshi','Luigi','Dry Bones','Daisy','Waluigi','R.O.B.']
PREFIX = 'MR DK KO KP PC WR YS LG KA DS WL RB'.split()


def preview(data):
    palette = struct.unpack('<16H',data[512:])
    image = Image.new('RGBA',(32,32))
    for y in range(32):
        for x in range(32):
            pos = ((y//8)*4+x//8)*32 + y%8*4 + x%8//2
            idx = (data[pos] >> (4*(x%2))) & 15
            if idx:
                image.putpixel((x,y),tuple(((palette[idx]>>s)&31)*255//31 for s in (0,5,10))+(255,))
    return image


def texture_preview(blob):
    try:
        color.prepareLUTs()
        archive = texture.NSBTX(blob)
        tex = archive.textures[0][1]
        pal = archive.palettes[0][1]
        pal.colors = [color.pack(*v) for v in pal.colors]
        return tex.renderAsImage(pal)
    except (ValueError,TypeError,IndexError,KeyError,AttributeError,NotImplementedError,struct.error,AssertionError):
        return None


class Installer:
    def __init__(self,root):
        self.root = root
        root.report_callback_exception = lambda t,v,tb: messagebox.showerror('Could not finish',str(v) or t.__name__)
        root.option_add('*Font','{Segoe UI} 10')
        style = ttk.Style()
        style.theme_use('clam')
        style.configure('TButton',padding=(9,6))
        style.configure('Go.TButton',background='#1264b3',foreground='white',font=('Segoe UI',10,'bold'))
        style.map('Go.TButton',background=[('active','#064887')])
        style.configure('Title.TLabel',font=('Segoe UI',14,'bold'),foreground='#163957')
        main = ttk.Frame(root,padding=16)
        main.pack(fill='both',expand=True)
        bar = ttk.Frame(main)
        bar.pack(fill='x')
        for title,action in [('New',self.new),('Open pack',self.open_pack),('+ Add file',self.add_file),
                             ('Save',self.save),('Save as',lambda:self.save(True)),('Install to SD',self.install)]:
            ttk.Button(bar,text=title,command=action,style='Go.TButton' if title in ('+ Add file','Install to SD') else 'TButton').pack(side='left',padx=3)
        body = ttk.Frame(main)
        body.pack(fill='both',expand=True,pady=14)
        left = ttk.Frame(body)
        left.pack(side='left',fill='y')
        self.summary = ttk.Label(left)
        self.summary.pack(anchor='w',pady=4)
        self.list = tk.Listbox(left,width=27,height=17,exportselection=False,activestyle='none',bd=0,
                               selectbackground='#1264b3',font=('Segoe UI',11))
        scroll = ttk.Scrollbar(left,command=self.list.yview)
        scroll.pack(side='right',fill='y')
        self.list.configure(yscrollcommand=scroll.set)
        self.list.pack(fill='both',expand=True)
        self.list.bind('<<ListboxSelect>>',lambda e:self.render())
        self.panel = ttk.Frame(body,padding=(16,0))
        self.panel.pack(side='left',expand=True,fill='both')
        self.status = tk.StringVar()
        ttk.Label(main,textvariable=self.status,wraplength=655).pack(anchor='w')
        root.minsize(700,480)
        self.dirty = False
        self.base_rom = None
        self.new()
        root.protocol('WM_DELETE_WINDOW',lambda: self.discard() and root.destroy())

    def discard(self):
        return not self.dirty or messagebox.askyesno('Unsaved changes','Discard your unsaved changes?')

    def new(self):
        if self.discard():
            self.replace(([],[],[]),None,None)

    def replace(self,collection,path,original):
        self.drivers,self.karts,self.voices = collection
        self.path,self.original = path,original
        self.refresh(0,False)

    def open_pack(self):
        path = filedialog.askopenfilename(title='Open a collection or an old pack',filetypes=[('MKDS packs','*.mkpack')])
        if path and self.discard():
            self.load(Path(path))

    def load(self,path):
        m.require(path.stat().st_size<=24*m.MB,'Choose a pack up to 24 MB.')
        raw = path.read_bytes()
        if raw[:4]==b'MKP1':
            m.require(path.name in m.NAMES,'Keep the original filenames for old packs.')
            rows = m.legacy(path.parent)
            m.require(rows[0] or rows[1],'Put the matching characters.mkpack beside the voices.')
            self.replace(rows,None,None)
            self.status.set('Imported old packs from this folder. Save as a new collection to keep editing.')
        else:
            self.replace(m.unpack(raw),path,raw)

    def refresh(self,index,dirty=True):
        self.dirty = dirty
        self.root.title(('? ' if dirty else '')+(self.path.name if self.path else 'New collection')+'   |   MKDS Mod Installer')
        self.list.delete(0,'end')
        for i,(name,base,parts) in enumerate(self.drivers):
            self.list.insert('end',f'  {i+1}     {name}')
        for name,parts in self.karts:
            self.list.insert('end','  Kart     '+name)
        self.summary.configure(text=f'{len(self.drivers)} drivers     /     {len(self.karts)} karts')
        if self.list.size():
            index = min(index,self.list.size()-1)
            self.list.selection_set(index)
            self.list.see(index)
        self.render()
        self.status.set('Changes are in memory. Save or install to keep them.' if dirty else str(self.path or 'Ready'))

    def selection(self):
        return self.list.curselection()[0] if self.list.curselection() else 0

    def picture(self,parent,im,label):
        if im is None:
            return
        frame = ttk.Frame(parent)
        frame.pack(side='left',padx=6)
        ratio = 112/max(im.size)
        image = ImageTk.PhotoImage(im.resize(tuple(max(1,round(n*ratio)) for n in im.size),Image.Resampling.NEAREST))
        widget = tk.Label(frame,image=image,bg='#213954',width=122,height=122)
        widget.image = image
        widget.pack()
        ttk.Label(frame,text=label).pack()

    def render(self):
        for child in self.panel.winfo_children():
            child.destroy()
        if not self.list.size():
            ttk.Label(self.panel,text='Build your own roster',style='Title.TLabel').pack(anchor='w',pady=12)
            for s in ['1   Add a driver or kart ZIP, or a driver Xdelta.',
                      '2   Pick a driver to add a picture or voice.',
                      '3   Save one pack or install it on your card.',
                      'Already have a pack? Choose Open pack.']:
                ttk.Label(self.panel,text=s).pack(anchor='w',pady=8)
            return
        index = self.selection()
        kart = index>=len(self.drivers)
        row = self.karts[index-len(self.drivers)] if kart else self.drivers[index]
        ttk.Label(self.panel,text=row[0],style='Title.TLabel').pack(anchor='w')
        pictures = ttk.Frame(self.panel)
        pictures.pack(anchor='w',pady=8)
        if not kart:
            self.picture(pictures,preview(row[-1][-1]),'Menu picture')
        self.picture(pictures,texture_preview(row[-1][1]),'Model texture')
        line = ttk.Frame(self.panel)
        line.pack(anchor='w',pady=5)
        ttk.Button(line,text='Edit name' if kart else 'Edit driver',command=lambda:self.edit(index)).pack(side='left')
        ttk.Button(line,text='Remove',command=lambda:self.remove(index)).pack(side='left',padx=6)
        if not kart:
            count = sum(bool(clip) for clip in self.voices[index])
            ttk.Label(self.panel,text=f'Base: {BASES[row[1]]}      Voice clips: {count} / 12').pack(anchor='w',pady=4)
            ttk.Button(self.panel,text='Add picture or sounds',command=self.add_file).pack(anchor='w')
            if count:
                bar = ttk.Frame(self.panel)
                bar.pack(anchor='w',pady=6)
                events = [e for e,c in zip(m.EVENTS,self.voices[index]) if c]
                box = combo(bar,events,width=10)
                box.pack(side='left')
                def sound(clear=False):
                    j = m.EVENTS.index(box.get())
                    if clear:
                        self.voices[index][j] = b''
                        self.refresh(index)
                    else:
                        play(self.voices[index][j])
                ttk.Button(bar,text='Listen',command=sound).pack(side='left',padx=4)
                ttk.Button(bar,text='Clear clip',command=lambda:sound(True)).pack(side='left')

    def remove(self,index):
        if not messagebox.askyesno('Remove item','Remove this item and its attached sounds from the collection?'):
            return
        if index<len(self.drivers):
            self.drivers.pop(index)
            self.voices.pop(index)
        else:
            self.karts.pop(index-len(self.drivers))
        self.refresh(index)

    def dialog(self,title):
        win = tk.Toplevel(self.root)
        win.title(title)
        win.transient(self.root)
        win.grab_set()
        panel = ttk.Frame(win,padding=15)
        panel.pack()
        return panel

    def edit(self,index,parts=None,name='',base=0,kart=False):
        adding = parts is not None
        if not adding:
            kart = index>=len(self.drivers)
            row = self.karts[index-len(self.drivers)] if kart else self.drivers[index]
            name,parts = row[0],row[-1]
            if not kart:
                base = row[1]
        panel = self.dialog('Add to pack' if adding else 'Edit')
        pics = ttk.Frame(panel)
        pics.pack()
        if not kart and parts[-1]:
            self.picture(pics,preview(parts[-1]),'Menu picture')
        self.picture(pics,texture_preview(parts[1]),'Model texture')
        limit = 11 if kart else 14
        ttk.Label(panel,text=f'Name in game (up to {limit} characters)').pack(anchor='w',pady=5)
        entry = ttk.Entry(panel,width=34)
        entry.insert(0,name[:limit])
        entry.pack()
        if not kart:
            ttk.Label(panel,text='Use stats from').pack(anchor='w',pady=4)
            stats = combo(panel,BASES,base,31)
            stats.pack()
        def apply():
            label = entry.get().strip()
            m.require(0<len(label)<=limit and re.fullmatch("[A-Za-z0-9 .'-]+",label),'Use a short name with letters A-Z, digits or spaces.')
            new = [label,parts] if kart else [label,stats.current(),parts[:6]+[parts[-1] or icon(label)]]
            self.change(new,kart,None if adding else index)
            panel.master.destroy()
        ttk.Button(panel,text='Add' if adding else 'Apply',command=apply,style='Go.TButton').pack(fill='x',pady=9)

    def change(self,row,kart,index=None,clips=None):
        drivers,karts,voices = self.drivers.copy(),self.karts.copy(),self.voices.copy()
        target = karts if kart else drivers
        if index is None:
            index = len(target)+(len(drivers) if kart else 0)
            target.append(row)
            if not kart:
                voices.append(clips or [b'']*12)
        else:
            target[index-len(drivers) if kart else index] = row
        m.pack(drivers,karts,voices)
        self.drivers,self.karts,self.voices = drivers,karts,voices
        self.refresh(index)

    def add_file(self):
        path = filedialog.askopenfilename(title='Choose a trusted mod or recording',
            filetypes=[('Mods and sounds','*.zip *.xdelta *.png *.wav *.ogg *.flac *.mp3 *.mkpack'),('All files','*.*')])
        if path:
            self.import_file(Path(path))

    def import_file(self,path):
        files = m.read_files(path)
        options = []
        for n,b in files.items():
            if n.lower().endswith('.xdelta'):
                options.append(('Character patch   /   '+n,'patch',b))
            elif n.lower().endswith('.mkpack'):
                if b[:4]==b'MKP2':
                    drivers,karts,voices = m.unpack(b)
                    for driver,clips in zip(drivers,voices):
                        options.append(('Driver   /   '+driver[0],'driver',(driver,clips)))
                    for kart in karts:
                        options.append(('Kart   /   '+kart[0],'kart',kart))
                else:
                    m.require(b[:4]==b'MKP1','Unknown pack. Try Open pack.')
                    k = int.from_bytes(b[4:8],'little')
                    m.require(k<3,'Unsupported pack.')
                    for i,row in enumerate(m.decode(k,b)):
                        if k==0 and row[0]!='Spare':
                            options.append(('Driver   /   '+row[0],'driver',(row,[b'']*12)))
                        elif k==1:
                            options.append(('Kart   /   '+m.KART_NAMES[i],'kart',[m.KART_NAMES[i],row]))
                        elif k==2 and any(row):
                            options.append((f'Voices   /   old driver {i+1}','clips',row))
        options.extend(self.model_options(files))
        sounds = {n:b for n,b in files.items() if n.lower().endswith(m.AUDIO)}
        if sounds:
            options.append(('Voices','sounds',sounds))
        for n,b in files.items():
            if n.lower().endswith('.png') and not (len(options)==1 and options[0][1]==0 and Path(n).name.lower()=='portrait.png'):
                options.append(('Picture   /   '+n,'png',b))
        self.choose_item(options,path.stem)

    def model_options(self,files):
        return [(('Driver','Kart')[k]+'   /   '+n,k,(n,parts)) for k,n,parts in m.groups(files)]

    def choose_item(self,options,stem):
        m.require(options,'No complete DS models, pictures or sounds found. Try a compatible ZIP or Xdelta.')
        if len(options)==1:
            self.use(options[0],stem)
            return
        panel = self.dialog('Choose one item to add')
        pick = combo(panel,[x[0] for x in options],width=60)
        pick.pack()
        def choose():
            item = options[pick.current()]
            panel.master.destroy()
            self.use(item,stem)
        ttk.Button(panel,text='Continue',command=choose).pack(pady=8)

    def use(self,item,stem):
        _,kind,obj = item
        i = self.selection()
        if kind=='patch':
            path = filedialog.askopenfilename(title=f'Pick the {driver_delta.region_hint(obj)} MKDS ROM required by the patch',
                      filetypes=[('Nintendo DS ROM','*.nds')],initialdir=self.base_rom.parent if self.base_rom else None)
            if path:
                self.base_rom = Path(path)
                self.status.set('Checking the patch and looking for changed drivers?')
                self.root.update_idletasks()
                try:
                    models = driver_delta.extract(self.base_rom,obj)
                finally:
                    self.status.set('Patch check finished. The original ROM is unchanged.')
                self.choose_item(self.model_options(models),stem)
        elif kind in (0,1):
            n,parts = obj
            name = re.sub("[^A-Za-z0-9 .'-]",'',stem).strip()
            if kind:
                m.require(len(parts[4])==224,'Expected a 224-byte kart offsets file.')
                data = [x+bytes(-len(x)%4) for x in parts[:4]]+[parts[4]]
                self.edit(i,data,name,kart=True)
            else:
                code = Path(n).stem.upper().removeprefix('P_')
                base = PREFIX.index(code) if code in PREFIX else 0
                if code=='BOBOMB':
                    name,base = 'Bob-omb',BASES.index('Waluigi')
                if parts[7]:
                    name = parts[7].decode('utf-8-sig').strip()
                data = [x+bytes(-len(x)%4) for x in parts[:6]]
                data.append(m.portrait(io.BytesIO(parts[6])) if parts[6] else None)
                self.edit(i,data,name,base)
        elif kind=='kart':
            self.change(obj,True)
        elif kind=='driver':
            row,clips = obj
            self.change(row,False,clips=clips)
        else:
            m.require(i<len(self.drivers),'Select a driver in your list first.')
            name,base,parts = self.drivers[i]
            if kind=='png':
                image = m.portrait(io.BytesIO(obj))
                panel = self.dialog('Change picture for '+name)
                self.picture(panel,preview(image),'New picture')
                def apply():
                    self.change([name,base,parts[:6]+[image]],False,i)
                    panel.master.destroy()
                ttk.Button(panel,text='Use picture',command=apply).pack(side='left')
            elif kind=='clips':
                if messagebox.askyesno('Voice set','Replace all voice clips for '+name+'?'):
                    self.voices[i] = obj
                    self.refresh(i)
            else:
                self.voices_dialog(i,obj)

    def voices_dialog(self,i,files):
        panel = self.dialog('Add voices for '+self.drivers[i][0])
        names = list(files)
        suggested = m.assignments(names)
        if len(names)==1 and not suggested:
            suggested['select'] = names[0]
        ttk.Label(panel,text='Empty lines keep the old sound. Only the first 3 seconds play.').grid(row=0,columnspan=3,pady=8)
        choices = ['']+[f'{j+1}  {Path(n).name}' for j,n in enumerate(names)]
        boxes = []
        def clip(box):
            m.require(box.current()>0,'Choose a sound on this line.')
            return m.audio(files[names[box.current()-1]])
        for j,event in enumerate(m.EVENTS,1):
            ttk.Label(panel,text=event.title(),width=10).grid(row=j,column=0,sticky='w')
            box = combo(panel,choices,names.index(suggested[event])+1 if event in suggested else 0,width=40)
            box.grid(row=j,column=1)
            boxes.append(box)
            ttk.Button(panel,text='Listen',command=lambda b=box:play(clip(b)),padding=(4,1)).grid(row=j,column=2,padx=5)
        def apply():
            m.require(any(box.current()>0 for box in boxes),'Choose at least one clip.')
            voices = self.voices.copy()
            voices[i] = [clip(b) if b.current()>0 else self.voices[i][j] for j,b in enumerate(boxes)]
            m.pack(self.drivers,self.karts,voices)
            self.voices = voices
            self.refresh(i)
            panel.master.destroy()
        ttk.Button(panel,text='Apply sounds',command=apply,style='Go.TButton').grid(row=13,columnspan=3,pady=7)

    def write(self,target,raw):
        m.require(target.name.lower() not in m.NAMES,'Use a new name such as Custom.mkpack.')
        if target==self.path:
            previous = self.original
        elif target.exists():
            m.require(target.stat().st_size<=24*m.MB,'Existing file too large.')
            previous = target.read_bytes()
            if not messagebox.askyesno('Replace collection?',f'Replace {target}?\nThe previous file will be backed up.'):
                return False
        else:
            previous = None
        m.save(target,raw,previous)
        if target==self.path:
            self.original = raw
        return True

    def save(self,as_new=False):
        raw = m.pack(self.drivers,self.karts,self.voices)
        target = self.path
        if not target or as_new:
            path = filedialog.asksaveasfilename(defaultextension='.mkpack',initialfile='Custom.mkpack',
                                              filetypes=[('MKDS collection','*.mkpack')])
            if not path:
                return
            target = Path(path)
        if self.write(target,raw):
            self.path,self.original = target,raw
            self.refresh(self.selection(),False)
            self.status.set('Saved   /   '+str(target))

    def install(self):
        raw = m.pack(self.drivers,self.karts,self.voices)
        path = filedialog.askdirectory(title='Choose your SD drive or a folder on your PC')
        if not path:
            return
        target = destination(Path(path))/'Custom.mkpack'
        if self.write(target,raw):
            if self.path is None or self.path==target:
                self.path,self.original = target,raw
                self.refresh(self.selection(),False)
            self.status.set('Installed   /   '+str(target)+('    Save to update your PC copy too.' if self.dirty else ''))


if __name__=='__main__':
    root = tk.Tk()
    app = Installer(root)
    if '--self-test' in sys.argv:
        root.withdraw()
        icon('A')
        assert 'OGG' in m.soundfile.available_formats()
        buf = io.BytesIO()
        with wave.open(buf,'wb') as sound:
            sound.setparams((1,2,16000,0,'NONE',''))
            sound.writeframes(b'\x00\x01'*128)
        assert len(m.audio(buf.getvalue()))==128
        root.destroy()
    else:
        root.mainloop()

