"""Windows integration checks using the optional local mod fixtures."""
from pathlib import Path
import sys
import tempfile
from unittest.mock import patch
from mod_installer import Installer, destination, tk, m, ttk

root = tk.Tk()
root.withdraw()
app = Installer(root)
errors = []
root.report_callback_exception = lambda t,v,tb: errors.append(v)


def click(label):
    def walk(widget):
        for w in widget.winfo_children():
            if isinstance(w,ttk.Button) and w.cget('text')==label:
                w.invoke()
                return True
            if walk(w):
                return True
    win = root.grab_current()
    assert win and walk(win),label
    assert not errors,errors


with tempfile.TemporaryDirectory() as tmp:
    sd = destination(Path(tmp))
    path = sd/'Custom.mkpack'
    mods = Path('Custom Stuff')
    bob = mods/'bob-omb.zip'
    app.import_file(bob)
    click('Add')
    expected = m.legacy(Path('build/Custom'))[0][17]
    assert app.drivers[0][:2]==expected[:2]
    assert app.drivers[0][2][:6]==expected[2][:6]
    raw = m.pack(app.drivers,app.karts,app.voices)
    assert m.unpack(raw)[0]==app.drivers
    if len(sys.argv)>1:
        Path(sys.argv[1],'bob.mkpack').write_bytes(raw)
    mixed = m.read_files(bob)
    mixed['Bob-omb/BobOmb_drive.nsbca'] = mixed['Bob-omb/BobOmb.nsbca']
    assert not m.groups(mixed)
    app.replace(([],[],[]),None,None)
    app.import_file(mods/'Monty Mole.zip')
    click('Add')
    assert len(app.drivers)==1 and app.drivers[0][:2]==['Monty Mole',2]
    with patch('mod_installer.filedialog.askdirectory',return_value=tmp):
        app.install()
    assert list(sd.iterdir())==[path]
    app.import_file(mods/'Rosalina.zip')
    click('Add')
    assert app.drivers[1][:2]==['Rosalina',10]
    app.import_file(next(mods.glob('Wii - *zip')))
    click('Apply sounds')
    sounds = app.voices[1]
    assert all(sounds) and not any(app.voices[0])
    app.import_file(Path('tools/kart_skins.zip'))
    click('Continue')
    click('Add')
    assert len(app.karts)==1
    app.save()
    assert list((sd/'Backups').glob('*/Custom.mkpack'))
    app.load(path)
    if len(sys.argv)>1:
        Path(sys.argv[1],'small.mkpack').write_bytes(path.read_bytes())
    with patch('mod_installer.messagebox.askyesno',return_value=True):
        app.remove(0)
    app.save()
    app.load(path)
    assert app.voices==[sounds] and app.drivers[0][0]=='Rosalina'
    bad = bytearray(path.read_bytes())
    bad[-1] ^= 1
    try:
        m.save(path,bad,path.read_bytes())
        raise AssertionError('Accepted broken collection')
    except ValueError:
        assert path.read_bytes()==app.original
    app.load(Path('build/Custom/characters.mkpack'))
    assert len(app.drivers)==18 and len(app.karts)==7
    for i in range(25):
        app.refresh(i,False)
    for i in range(42):
        app.change(['Test '+str(i),i%12,app.drivers[0][2]],False)
    packed = m.pack(app.drivers,app.karts,app.voices)
    assert m.unpack(packed)==(app.drivers,app.karts,app.voices)
    if len(sys.argv)>1:
        Path(sys.argv[1],'large.mkpack').write_bytes(packed)
        Path(sys.argv[1],'kart.mkpack').write_bytes(m.pack([],app.karts[:1],[]))
    try:
        app.change(app.drivers[0],False)
        raise AssertionError('Accepted driver 61')
    except ValueError:
        assert len(app.drivers)==60
root.destroy()
print('Editor checks passed')
