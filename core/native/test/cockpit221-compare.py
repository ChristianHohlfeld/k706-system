#!/usr/bin/env python3
"""Offline visual evidence; does not assert pixel identity of different renderers.
Usage: cockpit221-compare.py <P32> <cockpit221 output directory>
"""
from pathlib import Path
from PIL import Image,ImageChops,ImageStat,ImageDraw
import sys
ref,out=map(Path,sys.argv[1:]); rows=['| Variante | Mittlere RGB-Abweichung auf deckender Platte | Maximum |','|---|---:|---:|']
for f,name in enumerate(['Violett','Vektor','Flutlicht']):
 for mode,key in [('Dunkel','d'),('Hell','h')]:
  actual=Image.open(out/f'reference-{f}-{key}.ppm').convert('RGB')
  target=Image.open(ref/'Panel'/f'{name}-{mode}-1280.png').convert('RGB')
  plate=Image.open(ref/'Assets'/f'{name}-{mode}.png').convert('RGBA')
  mask=plate.getchannel('A').point(lambda a:255 if a==255 else 0)
  # The atlas test supplies no data attribution and no true map bearing.
  draw=ImageDraw.Draw(mask);draw.rectangle((0,685,1280,720),fill=0)
  if f==1:draw.rectangle((715,0,955,53),fill=0)
  diff=ImageChops.difference(actual,target)
  diff.point(lambda x:min(255,x*4)).save(out/f'difference-{name}-{mode}.png')
  stat=ImageStat.Stat(diff,mask)
  extrema=ImageChops.multiply(diff,Image.merge('RGB',(mask,mask,mask))).getextrema()
  rows.append(f'| {name} {mode} | {sum(stat.mean)/3:.3f} | {max(v[1] for v in extrema)} |')
  actual.save(out/f'reference-{name}-{mode}.png')
# Background invariance at opaque plate pixels, excluding only changing dynamic areas.
rows += ['','Die Tabelle umfasst deckende Plattenpixel inklusive Instrumenten. Welt, transparente Schatten und Karte werden damit nicht abgenommen. Die Differenzbilder zeigen das ganze Bild mit vierfacher Verstärkung; große Welt-/Kartenunterschiede sind wegen der neutralen Testfläche erwartet. Die Referenzwerte sind 54 km/h, Gang 4, 2.380 U/min, 41 L, 06:27 und 6,5 °C. Keine Behauptung einer vollständigen ≤1-Pixel-Abnahme.']
(out/'Bildvergleich.md').write_text('\n'.join(rows)+'\n')
print('\n'.join(rows))
