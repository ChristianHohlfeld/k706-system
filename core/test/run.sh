#!/bin/bash
# Lokale Tests (ohne Android-Geraet): bash core/test/run.sh
# Tempowarnung (LimitGate, SpeedLimit), ab v2.5.15 Bildtakt (FramePacer) und ab v2.5.13 die Cockpit-Designs (pruefen.sh: Astra-Hosttest + SvgPathTest)
# ab v2.6 mit ANDROID_NDK=<ndk> zusaetzlich der native Kern (core/native/test/run.sh)
set -euo pipefail
cd "$(dirname "$0")"
J=${JAVA_HOME:-}; [ -n "$J" ] && PATH=$J/bin:$PATH
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
S=../src/local/k706/guard
javac -encoding UTF-8 -d "$O" stubs/android/*/*.java $S/LimitGate.java $S/SpeedLimit.java $S/FramePacer.java LimitGateTest.java SpeedLimitTest.java FramePacerTest.java
java -cp "$O" local.k706.guard.LimitGateTest
java -cp "$O" local.k706.guard.SpeedLimitTest
java -cp "$O" local.k706.guard.FramePacerTest
bash ./pruefen.sh
# v2.6: nativer Kern (Host-Build, Paritaet mit Java, JNI auf der Host-JVM) – braucht das NDK (GL-Header)
if [ -n "${ANDROID_NDK:-}" ]; then bash ../native/test/run.sh "$ANDROID_NDK"; else echo "ANDROID_NDK nicht gesetzt: native Tests uebersprungen (bash core/native/test/run.sh <ndk>)"; fi
