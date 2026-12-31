#!/usr/bin/env python3
"""2.22: Platten mit der 3D-Fahrt als Fenster in der Bildmitte und den Anzeigen ringsum.

Baut aus den gelieferten P3.2-Platten (Assets/<Thema>-<Modus>.png) je Thema und Modus eine neue Platte 1280 x 720:
Stern/Block, Drehzahl-, Tank- und App-Felder stammen aus den Originalen, neue Felder (Uhr/Temperatur, Kurs, Status,
Verlauf, Beschleunigung, Fensterrahmen) sind im Stil des Themas gezeichnet. Das Raster ist fuer alle Themen gleich:
3D-Fenster in der Mitte, Karte rechts, Tempo links, Leiste darunter, Apps unten.
Wird von cockpit222-assets.py aufgerufen; einzeln: python3 cockpit222_platten.py <P32> <Ausgabeordner> (schreibt PNG).
Kein Netz. Masse in Panelpixeln (1280 x 720); die App rechnet in 1024 x 576 (Faktor 1,25).
"""
from pathlib import Path
import json, sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter, ImageChops

S = 3   # Ueberabtastung der gezeichneten Teile
W, H = 1280, 720
VIEW = (320, 85, 640, 360)          # 3D-Fenster Violett/Flutlicht: genau die Zielgroesse der Engine (640 x 360)
VIEW_V = (320, 85, 640, 317)        # Vektor: 436 x 216 der Engine, 1,468-fach
MAP = (972, 85, 296, 360)
MAP_V = (972, 85, 296, 317)

# Layout je Thema in Panelpixeln; cockpit222-assets.py schreibt daraus die Tabellen fuer C++ und Java.
LAYOUT = [
    dict(name='Violett', view=VIEW, fbo=(640, 360), map=MAP,
         speed=(142, 208, 156, 1), gear=(230, 249), dash=(220, 231, 20.5, 4.6, 1), speed_scale=0.74, speed_off=(8, 84),
         rpm=(178, 322.5, 91, 17.5, 9), rpmv=(38, 389, 128, 0), tank=(987, 520.5, 241, 29), fuel=(1231, 513, 132, 2),
         clock=(64, 53), temp=(190, 53, 104), tape=(352, 10, 576, 62), volt=(1022, 53), icons=((1150, 41), (1192, 41), (1232, 41)),
         hist=(40, 498, 236, 58), accel=(400, 508, 480, 22), apps=((20, 585, 299, 77.5), (332.5, 585, 299, 77.5), (645, 585, 299, 77.5), (957.5, 585, 299, 77.5)),
         settings=(974, 0, 306, 80)),
    dict(name='Vektor', view=VIEW_V, fbo=(436, 216), map=MAP_V,
         speed=(116, 250, 200, 1), gear=(262, 236), dash=(246, 207, 32, 6, 0), speed_scale=1, speed_off=(0, 0),
         rpm=(340, 468, 600, 14, 40), rpmv=(384, 454, 140, 0), tank=(984, 520, 272, 26), fuel=(1256, 496, 140, 2),
         clock=(64, 55), temp=(196, 55, 100), tape=(352, 8, 576, 62), volt=(1022, 55), icons=((1150, 41), (1192, 41), (1232, 41)),
         hist=(24, 448, 272, 106), accel=(340, 532, 600, 16), apps=((0, 576, 320, 109), (320, 576, 320, 109), (640, 576, 320, 109), (960, 576, 320, 109)),
         settings=(966, 0, 314, 80)),
    dict(name='Flutlicht', view=VIEW, fbo=(640, 360), map=MAP,
         speed=(124, 212, 232, 1), gear=(233, 277), dash=(218, 256, 30, 6, 1), speed_scale=1, speed_off=(0, 0),
         rpm=(14, 364, 286, 15, 32), rpmv=(300, 348, 150, 2), tank=(984, 518, 272, 21), fuel=(1256, 498, 110, 2),
         clock=(16, 54), temp=(196, 53, 104), tape=(352, 8, 576, 62), volt=(1022, 54), icons=((1150, 41), (1192, 41), (1232, 41)),
         hist=(16, 442, 284, 112), accel=(400, 512, 480, 20), apps=((16, 582, 300, 80), (328, 582, 300, 80), (640, 582, 300, 80), (952, 582, 300, 80)),
         settings=(972, 0, 308, 80)),
]


