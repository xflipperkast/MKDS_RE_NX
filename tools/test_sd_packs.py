"""Compile the SD reader's actual C validation and test all three local packs."""
import ctypes
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib
import sys
from export_sd import NAMES

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)/'validate.so'
    subprocess.run(['cc','-shared','-fPIC','-x','c','-','-I',str(root/'port/platform/switch'),
                    '-o',str(path),'-lz'], input="""
#include "content_pack.h"
int check(const void *p, unsigned n, unsigned k) {return pack_valid(p,n,k);}
""",text=True,check=True)
    check = ctypes.CDLL(str(path)).check
    check.argtypes = [ctypes.c_char_p,ctypes.c_uint,ctypes.c_uint]
    binary = Path(sys.argv[1]).read_bytes() if len(sys.argv)>1 else None
    for kind,name in enumerate(NAMES):
        directory = Path(sys.argv[2]) if len(sys.argv)>2 else root/'build/Custom'
        data = (directory/name).read_bytes()
        assert check(data,len(data),kind), name
        assert not check(data,len(data)-1,kind)
        assert not check(data,len(data),(kind+1)%3)
        broken = bytearray(data)
        broken[-1] ^= 1
        assert not check(bytes(broken),len(data),kind)
        broken = bytearray(data)
        struct.pack_into('<I',broken,16+[20,20,0][kind],0xffffffff)
        struct.pack_into('<I',broken,12,zlib.crc32(broken[16:]))
        assert not check(bytes(broken),len(data),kind)
        if binary:
            assert name.encode() in binary and binary[16:20]==b'NRO0'
            off = 16+[18*48,8*20,18*12*8][kind]
            assert data[off:] not in binary
        print(name, 'passed')

