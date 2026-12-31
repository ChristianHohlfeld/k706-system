#!/usr/bin/env python3
"""Bild-zu-Bild-Pruefung "Gebaeude stehen fest" am fertigen Cockpit (1280x720), je Theme ein Ordner frame-N.ppm.

Messverfahren wie im Befund gebaeude-glitch/flow.py: Lucas-Kanade (150 Merkmale, Guete .02, Abstand 5, Fenster 21 px,
3 Stufen) in einer linken und einer rechten Gebaeudezone, Median der waagerechten Verschiebung, nach aussen positiv,
Schwelle -0,4 px je Bildwechsel ("Gebaeude laufen rueckwaerts").

Drei Anpassungen an die echte Fahrt, jede benannt:
 F-1 Maske: Bildpunkte, die sich ueber die ganze Fahrt nie aendern, sind Cockpit (Rahmen, Tasten, feste Schrift) und
     keine Welt. Dort werden keine Merkmale gesucht; sonst zieht stehende Cockpitgrafik den Median auf 0.
 F-2 Drehung: Die Probefahrt hat Kurven. Eine Kameradrehung verschiebt beide Zonen gleich weit in dieselbe Richtung;
     das ist Bewegung des Fahrzeugs, nicht der Gebaeude. Gegen die Schwelle geprueft wird der drehungsfreie Anteil
     d = (aussen_links + aussen_rechts)/2.
 F-3 Austausch: wie Astras Bildpaartest (astra-cockpit/v5/K706-P32/Bildtest, Schwelle 3,00 Stufen; er fand dort alle
     gemeldeten Spruenge mit 8,9 bis 23,8 und blieb bei fester Welt unter 2,3). Jeder 16x16-Block einer Zone sucht sein
     Gegenstueck im vorigen Bild (hier frei um +-96 px waagerecht und +-8 px senkrecht: die echte Fahrt hat Kurven,
     und eine nahe Hauswand zieht am Bildrand mit bis zu 90 px je Bild vorbei; gerechnet wird im halbierten Bild,
     der Aufloesung der Welt). "aligned" = mittlere kleinste Helligkeitsdifferenz je Bildpunkt; gewertet wird der Ueberschuss ueber den
     Median der fuenf Bildwechsel davor und danach. Ein ausgetauschtes Haus laesst sich nicht verschieben und schlaegt
     aus; eine stetige Fahrt nicht. Gesucht wird in beiden Richtungen (neu im alten Bild, alt im neuen Bild) und der
     kleinere Wert zaehlt: Bei einem Austausch verschwindet alter Inhalt UND erscheint neuer, beide Richtungen
     schlagen aus. Zieht dagegen ein nahes Haus aus dem Bild und gibt Fassade frei, findet der alte Inhalt weiter
     sein Gegenstueck - das ist Verdeckung, kein Sprung. Grenze: verlaesst ein gemustertes Nahobjekt das Bild in
     einem einzigen Bildwechsel, schlagen beide Richtungen aus; solche Meldungen sind einzeln anzusehen.
 2.22 Fenster: Die Welt steht seit 2.22 als Fenster in der Bildmitte (Violett/Flutlicht 640 x 360 unskaliert, Vektor 436 x 216
     1,468-fach) statt im ganzen Bild (2-fach bzw. 2,04-fach). Die Zonen liegen deshalb im Fenster und decken dieselben
     Anteile des Weltbilds wie bisher; die alten Zonen laegen heute auf Instrumenten. Das Verfahren bleibt in
     Weltbildpunkten dasselbe: Die Schwelle "rueckwaerts" war -0,4 Bildschirmpunkte bei 2-facher Darstellung, also -0,2
     Weltbildpunkte je Bildwechsel - sie gilt jetzt als -0,2 x Darstellungsmassstab. F-3 rechnete im halbierten Bild
     (= Weltaufloesung) und rechnet jetzt im auf Weltaufloesung gebrachten Bild (Violett/Flutlicht unveraendert, Vektor
     durch 1,468), mit unveraendertem Suchfenster +-48/+-4 Weltbildpunkten und Bloecken 8 x 8.
     Vergleich mit 2.21: K706_FLOW_VOLLBILD=1 wertet Bilder aus, in denen die Welt noch das ganze Bild fuellt (Stand bis
     2.21.1), mit den Zonen und dem Massstab von damals – dieselbe Rechnung wie die Fassung bis 2.21.1.
Gegenprobe (Aufruf mit --gegenprobe [n], Vorgabe n=2): In 41 Bilder aus der Mitte der Fahrt wird ein Sprung gesetzt
(ein Bild durch das Bild n Bildwechsel spaeter ersetzt, die Welt springt vor und zurueck). Der Test muss genau dort
melden, sonst ist er blind und die Gegenprobe scheitert. Gemessen am 31.12.2026: n=2 (etwa 1 m Fahrt) wird in allen
sechs Varianten ueber F-2 gemeldet (-2,3 bis -3,5 px); n=1 ist ein doppelter Schritt mit Stehbild, also Ruckeln ohne
Rueckwaertslauf, und wird NICHT gemeldet. F-3 schlaegt bei ausgetauschtem Inhalt (n=30) in Violett und Flutlicht
aus (3,7 bis 7,3); im Liniennetz von Vektor bleibt F-3 unter 1 und ist dort nicht aussagekraeftig, dort traegt F-2.
Jeder gemeldete Bildwechsel laesst den Lauf scheitern; nichts wird stillschweigend bestanden. Fehlen in mehr als
einem Fuenftel der bewegten Bildwechsel Merkmale in einer Zone, gilt die Pruefung als nicht aussagekraeftig (Fehler).
"""
import json
from pathlib import Path
import sys
try:
    import cv2
    import numpy as np
