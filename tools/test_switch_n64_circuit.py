"""Test a local N64 Circuit v1.51 or Second Circuit 0.1.6A patch against an EU dump."""
from pathlib import Path
import ctypes
import shutil
import sys
import tempfile
import zlib
from test_switch_mods import LoadRom

if len(sys.argv) != 4:
    raise SystemExit("Usage: test_switch_n64_circuit.py ./mods.so mkds.nds circuit.xdelta")

prepare = ctypes.CDLL(sys.argv[1]).switch_mod_prepare
prepare.argtypes = [ctypes.c_char_p, ctypes.c_char_p, LoadRom] + [ctypes.POINTER(ctypes.c_bool)] * 3
prepare.restype = ctypes.c_char_p

@LoadRom
def load(path, size):
    data = Path(path.decode()).read_bytes()
    load.buf = ctypes.create_string_buffer(data)
    size[0] = len(data)
    return ctypes.addressof(load.buf)

with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    (root / "Mods").mkdir()
    shutil.copyfile(sys.argv[2], root / "mkds.nds")
    patch = root / "Mods" / "renamed.xdelta"
    shutil.copyfile(sys.argv[3], patch)
    # Verified against the patch assets with the EU sound bank retained.
    references = {
        0x19393CCC: ("N64 Circuit", 40127509, 0x3D3C8580),
        0x766CAAD2: ("Second Circuit", 47728800, 0x222F6571),
    }
    name, length, checksum = references[zlib.crc32(patch.read_bytes())]
    ctgp, hit, n64 = ctypes.c_bool(), ctypes.c_bool(), ctypes.c_bool()
    def run():
        return prepare(bytes(root), patch.name.encode(), load, ctypes.byref(ctgp), ctypes.byref(hit), ctypes.byref(n64))
    for expected in [False, True]:
        n64.value = False
        err = run()
        assert n64.value == (name == "N64 Circuit")
        assert not err, err
        assert hit.value == expected and not ctgp.value
        merged = load.buf.raw[:-1]
        assert merged[12:16] == b"AMCP"
        assert len(merged) == length and zlib.crc32(merged) == checksum
    with patch.open("r+b") as file:
        file.seek(-1, 2)
        last = file.read(1)[0]
        file.seek(-1, 2)
        file.write(bytes([last ^ 1]))
    assert run()
    assert not hit.value and not n64.value
    print(name, "conversion and cache checks passed")
