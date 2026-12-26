#!/bin/bash
# Astras Referenzpruefung, angepasst fuer das Repo (v2.5.13): bash core/test/pruefen.sh
# 1. Die drei uebernommenen Hilfsklassen und der Hosttest sind bytegleich mit Astras Paket (SHA-256).
# 2. CockpitStyleTest (Auswahl, Geometrie, Farb-/Warnhilfen, alle elf Schriftschnitte) auf der Host-JVM, Java-8-Ziel.
# 3. SvgPathTest (Iconpfade, echte SVG-Boegen). Klassen bleiben in einem Temp-Ordner, nichts im Android-Quellbaum.
set -euo pipefail
cd "$(dirname "$0")"
J=${JAVA_HOME:-}; [ -n "$J" ] && PATH=$J/bin:$PATH
sha256sum --quiet --check astra-quellen.sha256
echo "Astra-Quellen unveraendert."
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
S=../src/local/k706/guard
javac -encoding UTF-8 -source 8 -target 8 -Xlint:-options -d "$O" \
  $S/CockpitStyle.java $S/CockpitColors.java $S/CockpitTypeData.java $S/CockpitIcons.java $S/SvgPath.java \
  CockpitStyleTest.java SvgPathTest.java
java -Djava.awt.headless=true -cp "$O" local.k706.guard.CockpitStyleTest
java -cp "$O" local.k706.guard.SvgPathTest
