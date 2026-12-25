"""Exercise the Switch patch decoder and NitroFS merge on small synthetic ROMs.

Run with the path to a host shared library built from switch/mods.c and switch/vcdiff.c
using cc -shared -fPIC and linking liblzma and zlib.
"""

import ctypes
import lzma
from pathlib import Path
import struct
import sys
import tempfile
import zlib

LoadRom = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_uint32))


def make_rom(patched, ctgp=False, logo=None):
    rom = bytearray(0x4101)
    rom[0x0C:0x10] = b"AMCP"
    struct.pack_into("<I", rom, 0x20, 0x100)
    struct.pack_into("<I", rom, 0x2C, 4)
    rom[0x100:0x104] = b"hack" if patched else b"base"
    names = (b"new", b"audio.sdat") if patched else (b"audio.sdat", b"kept")
    if ctgp:
        names = (b"buildinfo.txt", b"audio.sdat")
    root = b"".join(bytes([len(name)]) + name for name in names) + b"\x86course\x01\xf0\0"
    entry = b"\x09Logo.carc\0" if logo is not None else b"\x05track\0"
    fnt = struct.pack("<IHHIHH", 16, 0, 2, 16 + len(root), 2, 0xF000) + root + entry
    struct.pack_into("<IIII", rom, 0x40, 0x200, len(fnt), 0x300, 24)
    rom[0x200:0x200 + len(fnt)] = fnt
    files = (b"added", b"mod sound", b"new track") if patched else (b"base sound", b"keep", b"old track")
    for file_id, data in enumerate(files):
        if file_id == 2 and logo is not None:
            data = logo
        begin = 0x4000 + file_id * 32
        if ctgp and file_id == 0:
            begin = 0x4080
            data = b"commit ee789393d8113c57069f4c70a7676e1f6bf1694c\n"
        struct.pack_into("<II", rom, 0x300 + file_id * 8, begin, begin + len(data))
        rom[begin:begin + len(data)] = data
    return bytes(rom)


def number(value):
    bits = [value & 127]
    while value >= 128:
        value >>= 7
        bits.append(128 | (value & 127))
    return bytes(reversed(bits))


def window(flags, segment_size, target, data, instructions, addresses, compressed=False):
    if compressed:
        data = number(len(data)) + lzma.compress(data)
    sections = (data, instructions, addresses)
    delta = (number(len(target)) + bytes([int(compressed)])
             + b"".join(number(len(section)) for section in sections)
             + struct.pack(">I", zlib.adler32(target)) + b"".join(sections))
    return bytes([flags | 4]) + number(segment_size) + b"\0" + number(len(delta)) + delta


def test(prepare, directory):
    base, mod = make_rom(False), make_rom(True)
    (directory / "Mods").mkdir()
    (directory / "mkds.nds").write_bytes(base)
    patch = directory / "Mods" / "Test.XDELTA"
    game = directory / "Mods" / ".game.nds.cache"
    metadata = directory / "Mods" / ".game.meta"
    ctgp = ctypes.c_bool()
    hit = ctypes.c_bool()

    @LoadRom
    def load_rom(path, size):
        data = Path(path.decode()).read_bytes()
        load_rom.buffer = ctypes.create_string_buffer(data)
        size[0] = len(data)
        return ctypes.addressof(load_rom.buffer)

    def load():
        return prepare(bytes(directory), patch.name.encode(), load_rom, ctypes.byref(ctgp), ctypes.byref(hit),
                       ctypes.byref(ctypes.c_bool()))

    for compressed in (False, True):
        # COPY from the base, then ADD. Next window uses a combined ADD/COPY from the previous target.
        delta = (b"\xd6\xc3\xc4\0" + (b"\x05\x02" if compressed else b"\x04") + b"\x03app"
                 + window(1, 16, mod, mod[16:], b"\x13\x10\x01" + number(len(mod) - 16), b"\0", compressed)
                 + window(2, 4, b"!" + mod[:4], b"!", b"\xa3", b"\0", compressed))
        patch.write_bytes(delta)
        error = load()
        assert error is None, error
        assert not ctgp.value and not hit.value
        merged = game.read_bytes()
        assert merged[0x100:0x104] == b"base"
        assert merged[0x200:0x230] == base[0x200:0x230]
        for file_id, contents in enumerate((b"base sound", b"keep", b"new track")):
            begin, end = struct.unpack_from("<II", merged, 0x300 + 8 * file_id)
            assert merged[begin:end] == contents
        assert (directory / "mkds.nds").read_bytes() == base
        assert load() is None and hit.value and not ctgp.value
        assert game.read_bytes() == merged
    # A CTGP cache hit must restore the mod-specific features and intact trailer.
    mod = make_rom(True, ctgp=True)
    delta = (b"\xd6\xc3\xc4\0\0" +
             window(1, 16, mod, mod[16:], b"\x13\x10\x01" + number(len(mod) - 16), b"\0"))
    patch.write_bytes(delta)
    assert load() is None and not hit.value and ctgp.value
    merged = game.read_bytes()
    assert struct.unpack_from("<III", merged, len(merged) - 12) == (0x50475443, len(merged) - len(mod) - 12, len(mod))
    ctgp.value = False
    assert load() is None and hit.value and ctgp.value
    for file in (game, metadata):
        contents = file.read_bytes()
        for damaged in (contents[:-1], bytes([contents[0] ^ 1]) + contents[1:]):
            file.write_bytes(damaged)
            assert load() is None and not hit.value and ctgp.value
            assert game.read_bytes() == merged
    patch.unlink()
    assert load() and not hit.value
    patch.write_bytes(delta)
    assert load() is None and hit.value
    patch.write_bytes(delta[:-1] + b"\x01")
    assert load() and not hit.value
    patch.write_bytes(delta)
    assert load() is None and not hit.value
    patch.write_bytes(delta[:-1])
    assert load() and not hit.value
    assert not game.exists()
    patch.write_bytes(delta)
    assert load() is None and not hit.value
    (directory / "mkds.nds").write_bytes(b"X" + base[1:])
    assert b"checksum" in load() and not hit.value
    assert not game.exists()
    assert not (directory / "Mods" / ".patch.nds.tmp").exists()

    (directory / "mkds.nds").write_bytes(make_rom(False, logo=b"original"))
    for logo in (b"\x10\x20\0\0\0NARC", b"unreadable", b"\x10\x20\0\0\0junk", b""):
        mod = make_rom(True, logo=logo)
        patch.write_bytes(b"\xd6\xc3\xc4\0\0" + window(1, 16, mod, mod[16:],
                          b"\x13\x10\x01" + number(len(mod) - 16), b"\0"))
        error = load()
        if logo.endswith(b"NARC"):
            assert error is None and load() is None and hit.value
        else:
            assert b"Logo.carc" in error and not game.exists() and not metadata.exists()


if __name__ == "__main__":
    prepare = ctypes.CDLL(sys.argv[1]).switch_mod_prepare
    prepare.argtypes = [ctypes.c_char_p, ctypes.c_char_p, LoadRom] + [ctypes.POINTER(ctypes.c_bool)] * 3
    prepare.restype = ctypes.c_char_p
    with tempfile.TemporaryDirectory() as work:
        test(prepare, Path(work))
    print("Switch mod tests passed")
