#!/bin/bash
# Server-Seite (mag): liest den K706-Systemdienst ueber den einzigen im Tailnet freigegebenen Kanal (ADB 9876).
#   ./k706_server.sh            -> JSON-Zustand
#   ./k706_server.sh png [datei]-> Dashboard, auf dem Geraet offscreen gerendert
#   ./k706_server.sh watch      -> 1x pro Sekunde Kurzzeile
# v2.11: ueber ops/k706-state.sh (adb forward tcp:18706 tcp:8706, Zugangsschluessel im Header, nie ausgegeben)
set -euo pipefail
S="$(dirname "$0")/ops/k706-state.sh"
case "${1:-state}" in
  png)   bash "$S" /dash.png > "${2:-k706_dash.png}" && echo "${2:-k706_dash.png}";;
  watch) while sleep 1; do bash "$S" /state 2>/dev/null | python3 -c 'import sys,json;d=json.load(sys.stdin);c=d["can"];g=d["gps"];print(f"{c[\"speedKmh\"]:6.1f} km/h {c[\"rpm\"]:5.0f} U/min {c[\"voltV\"]:4.1f} V {c[\"outTempC\"]} C | GPS {g[\"speedKmh\"]:.1f} km/h {g[\"satsUsed\"]} Sat | {d[\"guard\"]}")' || true; done;;
  *)     bash "$S" /state | python3 -m json.tool;;
esac
