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
