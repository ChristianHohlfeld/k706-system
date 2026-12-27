#!/bin/bash
# Lokale Tests (ohne Android-Geraet): bash core/test/run.sh
# Tempowarnung (LimitGate, SpeedLimit), ab v2.6.3 SelfUpdate-Signaturflags, ab v2.5.15 Bildtakt (FramePacer) und ab v2.5.13 die Cockpit-Designs (pruefen.sh: Astra-Hosttest + SvgPathTest)
# ab v2.6 mit ANDROID_NDK=<ndk> zusaetzlich der native Kern (core/native/test/run.sh)
set -euo pipefail
cd "$(dirname "$0")"
J=${JAVA_HOME:-}; [ -n "$J" ] && PATH=$J/bin:$PATH
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
S=../src/local/k706/guard
javac -encoding UTF-8 -d "$O" $(find stubs -name "*.java") $S/LimitGate.java $S/SpeedLimit.java $S/FramePacer.java LimitGateTest.java SpeedLimitTest.java FramePacerTest.java
java -cp "$O" local.k706.guard.LimitGateTest
java -cp "$O" local.k706.guard.SpeedLimitTest
java -cp "$O" local.k706.guard.FramePacerTest
# v2.8: Elektronik aus, Kombi-Dimmer, Beifahrer-Zuordnung, Fahrtenbuch-Zahlformat
javac -encoding UTF-8 -d "$O" $S/Kombi.java KombiTest.java
java -cp "$O" local.k706.guard.KombiTest
# v2.9: Meine Designs (Kodierung, Namen) und eingebettete Maxim-Strecke (Pruefsumme, 960 x 540)
javac -encoding UTF-8 -d "$O" $S/MyDesigns.java $S/MaximCircuit.java MyDesignsTest.java
java -Djava.awt.headless=true -cp "$O" local.k706.guard.MyDesignsTest
javac -encoding UTF-8 -d "$O" $S/DoorSignal.java DoorSignalTest.java
java -Djava.awt.headless=true -cp "$O" local.k706.guard.DoorSignalTest
bash ./pruefen.sh
# v2.6.3: SelfUpdate muss Archiv-Zertifikate mit GET_SIGNATURES lesen (Android 9/10 liefert sonst keine -> jedes Update abgelehnt)
grep -q 'SIG_FLAGS = PackageManager.GET_SIGNATURES | PackageManager.GET_SIGNING_CERTIFICATES' $S/SelfUpdate.java
grep -q 'getPackageArchiveInfo(f.getPath(), SIG_FLAGS)' $S/SelfUpdate.java
if grep -n 'getPackageArchiveInfo([^)]*, PackageManager.GET_SIGNING_CERTIFICATES)' $S/SelfUpdate.java; then echo 'SelfUpdate: Archiv ohne GET_SIGNATURES'; exit 1; fi
echo "SelfUpdate: Archiv-Signaturflags ok"
# v2.6.4: BuildInfo (Anzeige, /state, versionierte Native-Markierungen, Einrichtung pro Version) muss zum Manifest passen
mv=$(grep -oE 'android:versionCode="[0-9]+" android:versionName="[^"]+"' ../AndroidManifest.xml)
bv=$(grep -oE 'CODE = [0-9]+' $S/BuildInfo.java | grep -oE '[0-9]+'); bn=$(grep -oE 'VERSION = "[^"]+"' $S/BuildInfo.java | cut -d'"' -f2)
[ "$mv" = "android:versionCode=\"$bv\" android:versionName=\"$bn\"" ] || { echo "BuildInfo ($bn/$bv) passt nicht zum Manifest ($mv)"; exit 1; }
echo "BuildInfo = Manifest ($bn/$bv)"
# v2.6: nativer Kern (Host-Build, Paritaet mit Java, JNI auf der Host-JVM) – braucht das NDK (GL-Header)
if [ -n "${ANDROID_NDK:-}" ]; then bash ../native/test/run.sh "$ANDROID_NDK"; else echo "ANDROID_NDK nicht gesetzt: native Tests uebersprungen (bash core/native/test/run.sh <ndk>)"; fi
