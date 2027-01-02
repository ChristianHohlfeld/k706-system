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
# Kreuzungen fuer die Pruefung auf Aussetzer (fahrt_test Teile 6 bis 8), frei erfunden: eine Strasse nach Norden, daneben eine zweite
# gleicher Klasse, die sie ueberlappt, und Querstrassen mit und ohne gemeinsamen Punkt. Der Ort (0, 0) ist eine Ecke des
# Ursprungsrasters der Engine: dort sind die Koordinaten am groessten (rund 4 km je Achse).
def road(pts,cls,ident):
    cmd=[9,zig(pts[0][0]),zig(pts[0][1]),((len(pts)-1)<<3)|2]
    for (a,b),(c,d) in zip(pts,pts[1:]):cmd.extend([zig(c-a),zig(d-b)])
    return var(8)+var(ident)+field(2,var(0)+var(cls))+var(24)+var(2)+field(4,b''.join(var(n) for n in cmd))
ROADS=[([(100,y) for y in range(4090,3000,-90)],0),([(106,4090),(105,3700),(106,3300)],0)]
for i in range(20):
    y=4050-i*42
    ROADS.append(([(40,y+(i*7)%19),(180,y-(i*5)%17)],(0,0,1,0,2)[i%5]))
    if i%3==0:ROADS.append(([(100,4090-90*(i//3)),(170,4090-90*(i//3)+12)],0))
for tx in range(8190,8194):
    for ty in range(8189,8194):
        data=b'\0'
        if (tx,ty)==(8192,8191):
            layer=field(1,b'transportation')+b''.join(field(2,road(p,c,i+1)) for i,(p,c) in enumerate(ROADS))
            layer+=field(3,b'class')+b''.join(field(4,field(1,c)) for c in (b'minor',b'tertiary',b'service'))+var(40)+var(4096)+var(120)+var(2)
            data=field(3,layer)
        path=out/'kreuzung/omt/14'/str(tx)/(str(ty)+'.mvt');path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)
# 2.22.6 Markierung (fahrt_test Teile 6 bis 8): dieselbe gerade Strasse nach Norden, einmal breit (Hauptstrasse), einmal schmal (Zufahrt).
for name,klasse in (('breit',b'secondary'),('schmal',b'service')):
    for tx in range(8190,8194):
        for ty in range(8189,8194):
            data=b'\0'
            if (tx,ty)==(8192,8191):
                layer=field(1,b'transportation')+field(2,road([(100,y) for y in range(4090,3000,-90)],0,1))+field(3,b'class')+field(4,field(1,klasse))+var(40)+var(4096)+var(120)+var(2)
                data=field(3,layer)
            path=out/name/'omt/14'/str(tx)/(str(ty)+'.mvt');path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)
