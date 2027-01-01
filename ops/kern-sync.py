#!/usr/bin/env python3
"""Import rendering dependencies only; Kern files remain byte-identical.

Die Fahrt-Quellen tragen unsere eigenen Abweichungen (ops/kern-abweichung/*.patch). Sie werden nach der Übernahme
angewandt; passt eine nicht mehr, bricht die Übernahme ab, bevor etwas geschrieben ist.
"""
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zlib

root = Path(__file__).resolve().parent.parent
ndk = Path(sys.argv[1]).resolve()
p2 = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else ndk / "p2"
kern = ndk / "kern"
license_root = ndk.parent / "kernengine"
dest = root / "core/native"
files = {}


def add(src, target):
    data = src.read_bytes()
    if len(data) > 300000:
        raise SystemExit("Quelltext über 300 kB: " + str(target))
    files[str(target)] = data


sources = [kern / "src/core/base.cpp", kern / "src/scene/bvh.cpp"]
for folder in ("gfx", "geo"):
    sources += sorted(p for p in (kern / "src" / folder).glob("*.cpp") if not p.name.endswith(".gen.cpp"))
sources += sorted((kern / "src/math").glob("*.c"))
sources += sorted((kern / "third_party/musl_math/src").glob("*.c"))
sources += [kern / "games/spawncity/src" / (n + ".cpp") for n in ("tiles", "mvt")]
# Public headers needed directly by P2, then recursive quoted includes.
for sub in ("core", "math", "geo", "gfx", "scene"):
    sources += sorted((kern / "include/kern" / sub).glob("*.h"))
queue = list(sources)
seen = set()
while queue:
    src = queue.pop().resolve()
    if src in seen:
        continue
    seen.add(src)
    add(src, Path("kern") / src.relative_to(kern))
    for inc in re.findall(rb'^\s*#\s*include\s*"([^"]+)"', src.read_bytes(), re.M):
        name = inc.decode()
        for candidate in (src.parent / name, kern / "include" / name):
            if candidate.is_file():
                queue.append(candidate)
                break
        else:
            raise SystemExit("Include nicht gefunden: " + name)
for n in ("LICENSE", "NOTICE"):
    add(license_root / n, Path("kern") / n)
add(kern / "LICENSES.md", Path("kern/LICENSES.md"))
for n in ("third_party/musl_math/COPYRIGHT", "third_party/musl_math/flags.sh", "third_party/xegtao/LICENSE", "third_party/threejs/LICENSE"):
    add(kern / n, Path("kern") / n)
commit = (ndk / "kern-quelle-commit.txt").read_text().strip()
if not re.fullmatch("[0-9a-f]{40}", commit):
    raise SystemExit("Quellcommit ungueltig")
files["kern/QUELLE.txt"] = ("https://github.com/ChristianHohlfeld/kernengine.de\nCommit: " + commit + "\nUnveraenderte Rendering-Teilmenge. Keine Robotik, Modelle oder Spielassets.\n").encode()
for n in ("p2_daten", "p2_thema", "p2_astra", "p2_welt", "p2_szene", "p2_fahrt"):
    for ext in (".h", ".cpp"):
        add(p2 / "src" / (n + ext), Path("fahrt") / (n + ext))
# Additive P2 modules (e.g. road-package loader) are pulled in from quoted includes.
pending = list(files)
checked = set()
while pending:
    name = pending.pop()
    if name in checked or not name.startswith("fahrt/"):
        continue
    checked.add(name)
    for inc in re.findall(rb'^\s*#\s*include\s*"(p2_[^"/]+\.h)"', files[name], re.M):
        header_name = inc.decode()
        for suffix in (".h", ".cpp"):
            src = p2 / "src" / (Path(header_name).stem + suffix)
            target = "fahrt/" + src.name
            if src.is_file() and target not in files and src.stem != "p2_cockpit":
                add(src, Path(target))
                pending.append(target)
for h in (p2 / "src/p2_cockpit.h", ndk / "p1/src/p1_scene.h", ndk / "p1/src/p1_overlay.h"):
    add(h, Path("fahrt") / h.name)
add(ndk / "src/gl_gles3.cpp", Path("fahrt/gl_gles3.cpp"))
header = (p2 / "src/p2_fahrt.h").read_text()
files["fahrt/compat.h"] = ("#pragma once\n" + "\n".join("#define K706_" + (n if n.startswith("fahrt_") else "fahrt_" + n).upper() + " " + str(int(n in header)) for n in ("fahrt_ziel_haelt", "fahrt_zeit", "fahrt_abbrechen", "fahrt_freigeben", "zellen_offen")) + "\n").encode()
# Eigene Abweichungen der Fahrt-Quellen. Nur fahrt/: Kern bleibt bytegleich.
for patch in sorted((root / "ops/kern-abweichung").glob("*.patch")):
    ziele = re.findall(rb"^\+\+\+ b/core/native/(\S+)", patch.read_bytes(), re.M)
    if not ziele or any(not z.startswith(b"fahrt/") or z.decode() not in files for z in ziele):
        raise SystemExit("Abweichung trifft nicht nur übernommene Fahrt-Quellen: " + patch.name)
    with tempfile.TemporaryDirectory() as tmp:
        for z in ziele:
            f = Path(tmp) / z.decode()
            f.parent.mkdir(parents=True, exist_ok=True)
            f.write_bytes(files[z.decode()])
        if subprocess.run(["patch", "-p3", "-F0", "--no-backup-if-mismatch", "-d", tmp, "-i", str(patch)], stdout=subprocess.DEVNULL).returncode:
            raise SystemExit("Abweichung passt nicht mehr: " + patch.name + " (Engine geändert? Patch anpassen oder entfernen)")
        for z in ziele:
            files[z.decode()] = (Path(tmp) / z.decode()).read_bytes()
# Lossless chunks meet the 300 kB limit. APK unpacker verifies hashes.
assets = {}
assetdir = root / "core/fahrt-assets"
assetdir.mkdir(parents=True, exist_ok=True)
for sub in ("themes", "astra"):
    for src in sorted((p2 / "assets" / sub).rglob("*")):
        if not src.is_file() or src.suffix not in (".theme", ".rgba", ".f32", ".json"):
            continue
        name = str(src.relative_to(p2 / "assets"))
        data = src.read_bytes()
        packed = zlib.compress(data, 9)
        digest = hashlib.sha256(data).hexdigest()
        parts = []
        for i in range(0, len(packed), 240000):
            part = digest + "." + str(i // 240000) + ".z"
            parts.append(part)
            (assetdir / part).write_bytes(packed[i:i+240000])
        assets[name] = {"sha256": digest, "size": len(data), "parts": parts}
(assetdir / "index.json").write_text(json.dumps(assets, sort_keys=True, indent=2) + "\n")
manifest = dest / "kern-sync.sha256"
old = [s.split("  ", 1)[1] for s in manifest.read_text().splitlines()] if manifest.exists() else []
for name in old:
    if name not in files:
        path = dest / name
        if path.is_file() and path.resolve().is_relative_to(dest.resolve()):
            path.unlink()
for name, data in sorted(files.items()):
    path = dest / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
manifest.write_text("".join(hashlib.sha256(data).hexdigest() + "  " + name + "\n" for name, data in sorted(files.items())))
wanted = {part for a in assets.values() for part in a["parts"]}
for path in assetdir.glob("*.z"):
    if path.name not in wanted:
        path.unlink()
print("Kern/Fahrt:", len(files), "Dateien; Gestaltungsassets:", len(assets), "(verlustfrei). Keine Kartendaten.")
