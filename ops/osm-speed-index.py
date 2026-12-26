#!/usr/bin/env python3
"""
K706 v2.5 - Tempolimit-Index aus einem regionalen OSM-Extrakt (laeuft auf mag, nie auf dem Geraet).

    python3 -I ops/osm-speed-index.py <extrakt.osm.pbf> <ausgabe-ordner> [Abdeckung]

Benoetigt pyosmium (pip install osmium). Erzeugt <ausgabe>/meta.txt und <ausgabe>/tiles/<iy>_<ix>.bin
(Kacheln 0,02 Grad). Aufgenommen werden alle Kfz-Strassen, auch ohne Limit (wichtig fuer eindeutige
Zuordnung). Codes je Richtung: 1..250 km/h, 0 unbekannt, 251 none, 252 signals/variabel,
253 walk, 254 bedingt/unaufgeloest (-> Schild aus). Nur eindeutige Pkw-Werte werden numerisch.
Lizenz: Daten (c) OpenStreetMap contributors, ODbL 1.0 - https://www.openstreetmap.org/copyright
Kein Overpass, keine Positionsdaten: der Index wird einmalig offline gebaut und per ADB uebertragen.
"""
import os, re, struct, sys, time, datetime
import osmium

TILE = 0.02
MAGIC = 0x4B374F31
ROADS = {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified", "residential",
         "living_street", "service", "road", "motorway_link", "trunk_link", "primary_link",
         "secondary_link", "tertiary_link"}
# Deutsche Laenderregeln (OSM-Wiki "Default speed limits", nur DE eindeutig unterstuetzt)
DE = {"de:urban": 50, "de:rural": 100, "de:motorway": 251, "de:living_street": 253,
      "de:bicycle_road": 30, "de:zone30": 30, "de:zone:30": 30, "de:zone20": 20, "de:zone:20": 20,
      "de:zone10": 10, "de:zone:10": 10, "de:walk": 253}


def code(v):
    """OSM-maxspeed-Wert -> (code, zone). None = Tag fehlt."""
    if v is None:
        return None, False
    s = v.strip().lower()
    if ";" in s or "|" in s:
        return 254, False                      # mehrere Werte -> nicht eindeutig
    if s == "none":
        return 251, False
    if s in ("signals", "variable"):
        return 252, False
    if s == "walk":
        return 253, False
    if s in DE:
        return DE[s], "zone" in s
    m = re.fullmatch(r"(\d{1,3})(?:\s*km/h)?", s)
    if m:
        n = int(m.group(1))
        return (n, False) if 1 <= n <= 250 else (254, False)
    m = re.fullmatch(r"(\d{1,3})\s*mph", s)
    if m:
        n = round(int(m.group(1)) * 1.609344)
        return (n, False) if 1 <= n <= 250 else (254, False)
    return 254, False


def direction_codes(tags):
    gen, gz = code(tags.get("maxspeed"))
    fw, fz = code(tags.get("maxspeed:forward"))
    bw, bz = code(tags.get("maxspeed:backward"))
    zone = gz or fz or bz
    for k in ("maxspeed:type", "zone:maxspeed", "source:maxspeed"):
        z = (tags.get(k) or "").lower()
        if "zone" in z and ("de:" in z or z.startswith("de")):
            zone = True
    f = fw if fw is not None else gen
    b = bw if bw is not None else gen
    # Bedingte / fahrzeug- oder spurabhaengige Limits ohne Aufloesung -> Schild aus
    cond_any = any(k.startswith("maxspeed:conditional") or k.startswith("maxspeed:lanes")
                   or k in ("maxspeed:variable",) for k in tags.keys())
    cond_f = cond_any or any(k.startswith("maxspeed:forward:conditional") for k in tags.keys())
    cond_b = cond_any or any(k.startswith("maxspeed:backward:conditional") for k in tags.keys())
    f = 254 if cond_f and f not in (None,) else f
    b = 254 if cond_b and b not in (None,) else b
    if cond_f and f is None:
        f = 254
    if cond_b and b is None:
        b = 254
    return (f or 0), (b or 0), zone


class H(osmium.SimpleHandler):
    def __init__(self):
        super().__init__()
        self.tiles = {}
        self.ways = 0
        self.with_limit = 0

    def way(self, w):
        hw = w.tags.get("highway")
        if hw not in ROADS:
            return
        if w.tags.get("area") == "yes" or w.tags.get("access") in ("no", "private") and hw == "service":
            return
        tags = {t.k: t.v for t in w.tags}
        f, b, zone = direction_codes(tags)
        ow = tags.get("oneway", "")
        flags = 0
        if zone:
            flags |= 1
        if ow in ("yes", "true", "1") or hw in ("motorway", "motorway_link") or tags.get("junction") == "roundabout":
            flags |= 2
        elif ow == "-1":
            flags |= 4
        try:
            pts = [(int(round(n.lat * 1e6)), int(round(n.lon * 1e6))) for n in w.nodes]
        except osmium.InvalidLocationError:
            return
        if len(pts) < 2 or len(pts) > 32000:
            return
        self.ways += 1
        if f or b:
            self.with_limit += 1
        rec = struct.pack(">iBBBh", w.id & 0x7FFFFFFF, f, b, flags, len(pts)) + b"".join(struct.pack(">ii", a, o) for a, o in pts)
        keys = set()
        for la, lo in pts:
            keys.add((int((la / 1e6) // TILE), int((lo / 1e6) // TILE)))
        # Segmente ueber Kachelgrenzen: auch Zwischenkacheln (lange Segmente) abdecken
        for (a1, o1), (a2, o2) in zip(pts, pts[1:]):
            y1, y2 = sorted(((a1 / 1e6) // TILE, (a2 / 1e6) // TILE))
            x1, x2 = sorted(((o1 / 1e6) // TILE, (o2 / 1e6) // TILE))
            for y in range(int(y1), int(y2) + 1):
                for x in range(int(x1), int(x2) + 1):
                    keys.add((y, x))
        for k in keys:
            self.tiles.setdefault(k, []).append(rec)


def main():
    src, out = sys.argv[1], sys.argv[2]
    cover = sys.argv[3] if len(sys.argv) > 3 else os.path.basename(src).split(".")[0]
    h = H()
    h.apply_file(src, locations=True, idx="flex_mem")
    os.makedirs(os.path.join(out, "tiles"), exist_ok=True)
    for (y, x), recs in h.tiles.items():
        with open(os.path.join(out, "tiles", f"{y}_{x}.bin"), "wb") as fo:
            fo.write(struct.pack(">ii", MAGIC, len(recs)))
            for r in recs:
                fo.write(r)
    stamp = datetime.datetime.utcfromtimestamp(os.path.getmtime(src)).strftime("%Y-%m-%d")
    with open(os.path.join(out, "meta.txt"), "w", encoding="utf-8") as fo:
        fo.write(f"version={int(time.time())}\n")
        fo.write(f"datenstand={stamp}\n")
        fo.write(f"abdeckung={cover}\n")
        fo.write("quelle=© OpenStreetMap contributors\n")
        fo.write("lizenz=ODbL 1.0, https://www.openstreetmap.org/copyright\n")
        fo.write("laenderregel=DE\n")
        fo.write(f"strassen={h.ways}\nmit_limit={h.with_limit}\nkacheln={len(h.tiles)}\n")
    print(f"{h.ways} Strassen, {h.with_limit} mit Limit, {len(h.tiles)} Kacheln -> {out}")


if __name__ == "__main__":
    main()
