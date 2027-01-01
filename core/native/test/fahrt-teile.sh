#!/bin/bash
# Engine-Test: der Hauptlauf und die fünf Teile "Netz kommt spaeter" (je rund 40 s echte Wartezeit der Engine), alle gleichzeitig.
# Aufruf: fahrt-teile.sh <fahrt_test> <fixture>; Ausgabe der Reihe nach, Exit 1, wenn ein Teil scheitert.
set -euo pipefail
LOG=$(mktemp -d); trap 'rm -rf "$LOG"' EXIT
pids=()
"$1" "$2" > "$LOG/0" 2>&1 & pids+=($!)
for t in 1 2 3 4 5; do "$1" "$2" "$t" > "$LOG/$t" 2>&1 & pids+=($!); done
rc=0
for t in 0 1 2 3 4 5; do wait "${pids[$t]}" || { rc=1; echo "FEHLER: fahrt_test Teil $t" >> "$LOG/$t"; }; cat "$LOG/$t"; done
exit $rc
