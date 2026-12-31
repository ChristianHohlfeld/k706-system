#!/usr/bin/env python3
"""Verify lossless source payloads independently of the generator, offline.
2.22: Die Platten sind die aus den P3.2-Platten gebauten Layoutplatten (core/tools/cockpit222_platten.py). Mit dem
P3.2-Ordner als Argument werden sie neu gebaut und Bildpunkt fuer Bildpunkt verglichen (gleiche Pillow-Version noetig)."""
from pathlib import Path
import base64, hashlib, json, re, sys, zlib
root=Path(__file__).resolve().parents[3]
manifest=json.loads((root/'core/tools/cockpit222-assets.json').read_text())
for i,(name,meta) in enumerate(manifest.items()):
    p=root/f'core/native/src/astra_blob_{i}.cpp'; s=p.read_text()
    if 'extern const char astraData' in s:
        names=re.findall(r'extern const char (astraData[0-9_]+)\[\];',s)
        text=''.join(''.join(re.findall(r'"([A-Za-z0-9+/=]+)"',(p.parent/(n.replace('astraData','astra_data_')+'.cpp')).read_text())) for n in names)
    else:
        text=''.join(re.findall(r'"([A-Za-z0-9+/=]+)"',s))
    packed=base64.b64decode(text);raw=zlib.decompress(packed)
    assert len(raw)==meta['width']*meta['height']*4,name
    assert hashlib.sha256(raw).hexdigest()==meta['rgba_sha256'],name
    js=''.join(re.findall(r'return "([A-Za-z0-9+/=]+)"',(root/f'core/src/local/k706/guard/AstraData{i}_{j}.java').read_text())[0] for j in range((len(text)+47999)//48000))
    assert js==text, name+' Java/native payload'
    if len(sys.argv)>1 and i<6:
        if i==0:
            sys.path.insert(0,str(root/'core/tools')); import cockpit222_platten
            neu=dict(cockpit222_platten.platten(sys.argv[1])[0])
        assert neu[name].convert('RGBA').tobytes()==raw,name+' weicht von der neu gebauten Platte ab'
    print(name,meta['width'],meta['height'],'RGBA sha256',meta['rgba_sha256'],'OK')
for pattern in ['core/native/src/astra*','core/src/local/k706/guard/Astra*']:
    for p in root.glob(pattern): assert p.stat().st_size<=300000,p.name
print('OK: nine images, six layout plates 2.22, equal Java/native bytes, size limits')
