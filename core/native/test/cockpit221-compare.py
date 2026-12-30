#!/usr/bin/env python3
"""Offline visual evidence; does not assert pixel identity of different renderers.
Usage: cockpit221-compare.py <P32> <cockpit221 output directory>
"""
from pathlib import Path
from PIL import Image,ImageChops,ImageStat,ImageDraw
import sys
ref,out=map(Path,sys.argv[1:]); rows=['| Variante | Mittlere RGB-Abweichung auf deckender Platte | Maximum |','|---|---:|---:|']
positions=['| Variante | Feld | Referenz-BBox (Panelpixel) | App-BBox (Panelpixel) | Größte Kantenabweichung (logische px) |', '|---|---|---|---|---:|']
# Fixed instrument regions, independent of the app glyph metrics. Compare only
# changes from the opaque original plate; the synthetic world cannot enter this
# measurement. Thresholding bounds is evidence, not a subpixel conformance proof.
regions=[
 {'Tempo':(30,25,270,141),'Gang':(210,133,271,184),'Drehzahl':(35,308,147,354),'Tankwert':(866,360,985,408),'Uhr':(395,22,510,58),'Temperatur':(574,22,686,58)},
 {'Tempo':(15,57,230,178),'Gang':(235,105,291,157),'Drehzahl':(379,363,509,406),'Tankwert':(874,362,1001,407),'Uhr':(48,18,162,48),'Temperatur':(189,18,297,48)},
 {'Tempo':(12,10,258,128),'Gang':(267,89,321,140),'Drehzahl':(407,10,532,49),'Tankwert':(717,52,786,81),'Uhr':(695,9,828,48),'Temperatur':(879,10,1004,48)}]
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
  base=plate.convert('RGB')
  for field,box in regions[f].items():
   box=tuple(round(q*1.25) for q in box)
   def bounds(im):
    channels=ImageChops.difference(im,base).split()
    delta=ImageChops.lighter(ImageChops.lighter(channels[0],channels[1]),channels[2])
    delta=ImageChops.multiply(delta.point(lambda x:255 if x>24 else 0),plate.getchannel('A').point(lambda a:255 if a==255 else 0))
    b=delta.crop(box).getbbox()
    return tuple(v+box[i%2] for i,v in enumerate(b)) if b else None
   want,got=bounds(target),bounds(actual)
   error=f'{max(abs(a-b) for a,b in zip(want,got))/1.25:.2f}' if want and got else 'nicht messbar'
   positions.append(f'| {name} {mode} | {field} | {want} | {got} | {error} |')
# Background invariance at opaque plate pixels, excluding only changing dynamic areas.
rows += ['','Die Tabelle umfasst deckende Plattenpixel inklusive Instrumenten. Welt, transparente Schatten und Karte werden damit nicht abgenommen. Die Differenzbilder zeigen das ganze Bild mit vierfacher Verstärkung; große Welt-/Kartenunterschiede sind wegen der neutralen Testfläche erwartet. Die Referenzwerte sind 54 km/h, Gang 4, 2.380 U/min, 41 L, 06:27 und 6,5 °C. Keine Behauptung einer vollständigen ≤1-Pixel-Abnahme.']
rows += ['',*positions,'','BBox: pro Feld abweichende Pixel gegenüber der unveränderten deckenden Platte, RGB-Schwelle 24/255. Antialiasing und Effekte beeinflussen diese Grenzen. Ein kleiner BBox-Fehler beweist deshalb keine Pixelgleichheit; größere Fehler müssen geprüft werden.']
(out/'Bildvergleich.md').write_text('\n'.join(rows)+'\n')
print('\n'.join(rows))