except ImportError:
    print("UNGEPRUEFT: optischer Fluss braucht cv2/numpy (offline nicht installiert)")
    raise SystemExit(4)
cv2.setNumThreads(1)
BACK_WELT, PEAK, MIN_N = -.2, 3.0, 8   # rueckwaerts in Weltbildpunkten je Bildwechsel (bis 2.21: -0,4 Bildschirmpunkte bei 2-fach)
DX, DY, BLOCK = 48, 4, 8     # in Weltaufloesung: +-48/+-4 Weltbildpunkte, Bloecke 8 x 8
import os
VOLLBILD = os.environ.get("K706_FLOW_VOLLBILD") == "1"     # Bilder bis 2.21.1: Welt im ganzen Bild
out = Path(sys.argv[1])
GEGENPROBE = len(sys.argv) > 2 and sys.argv[2] == "--gegenprobe"
SPRUNG = int(sys.argv[3]) if len(sys.argv) > 3 else 2


def zonen(name):
    # Zonen im 3D-Fenster des fertigen 1280x720-Cockpits (2.22: x 320..960, y 85..445, Vektor bis 402). Es sind dieselben
    # Anteile des Weltbilds wie bis 2.21 (links 1..44 %, rechts 56..99 % der Breite; Violett/Flutlicht 33..61 % der Hoehe,
    # also Gebaeude ohne Himmel und ohne Fahrbahn; Vektor 34..98 %). Zweiter Wert: Bildschirm- je Weltbildpunkt.
    if VOLLBILD:
        return ([(400, 150, 790, 430, -1), (880, 150, 1270, 430, 1)], 890 / 436) if name.startswith("vektor") else ([(20, 240, 560, 440, -1), (740, 245, 1270, 440, 1)], 2.0)
    if name.startswith("vektor"):
        return [(327, 193, 608, 396, -1), (672, 193, 954, 396, 1)], 640 / 436
    return [(326, 204, 600, 305, -1), (680, 204, 954, 305, 1)], 1.0      # Violett, Flutlicht


