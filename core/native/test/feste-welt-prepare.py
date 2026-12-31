#!/usr/bin/env python3
"""Private test inputs; never write maps or positions into the repository."""
import math
import os
from pathlib import Path
import runpy
import shutil
import struct
import sys

repo = Path(__file__).resolve().parents[3]
out = Path(sys.argv[1]).resolve()
if out == repo or repo in out.parents:
    raise SystemExit("Ausgabe muss ausserhalb des Repositories liegen")
out.mkdir(parents=True, exist_ok=True)
sys.argv = [str(repo / "core/native/test/fahrt_fixture.py"), str(out)]
runpy.run_path(sys.argv[0], run_name="__main__")
data = os.environ.get("K706_WORLD_DATA")
if data:
    data = Path(data).resolve()
    route = Path(os.environ["K706_WORLD_ORT"]).resolve()
    values = dict(line.split("=", 1) for line in route.read_text().splitlines() if "=" in line and not line.startswith("#"))
    values = {k.strip(): v.strip() for k, v in values.items()}
    lon, lat = float(values["lon"]), float(values["lat"])
    raw = (route.parent / values["route"]).read_bytes()
    pts = list(struct.iter_unpack("<ff", raw))
    # Copy, never hardlink: the app cache touches timestamps and evicts files.
    shutil.rmtree(out / "cache")
    shutil.copytree(data / "cache", out / "cache", symlinks=False)
else:
    lon = lat = 0
    pts = [(0., 0.), (0., 55.), (30., 100.), (90., 130.)]
if (out / "source-cache").exists():
    shutil.rmtree(out / "source-cache")
(out / "cache").rename(out / "source-cache")
(out / "cache").mkdir()
lengths = [0.]
for a, b in zip(pts, pts[1:]):
    lengths.append(lengths[-1] + math.dist(a, b))
assert lengths[-1] > 1

def punkt(distance):
    distance = min(max(distance, 0.), lengths[-1] - .001)
    i = next(i for i in range(len(pts)-1) if lengths[i+1] > distance)
    a, b = pts[i], pts[i+1]
    t = (distance-lengths[i])/(lengths[i+1]-lengths[i])
    return a[0]+t*(b[0]-a[0]), a[1]+t*(b[1]-a[1])

def glatt(distance):
    # Die Route ist ein Linienzug. Ein Auto kann an dessen Ecken nicht in einem Bild um mehrere Grad drehen
    # (4,7 Grad in 34 ms waeren 140 Grad/s). Die Ecken werden deshalb ueber +-6 m Fahrweg gemittelt (13 Stuetzpunkte):
    # der Kurs aendert sich stetig, wie ihn ein fahrendes Fahrzeug liefert. Die Lage weicht dabei hoechstens um
    # Dezimeter von der Achse ab.
    xs = [punkt(distance+d) for d in range(-6, 7)]
    return sum(p[0] for p in xs)/13, sum(p[1] for p in xs)/13

def pose(distance, speed):
    distance = min(distance, lengths[-1] - .001)
    x, y = glatt(distance)
    a, b = glatt(distance-.5), glatt(distance+.5)
    return (lon+x/(111319.490793*math.cos(math.radians(lat))), lat+y/111319.490793,
            math.degrees(math.atan2(b[0]-a[0], b[1]-a[1])) % 360, speed)

rows = []
distance = 0.
for frame in range(350):
    # Wahre Lage je Bild (34 ms): Stand, Anfahren in 4 s auf 54 km/h, Fahrt, Bremsen in 2,7 s, Halt; die Route gibt
    # den Kurs. Die Standortproben im Sekundentakt entnimmt feste-welt.cpp dieser Bahn.
    speed = 54 * min(1., max(0., (frame-10)/120.), max(0., (290-frame)/80.))
    distance += speed/3.6*.034
    rows.append(pose(distance, speed))
(out / "poses.txt").write_text("".join(" ".join(map(str, row))+"\n" for row in rows))
checkpoints = [pose(min(1200., lengths[-1]-.01)*i/15, 30) for i in range(16)]
(out / "checkpoints.txt").write_text("".join(" ".join(map(str, row))+"\n" for row in checkpoints))
(out / "input-kind.txt").write_text("external offline map + supplied route\n" if data else "synthetic fixture only\n")
