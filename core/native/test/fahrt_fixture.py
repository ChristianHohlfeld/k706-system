#!/usr/bin/env python3
"""Synthetic geometry at the mathematical origin; no downloaded map data."""
import hashlib
import json
from pathlib import Path
import sys
import zlib
root=Path(__file__).resolve().parents[3]
out=Path(sys.argv[1])
for name,info in json.loads((root/'core/fahrt-assets/index.json').read_text()).items():
    data=zlib.decompress(b''.join((root/'core/fahrt-assets'/p).read_bytes() for p in info['parts']))
    assert hashlib.sha256(data).hexdigest()==info['sha256']
    f=out/'assets'/name;f.parent.mkdir(parents=True,exist_ok=True);f.write_bytes(data)
def var(n):
    b=bytearray()
    while n>127:b.append((n&127)|128);n>>=7
    return bytes(b)+bytes([n])
def field(n,b):return var((n<<3)|2)+var(len(b))+b
def zig(n):return (n<<1)^(n>>31)
def building(x,y,w,h,ident):
    pts=[(x,y),(x+w,y),(x+w,y+h),(x,y+h)]
    cmd=[9,zig(x),zig(y),26]
    for (a,b),(c,d) in zip(pts,pts[1:]):cmd.extend([zig(c-a),zig(d-b)])
    cmd.append(15)
    return var(8)+var(ident)+field(2,b'\0\0')+var(24)+var(3)+field(4,b''.join(var(n) for n in cmd))
for tx in range(8190,8194):
    for ty in range(8189,8194):
        data=b'\0'
        if ty==8191 and tx in (8191,8192):
            x=4020 if tx==8191 else 28
            layer=field(1,b'building')+b''.join(field(2,building(x,4096-100-i*95,48,60,i+1)) for i in range(3))
            layer+=field(3,b'render_height')+field(4,var(32)+var(18))+var(40)+var(4096)+var(120)+var(2)
            data=field(3,layer)
        path=out/'cache/omt/14'/str(tx)/(str(ty)+'.mvt');path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)