def pruefe(name, grays):
    zones, massstab = zonen(name)
    BACK = BACK_WELT * massstab
    lo, hi = grays[0].copy(), grays[0].copy()
    for g in grays[1:]:
        np.minimum(lo, g, out=lo); np.maximum(hi, g, out=hi)
    world = ((hi.astype(np.int16) - lo) > 6).astype(np.uint8) * 255            # F-1
    if massstab == 1.0:
        small, world2 = grays, world
    else:
        gr = (round(grays[0].shape[1] / massstab), round(grays[0].shape[0] / massstab))
        small = [cv2.resize(g, gr, interpolation=cv2.INTER_AREA) for g in grays]
        world2 = cv2.resize(world, gr, interpolation=cv2.INTER_AREA)
    def aligned(prev, cur, zone):
        x0, y0, x1, y1 = (int(v / massstab) for v in zone[:4])
        w, h = (x1-x0)//BLOCK*BLOCK, (y1-y0)//BLOCK*BLOCK
        c = cur[y0:y0+h, x0:x0+w].astype(np.int16)
        keep = world2[y0:y0+h, x0:x0+w].reshape(h//BLOCK, BLOCK, w//BLOCK, BLOCK).mean(axis=(1, 3)) >= 128
        if not keep.any():
            return None
        best = np.full((h//BLOCK, w//BLOCK), 1e9, np.float32)
        for dy in range(-DY, DY+1):
            for dx in range(-DX, DX+1):
                xa, ya = x0+dx, y0+dy
                if xa < 0 or ya < 0 or xa+w > prev.shape[1] or ya+h > prev.shape[0]:
                    continue
                e = np.abs(c - prev[ya:ya+h, xa:xa+w]).reshape(h//BLOCK, BLOCK, w//BLOCK, BLOCK).mean(axis=(1, 3))
                np.minimum(best, e, out=best)
        return float(best[keep].mean())
    rows, nodata, moving = [], 0, 0
    worst_back = 0.0
    for i in range(1, len(grays)):
        previous, gray = grays[i-1], grays[i]
        changed = bool(np.any(previous != gray))
        row, counts, enough = [], [], True
        for zone in zones:
            x0, y0, x1, y1, sign = zone
            a, b, m = previous[y0:y1, x0:x1], gray[y0:y1, x0:x1], world[y0:y1, x0:x1]
            pts = cv2.goodFeaturesToTrack(a, 150, .02, 5, mask=m)
            value = None
            if pts is not None:
                q, st, _ = cv2.calcOpticalFlowPyrLK(a, b, pts, None, winSize=(21, 21), maxLevel=3)
                good = st.ravel() == 1
                if good.sum() >= MIN_N:
                    value = float(np.median((q - pts)[good][:, 0, 0])) * sign
            enough &= value is not None
            row.append(value); counts.append(0 if pts is None else len(pts))
        res = []
        for z in zones:
            if not changed:
                res.append(0.0); continue
            f, r = aligned(small[i-1], small[i], z), aligned(small[i], small[i-1], z)
            res.append(None if f is None or r is None else min(f, r))
        rows.append({"aussen": row, "merkmale": counts, "aligned": res, "bewegt": changed})
        if not changed:
            continue                                   # Stand: kein neues Bild, nichts zu pruefen
        moving += 1
        if enough:
            worst_back = min(worst_back, (row[0] + row[1]) / 2)      # F-2
        else:
            nodata += 1
    warnings, worst_peak = [], 0.0
    for k, r in enumerate(rows):
        if not r["bewegt"]:
            continue
        peak = 0.0
        for z in (0, 1):                               # F-3
            near = [rows[j]["aligned"][z] for j in range(max(0, k-5), min(len(rows), k+6))
                    if rows[j]["bewegt"] and rows[j]["aligned"][z] is not None]
            if r["aligned"][z] is not None and near:
                peak = max(peak, r["aligned"][z] - float(np.median(near)))
        r["peak"] = peak
        worst_peak = max(worst_peak, peak)
        back = None not in r["aussen"] and (r["aussen"][0] + r["aussen"][1]) / 2 < BACK
        if back or peak >= PEAK:
            warnings.append(k+1)
    return {"transitions": len(rows), "moving": moving, "review_frames": warnings,
            "worst_backward": worst_back, "worst_peak": worst_peak, "no_features": nodata, "rows": rows}


def lade(folder):
    frames = sorted(folder.glob("frame-*.ppm"), key=lambda p: int(p.stem.split("-")[-1])) if folder.is_dir() else []
    return [cv2.imread(str(f), cv2.IMREAD_GRAYSCALE) for f in frames]


report = {}
if GEGENPROBE:
    # Gegenprobe: In die bestandene Fahrt wird EIN Sprung gesetzt (ein Bild durch das Bild SPRUNG Bildwechsel spaeter
    # ersetzt: die Welt springt vor und wieder zurueck, wie beim gemeldeten Hin-und-her). Der Test muss genau dort
    # melden; sonst ist er blind und der Lauf scheitert.
    blind = []
    for folder in sorted(out.iterdir()):
        grays = lade(folder)
        if len(grays) < 60:
            continue
        mitte = len(grays) // 2
        teil = grays[mitte-20:mitte+21]
        teil[20] = grays[mitte+SPRUNG]
        r = pruefe(folder.name, teil)
        treffer = [k for k in r["review_frames"] if k in (20, 21)]
        report[folder.name] = {"sprung_bilder": SPRUNG, "meldungen": r["review_frames"], "erkannt": bool(treffer),
                               "rueckwaerts_min": round(r["worst_backward"], 3), "austausch_max": round(r["worst_peak"], 3)}
        if not treffer:
            blind.append(folder.name)
    print("GEGENPROBE", report)
    raise SystemExit(1 if blind or not report else 0)
for folder in sorted(out.iterdir()):
    grays = lade(folder)
    if grays:
        report[folder.name] = pruefe(folder.name, grays)
(out / "flow.json").write_text(json.dumps(report, indent=1) + "\n")
print("FLOW", {k: {"bewegt": v["moving"], "meldungen": len(v["review_frames"]), "rueckwaerts_min": round(v["worst_backward"], 3),
                   "austausch_max": round(v["worst_peak"], 3), "ohne_merkmale": v["no_features"]} for k, v in report.items()})
raise SystemExit(1 if not report or any(v["review_frames"] or v["no_features"] * 5 > v["moving"] for v in report.values()) else 0)