def rgb(h, a=255):
    h = h.lstrip('#'); return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), a)


def mix(a, b, t):
    return tuple(round(a[i] + (b[i] - a[i]) * t) for i in range(3)) + (255,)


def down(im):
    """Ueberabgetastete Ebene verkleinern, mit vormultipliziertem Alpha (keine dunklen Saeume)."""
    return im.convert('RGBa').resize((im.width // S, im.height // S), Image.Resampling.LANCZOS).convert('RGBA')


def vgrad(size, top, bot):
    w, h = size; g = Image.new('RGBA', (1, h))
    for y in range(h): g.putpixel((0, y), mix(top, bot, y / max(1, h - 1)))
    return g.resize((w, h))


class Zeichner:
    """Zeichnet in S-facher Aufloesung auf eine durchsichtige Ebene; Koordinaten in Panelpixeln."""
    def __init__(self, fonts):
        self.im = Image.new('RGBA', (W * S, H * S)); self.d = ImageDraw.Draw(self.im); self.fonts = fonts; self.cache = {}

    def poly(self, pts, fill):
        self.d.polygon([(x * S, y * S) for x, y in pts], fill=fill)

    def gradpoly(self, pts, top, bot):
        xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
        x0, y0, x1, y1 = int(min(xs) * S), int(min(ys) * S), int(max(xs) * S) + 1, int(max(ys) * S) + 1
        g = vgrad((x1 - x0, y1 - y0), top, bot); m = Image.new('L', g.size, 0)
        ImageDraw.Draw(m).polygon([(x * S - x0, y * S - y0) for x, y in pts], fill=255)
        self.im.paste(g, (x0, y0), m)

    def line(self, pts, fill, w):
        self.d.line([(x * S, y * S) for x, y in pts], fill=fill, width=max(1, round(w * S)), joint='curve')

    def rect(self, x0, y0, x1, y1, fill):
        self.d.rectangle((x0 * S, y0 * S, x1 * S - 1, y1 * S - 1), fill=fill)

    def rrect(self, x0, y0, x1, y1, r, fill):
        self.d.rounded_rectangle((x0 * S, y0 * S, x1 * S - 1, y1 * S - 1), radius=r * S, fill=fill)

    def font(self, name, px):
        k = (name, px)
        if k not in self.cache: self.cache[k] = ImageFont.truetype(str(self.fonts / name), round(px * S))
        return self.cache[k]

    def text(self, s, x, y, name, px, fill, anchor='ls', track=0):
        f = self.font(name, px)
        if not track: self.d.text((x * S, y * S), s, font=f, fill=fill, anchor=anchor); return
        w = sum(f.getlength(c) for c in s) + track * S * (len(s) - 1)
        xx = x * S - (w / 2 if anchor[0] == 'm' else w if anchor[0] == 'r' else 0)
        for c in s: self.d.text((xx, y * S), c, font=f, fill=fill, anchor='l' + anchor[1]); xx += f.getlength(c) + track * S

    def ende(self):
        return down(self.im)


def freistellen(im, bg=None, schwelle=0):
    """Symbol/Schrift von ruhigem Grund trennen (Differenzmaske je Zeile gegen den linken Randpunkt)."""
    im = im.convert('RGBA'); out = Image.new('RGBA', im.size); p = im.load(); o = out.load()
    for y in range(im.height):
        b = bg or p[0, y]
        for x in range(im.width):
            c = p[x, y]; d = max(abs(c[i] - b[i]) for i in range(3)); a = min(1.0, max(0, d - schwelle) / 84.0)
            if a <= 0.02: continue
            o[x, y] = tuple(max(0, min(255, round((c[i] - b[i] * (1 - a)) / a))) for i in range(3)) + (round(255 * a),)
    return out


def loch(im, r):
    """Fenster ausschneiden: dort zeigt die App Welt bzw. Karte."""
    x, y, w, h = r; im.paste((0, 0, 0, 0), (x, y, x + w, y + h))


def skala(z, x, y, w, h, tick, n=10):
    """Teilstriche des Beschleunigungsbalkens (je 1 m/s², Mitte = 0)."""
    for i in range(n + 1):
        xx = x + w * i / n
        z.line([(xx, y + h + 3), (xx, y + h + (9 if i == n // 2 else 6))], tick, 1.4 if i != n // 2 else 2.2)


# ---------------------------------------------------------------------------------------------------- Violett
def violett(src, hell, col, fonts, L):
    B = 'barlow-condensed/BarlowCondensed_700Bold_Italic.ttf'
    out = vgrad((W, H), rgb('#7b67e2') if hell else rgb('#2b1866'), rgb('#6551cd') if hell else rgb('#1c1049'))
    # Unterer Verlauf und Apps aus dem Original; die Zeilen ueber den Tasten ohne das alte Tankfeld.
    band = src.crop((0, 446, W, H)); col_g = src.crop((700, 446, 701, 576)).resize((W, 130)); band.paste(col_g, (0, 0))
    out.alpha_composite(band, (0, 446))
    top, bot = src.getpixel((520, 12)), src.getpixel((520, 90)); edge = src.getpixel((520, 99)); ink = rgb(col['ink'])
    sub = mix(ink, bot, .35); glanz = mix(top, (255, 255, 255, 255), .35) if not hell else rgb('#8c7bff')
    z = Zeichner(fonts)

    def feld(x0, y0, x1, y1):
        sl = (y1 - y0) * .187
        z.poly([(x0 + sl - 4, y0 - 3), (x1 + 4, y0 - 3), (x1 - sl + 3, y1 + 9), (x0 - 5, y1 + 9)], edge)
        z.gradpoly([(x0 + sl, y0), (x1, y0), (x1 - sl, y1), (x0, y1)], top, bot)
        z.line([(x0 + sl + 10, y0 + 5), (x1 - 12, y0 + 5)], glanz, 2)
    feld(12, 8, 306, 72); feld(318, 8, 962, 72); feld(974, 8, 1268, 72)
    feld(12, 458, 306, 566); feld(322, 458, 958, 566)
    z.line([(150, 22), (140, 60)], sub, 1.5)
    z.text('VERLAUF', 44, 486, B, 23, ink); z.text('30 s', 276, 486, B, 23, ink, 'rs')
    x, y, w, h = L['accel']
    z.text('BESCHLEUNIGUNG', 640, 492, B, 23, ink, 'ms'); z.text('BREMSEN', x, 492, B, 20, sub); z.text('GAS', x + w, 492, B, 20, sub, 'rs')
    z.rrect(x - 3, y - 3, x + w + 3, y + h + 3, 6, edge); z.rrect(x, y, x + w, y + h, 4, mix(bot, edge, .55)); skala(z, x, y, w, h, sub)
    for r in (L['view'], L['map']):                                 # Rahmen der Fenster
        x, y, w, h = r
        z.rrect(x - 7, y - 7, x + w + 7, y + h + 9, 6, edge); z.rrect(x - 3, y - 3, x + w + 3, y + h + 3, 3, rgb('#8c7bff'))
    out.alpha_composite(z.ende())
    # Originalteile: Tempostern (verkleinert), Drehzahl- und Tankfeld, Symbole
    k = L['speed_scale']; stern = src.crop((0, 0, 400, 253)).convert('RGBa').resize((round(400 * k), round(253 * k)), Image.Resampling.LANCZOS).convert('RGBA')
    out.alpha_composite(stern, L['speed_off'])
    out.alpha_composite(src.crop((20, 341, 322, 462)), (6, 296))
    tank = src.crop((958, 446, 1262, 568)); g = src.crop((700, 446, 701, 568)); tp = tank.load(); gp = g.load()
    for yy in range(tank.height):
        for xx in range(tank.width):
            if tp[xx, yy] == gp[0, yy]: tp[xx, yy] = (0, 0, 0, 0)
    out.alpha_composite(tank, (964, 454))
    out.alpha_composite(freistellen(src.crop((446, 30, 486, 72))), (22, 20))      # Uhr
    out.alpha_composite(freistellen(src.crop((676, 30, 712, 72))), (156, 20))     # Thermometer
    loch(out, L['view']); loch(out, L['map'])
    mx, my, mw, mh = L['map']
    n = src.crop((929, 40, 969, 80)); out.alpha_composite(n, (mx + 11, my + 11))
    e = src.crop((1186, 33, 1245, 92)); out.alpha_composite(e, (mx + mw - 65, my + 7))
    return out, dict(N=(mx + 31, my + 31), expand=(mx + mw - 35.5, my + 36.5))


# ---------------------------------------------------------------------------------------------------- Vektor
def vektor(src, hell, col, fonts, L):
    G = 'space-grotesk/SpaceGrotesk_700Bold.ttf'
    surf, ink, acc, rule = rgb(col['surface']), rgb(col['ink']), rgb(col['accent']), rgb(col['rule'])
    out = Image.new('RGBA', (W, H), surf); out.paste(src.crop((0, 576, W, H)), (0, 576))
    sub = mix(ink, surf, .35); z = Zeichner(fonts)
    z.line([(0, 78.5), (W, 78.5)], rule, 1.2); z.line([(24, 78), (70, 78)], acc, 3)
    for x in (314, 966): z.line([(x, 0), (x, 576)], rule, 1.2)
    z.text('km/h', 116, 292, G, 26, acc, 'ms', 1)
    gx, gy = L['gear']; z.rect(gx - 34, gy - 66, gx + 34, gy + 16, acc); z.text('GANG', gx, gy + 42, G, 16, ink, 'ms', 1.5)
    z.line([(24, 402.5), (296, 402.5)], rule, 1.2)
    z.text('VERLAUF', 24, 434, G, 16, ink, 'ls', 1.5); z.text('30 s', 296, 434, G, 16, sub, 'rs')
    z.line([(320, 414.5), (960, 414.5)], rule, 1.2); z.text('U/min', 530, 454, G, 21, ink)
    z.line([(320, 494.5), (960, 494.5)], rule, 1.2)
    x, y, w, h = L['accel']
    z.text('BESCHLEUNIGUNG', 640, 520, G, 16, ink, 'ms', 1.5); z.text('BREMSEN', x, 520, G, 15, sub, 'ls', 1); z.text('GAS', x + w, 520, G, 15, sub, 'rs', 1)
    z.rect(x, y, x + w, y + h, mix(surf, rule, .6)); skala(z, x, y, w, h, rule)
    z.line([(972, 414.5), (1268, 414.5)], rule, 1.2); z.text('TANK', 1030, 452, G, 20, ink, 'ls', 1.5)
    for r in (L['view'], L['map']):
        x, y, w, h = r; z.line([(x - 1, y - 1), (x + w + 1, y - 1), (x + w + 1, y + h + 1), (x - 1, y + h + 1), (x - 1, y - 1)], rule, 1.4)
    out.alpha_composite(z.ende())
    out.paste(src.crop((20, 26, 58, 62)), (20, 23)); out.paste(src.crop((198, 26, 234, 62)), (158, 23))                 # Uhr, Thermometer
    out.paste(src.crop((422, 468, 462, 506)), (336, 425)); out.paste(src.crop((972, 468, 1014, 506)), (982, 425))        # Drehzahl, Zapfsaeule
    loch(out, L['view']); loch(out, L['map'])
    z = Zeichner(fonts)
    x, y, w, h = L['view']
    for sx, sy in ((0, 0), (1, 0), (0, 1), (1, 1)):                 # Eckwinkel wie im Original
        cx, cy = x + 10 + sx * (w - 20), y + 10 + sy * (h - 20); dx, dy = (24 if not sx else -24), (20 if not sy else -20)
        z.line([(cx + dx, cy), (cx, cy), (cx, cy + dy)], rgb(col['onAccent'] if not hell else '#051811'), 5); z.line([(cx + dx, cy), (cx, cy), (cx, cy + dy)], acc, 2.4)
    mx, my, mw, mh = L['map']
    for sx, sy in ((0, 0), (1, 0), (0, 1), (1, 1)):
        cx, cy = mx + sx * mw, my + sy * mh; z.rect(cx - (0 if not sx else 22), cy - (0 if not sy else 3), cx + (22 if not sx else 0), cy + (3 if not sy else 0), acc)
        z.rect(cx - (0 if not sx else 3), cy - (0 if not sy else 22), cx + (3 if not sx else 0), cy + (22 if not sy else 0), acc)
    out.alpha_composite(z.ende())
    out.alpha_composite(src.crop((36, 306, 79, 349)), (mx + 10, my + 10)); out.alpha_composite(src.crop((305, 305, 355, 355)), (mx + mw - 60, my + 10))
    return out, dict(N=(mx + 31.5, my + 31.5), expand=(mx + mw - 35, my + 35))


# ---------------------------------------------------------------------------------------------------- Flutlicht
def flutlicht(src, hell, col, fonts, L):
    I, U = 'inter/Inter_700Bold_Italic.ttf', 'inter/Inter_700Bold.ttf'
    surf, ink, acc = rgb(col['surface']), rgb(col['ink']), rgb(col['accent']); rot = rgb('#ff4055'); sec = rgb(col['secondary'])
    out = vgrad((W, H), surf, mix(surf, sec, .45)); out.paste(src.crop((0, 685, W, H)), (0, 685))
    sub = mix(ink, surf, .38); linie = mix(surf, ink, .22); block = src.getpixel((100, 150)); z = Zeichner(fonts)
    z.line([(0, 78.5), (W, 78.5)], linie, 1.2); z.line([(12, 78), (112, 78)], acc, 3); z.line([(1168, 78), (1268, 78)], rot, 3)
    z.line([(150, 20), (136, 62)], linie, 1.5)
    # Tempoblock mit roter Kante
    pts = [(0, 86), (312, 86), (262, 296), (40, 296), (28, 308), (0, 308)]
    z.poly(pts, block)
    for i in range(-10, 40):                                        # feine Schraffur wie im Original
        z.line([(i * 12, 308), (i * 12 + 60, 86)], mix(block, ink, .035), 1)
    z.poly([(312, 86), (330, 86), (330, 320), (0, 320), (0, 308), (28, 308), (40, 296), (262, 296)], (0, 0, 0, 0))
    z.line([(315, 80), (264, 296), (41, 296), (29, 308), (-4, 308)], rot, 7)
    z.poly([(300, 76), (340, 76), (340, 86), (300, 86)], (0, 0, 0, 0)); z.poly([(-9, 300), (0, 300), (0, 316), (-9, 316)], (0, 0, 0, 0))
    z.text('km/h', 20, 280, I, 24, ink); z.text('GANG', 186, 280, I, 16, ink, 'rs', 1)
    gx, gy = L['gear']; z.gradpoly([(gx - 23, gy - 44), (gx + 43, gy - 44), (gx + 25, gy + 10), (gx - 41, gy + 10)], rgb('#ff3a52'), rgb('#b00f2f'))
    z.text('U/min', 14, 346, I, 22, acc)
    # Felder: Verlauf, Beschleunigung, Tank
    z.line([(14, 400.5), (300, 400.5)], linie, 1.2); z.line([(14, 400), (74, 400)], acc, 3)
    z.text('VERLAUF', 16, 428, I, 18, ink, 'ls', 1); z.text('30 s', 300, 428, I, 18, sub, 'rs')
    z.line([(322, 458.5), (958, 458.5)], linie, 1.2); z.line([(322, 458), (382, 458)], acc, 3)
    x, y, w, h = L['accel']
    z.text('BESCHLEUNIGUNG', 640, 494, I, 18, ink, 'ms', 1); z.text('BREMSEN', x, 494, I, 16, sub, 'ls', .5); z.text('GAS', x + w, 494, I, 16, sub, 'rs', .5)
    z.rect(x, y, x + w, y + h, mix(surf, ink, .12)); skala(z, x, y, w, h, sub)
    z.line([(972, 458.5), (1268, 458.5)], linie, 1.2); z.line([(972, 458), (1032, 458)], acc, 3); z.text('TANK', 1026, 498, I, 21, ink)
    for r in (L['view'], L['map']):
        x, y, w, h = r
        z.line([(x - 1.5, y - 1.5), (x + w + 1.5, y - 1.5), (x + w + 1.5, y + h + 1.5), (x - 1.5, y + h + 1.5), (x - 1.5, y - 1.5)], mix(acc, surf, .25), 2)
        z.line([(x - 2, y - 2.5), (x + w * .3, y - 2.5)], acc, 4); z.line([(x + 6, y + h + 2.5), (x + 96, y + h + 2.5)], rot, 5)
    # Apps: vier schraege Tasten in einer Reihe, Symbol und Schrift aus dem Original
    taste = src.getpixel((880, 560))
    for i, (x, y, w, h) in enumerate(L['apps']):
        z.poly([(x + 12, y), (x + w + 12, y), (x + w, y + h), (x, y + h)], taste)
        z.line([(x + 12, y), (x + w + 12, y), (x + w, y + h), (x, y + h), (x + 12, y)], mix(taste, ink, .22), 1.4)
        z.line([(x + 12, y), (x + 82, y)], rot if i == 2 else acc, 4)
        name = ('Browser', 'Grokbot', 'YouTube', 'Apps')[i]; tw = z.font(I, 30).getlength(name) / S
        tx = x + w / 2 + 6 + 22 - tw / 2; z.text(name, tx, y + h / 2 + 11, I, 30, ink)
        cx, cy, c = tx - 30, y + h / 2, (rot if i == 2 else acc); d = z.d; lw = round(2.6 * S)
        def P(px, py): return ((cx + px) * S, (cy + py) * S)
        if i == 0:      # Weltkugel
            d.ellipse(P(-13, -13) + P(13, 13), outline=c, width=lw); d.ellipse(P(-6, -13) + P(6, 13), outline=c, width=lw); d.line(P(-13, 0) + P(13, 0), fill=c, width=lw)
        elif i == 1:    # Sprechblase
            d.rounded_rectangle(P(-15, -12) + P(15, 8), radius=9 * S, outline=c, width=lw); d.polygon([P(-11, 5), P(-13, 14), P(-3, 7)], fill=c)
            for k in (-6, 0, 6): d.ellipse(P(k - 1.6, -3.6) + P(k + 1.6, -0.4), fill=c)
        elif i == 2:    # Wiedergabe
            d.rounded_rectangle(P(-16, -11) + P(16, 11), radius=5 * S, outline=c, width=lw); d.polygon([P(-4, -6), P(7, 0), P(-4, 6)], fill=c)
        else:           # Kacheln
            for ax in (-13, 2):
                for ay in (-13, 2): d.rectangle(P(ax, ay) + P(ax + 11, ay + 11), outline=c, width=lw)
    out.alpha_composite(z.ende())
    out.alpha_composite(freistellen(src.crop((1060, 18, 1096, 60))), (156, 20))   # Thermometer
    out.alpha_composite(freistellen(src.crop((860, 66, 900, 106))), (982, 470))   # Zapfsaeule
    loch(out, L['view']); loch(out, L['map'])
    mx, my, mw, mh = L['map']
    out.alpha_composite(src.crop((50, 451, 95, 496)), (mx + 8, my + 8)); out.alpha_composite(src.crop((323, 446, 382, 505)), (mx + mw - 65, my + 5))
    return out, dict(N=(mx + 30.5, my + 30.5), expand=(mx + mw - 35.5, my + 34.5))


def platten(p32):
    """[(Name, Bild)] in der Reihenfolge der Blobs 0..5 und die ergaenzten Layouts."""
    p32 = Path(p32); profile = json.loads((p32 / 'Profile.json').read_text()); fonts = p32 / 'Fonts'; res = []
    for L, fn in zip(LAYOUT, (violett, vektor, flutlicht)):
        for mode in ('Dunkel', 'Hell'):
            src = Image.open(p32 / f"Assets/{L['name']}-{mode}.png").convert('RGBA')
            im, extra = fn(src, mode == 'Hell', profile['themes'][L['name']]['variants'][mode]['hud'], fonts, L)
            L.update(extra); res.append((f"{L['name']}-{mode}", im))
    return res, LAYOUT


if __name__ == '__main__':
    out = Path(sys.argv[2]); out.mkdir(parents=True, exist_ok=True)
    for name, im in platten(sys.argv[1])[0]:
        im.save(out / f'platte-{name}.png')
        v = Image.new('RGBA', im.size, (128, 128, 128, 255)); v.alpha_composite(im); v.convert('RGB').save(out / f'ansicht-{name}.png')
