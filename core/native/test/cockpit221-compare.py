#!/usr/bin/env python3
"""Offline visual evidence for the 2.22 layout; does not assert pixel identity of different renderers.
Usage: cockpit221-compare.py <P32> <cockpit221 output directory>
Vergleicht das Bild der App (reference-<f>-<d|h>.ppm aus cockpit221.sh) mit der Layoutplatte 2.22, die
core/tools/cockpit222_platten.py aus den P3.2-Platten baut: Auf deckenden Plattenpunkten ausserhalb der Felder mit
laufenden Werten muss das Bild die Platte unveraendert zeigen. Fenster (Welt, Karte) und Wertefelder sind ausgenommen.
"""
from pathlib import Path
from PIL import Image,ImageChops,ImageStat,ImageDraw
import sys
ref,out=map(Path,sys.argv[1:])
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'tools'))
import cockpit222_platten
plates,layout=cockpit222_platten.platten(ref)
rows=['| Variante | Mittlere RGB-Abweichung auf ruhender Platte | Maximum | geprüfte Bildpunkte |','|---|---:|---:|---:|']
ok=True
for i,(name,plate) in enumerate(plates):
    f,key=i//2,'dh'[i%2]; L=layout[f]
    actual=Image.open(out/f'reference-{f}-{key}.ppm').convert('RGB')
    mask=plate.getchannel('A').point(lambda a:255 if a==255 else 0); d=ImageDraw.Draw(mask)
    def weg(x0,y0,x1,y1): d.rectangle((int(x0)-3,int(y0)-3,int(x1)+3,int(y1)+3),fill=0)
    for r in ('view','map','tank','tape','hist','accel'): x,y,w,h=L[r][:4]; weg(x,y,x+w,y+h)
    x,y,w,h=L['rpm'][:4]; weg(x-4,y-8,x+w+8,y+h+8)
    sx,sy,sw=L['speed'][:3]; weg(sx-sw/2-30,sy-150,sx+sw/2+30,sy+40)            # Tempo samt Akzent
    gx,gy=L['gear']; weg(gx-60,gy-75,gx+70,gy+25)                               # Gangfeld
    weg(L['rpmv'][0]-(L['rpmv'][2] if L['rpmv'][3]==2 else 0)-6,L['rpmv'][1]-48,L['rpmv'][0]+(0 if L['rpmv'][3]==2 else L['rpmv'][2])+6,L['rpmv'][1]+10)
    weg(L['fuel'][0]-L['fuel'][2]-6,L['fuel'][1]-48,L['fuel'][0]+6,L['fuel'][1]+10)
    weg(L['clock'][0]-4,L['clock'][1]-40,L['clock'][0]+110,L['clock'][1]+10); weg(L['temp'][0]-4,L['temp'][1]-40,L['temp'][0]+L['temp'][2]+8,L['temp'][1]+10)
    weg(L['volt'][0]-40,10,1280,76)                                              # Statusfeld
    weg(0,685,1280,720)                                                          # Quellenzeile
    if f==0: weg(0,80,310,275)                                                   # Violett: Blitz und Glanz am Tempostern
    if f==2: weg(0,76,330,320)                                                   # Flutlicht: rote Kante mit Akzent
    diff=ImageChops.difference(actual,plate.convert('RGB'))
    diff.point(lambda v:min(255,v*4)).save(out/f'differenz-{name}.png'); actual.save(out/f'reference-{name}.png')
    stat=ImageStat.Stat(diff,mask); mean=sum(stat.mean)/3
    extrema=ImageChops.multiply(diff,Image.merge('RGB',(mask,mask,mask))).getextrema(); mx=max(v[1] for v in extrema)
    n=sum(1 for v in mask.getdata() if v)
    rows.append(f'| {name} | {mean:.3f} | {mx} | {n} |')
    ok=ok and mean<0.5 and n>200000
rows+=['','Geprüft sind deckende Plattenpunkte ohne Fenster und Wertefelder. Die Differenzbilder zeigen das ganze Bild mit vierfacher Verstärkung; Welt, Karte und Werte weichen dort erwartungsgemäß ab. Das ist kein Bildvergleich gegen eine Vorlage von Astra: Für das Layout 2.22 gibt es keine.']
(out/'Bildvergleich.md').write_text('\n'.join(rows)+'\n')
print('\n'.join(rows))
sys.exit(0 if ok else 1)
