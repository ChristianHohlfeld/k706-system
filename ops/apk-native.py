#!/usr/bin/env python3
"""Packt <out>/lib/<abi>/libk706.so (von ops/build-native.sh) ins unsignierte APK (v2.6).

    python3 -I ops/apk-native.py <apk> <native-out-dir>

Deterministische Reihenfolge; prueft, dass beide ARM-ABIs vorhanden sind. Signiert wird danach wie bisher
(zipalign -p, apksigner mit guard.jks).
"""
import os
import sys
import zipfile

apk, out = sys.argv[1], sys.argv[2]
want = ["arm64-v8a", "armeabi-v7a"]
with zipfile.ZipFile(apk, "a", zipfile.ZIP_DEFLATED) as z:
    names = set(z.namelist())
    for abi in want:
        src = os.path.join(out, "lib", abi, "libk706.so")
        if not os.path.isfile(src):
            sys.exit("fehlt: " + src)
        arc = "lib/%s/libk706.so" % abi
        if arc in names:
            sys.exit("schon im APK: " + arc)
        z.write(src, arc)
        print("APK +", arc, os.path.getsize(src), "Bytes")

# 3D-Fahrt (2.21): ausschliesslich verlustfreie Gestaltungsdaten und Lizenzen, niemals Karten.
import hashlib
import json
from pathlib import Path
import zlib
root = Path(__file__).resolve().parent.parent
assets = root / "core/fahrt-assets"
index = json.loads((assets / "index.json").read_text())
def unpack(name):
    info = index[name]
    data = zlib.decompress(b"".join((assets / part).read_bytes() for part in info["parts"]))
    if len(data) != info["size"] or hashlib.sha256(data).hexdigest() != info["sha256"]:
        sys.exit("Gestaltungsasset beschaedigt")
    return data
# The rejected CRT profile must not ship, including its unused tables. Future Vektor themes
# may reference an existing table directory: follow the selected theme, never assume its name.
selected = {"themes/astra-" + look + "-" + mode + ".theme"
            for look in ("violett", "vektor", "flutlicht") for mode in ("nacht", "tag")}
prefixes = set()
for name in selected & index.keys():
    for line in unpack(name).decode("utf-8").splitlines():
        key, sep, value = line.partition("=")
        if sep and key.strip() == "welt.daten":
            prefixes.add(value.strip().rstrip("/") + "/")
with zipfile.ZipFile(apk, "a", zipfile.ZIP_DEFLATED) as z:
    for name in sorted(index):
        if name not in selected and not any(name.startswith(prefix) for prefix in prefixes):
            continue
        data = unpack(name)
        zi = zipfile.ZipInfo("assets/kern/" + name, (2026, 1, 1, 0, 0, 0))
        zi.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(zi, data)
    for name in ("LICENSE", "NOTICE", "LICENSES.md", "third_party/musl_math/COPYRIGHT", "third_party/xegtao/LICENSE", "third_party/threejs/LICENSE"):
        zi = zipfile.ZipInfo("assets/lizenzen/kern/" + name, (2026, 1, 1, 0, 0, 0))
        zi.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(zi, (root / "core/native/kern" / name).read_bytes())
