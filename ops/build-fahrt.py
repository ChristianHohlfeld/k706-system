#!/usr/bin/env python3
"""Compile the vendored rendering subset (at most two compilers, no GPU/network)."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shlex
import subprocess
p = argparse.ArgumentParser()
for key in ("cxx", "cc", "ar", "out", "flags"):
    p.add_argument("--" + key, required=True)
p.add_argument("--objcopy", default="objcopy")
a = p.parse_args()
root = Path(__file__).resolve().parent.parent
base = root / "core/native"
out = Path(a.out).resolve()
out.mkdir(parents=True, exist_ok=True)
sources = sorted([* (base / "kern").rglob("*.cpp"), * (base / "kern").rglob("*.c"), * (base / "fahrt").glob("*.cpp")])
# App cache is a reviewed replacement for the prototype's unbounded cache. Imported source stays intact.
sources = [s for s in sources if s.name not in ("p2_daten.cpp", "gl_gles3.cpp")]
sources += sorted((base / "app-fahrt").glob("*.cpp"))
flags = shlex.split(a.flags)
inc = ["-I" + str(base / x) for x in ("kern/include", "kern/games/spawncity/src", "fahrt")]
def compile(src):
    obj = out / (str(src.relative_to(base)).replace("/", "_") + ".o")
    cc = src.suffix == ".c"
    subprocess.run([a.cc if cc else a.cxx, *flags, "-std=c17" if cc else "-std=c++20", *([] if cc else ["-fno-exceptions", "-fno-rtti", "-include", str(base / "app-fahrt/context.h")]), *inc, "-c", str(src), "-o", str(obj)], check=True)
    return str(obj)
with ThreadPoolExecutor(max_workers=2) as pool:
    objects = list(pool.map(compile, sources))
# Only rename the conventional math symbols exported by this subset, in definitions AND references.
# Otherwise linking std_names.o would silently replace dashboard libm calls even with 3D disabled.
import re
symbols = set()
for src in sources:
    if src.name in ("std_names.c", "elementary.c", "hyperbolic.c"):
        symbols.update(re.findall(r"^(?:float|double|void) ([a-z][a-z0-9]*)\(", src.read_text(), re.M))
mapfile = out / "math-symbols.txt"
mapfile.write_text("".join(n + " k706_fahrt_" + n + "\n" for n in sorted(symbols)))
for obj in objects:
    subprocess.run([a.objcopy, "--redefine-syms=" + str(mapfile), obj], check=True)
archive = out / "libfahrt.a"
if archive.exists():
    archive.unlink()
subprocess.run([a.ar, "rcs", str(archive), *objects], check=True)
print("Fahrt:", len(objects), "Objekte")
