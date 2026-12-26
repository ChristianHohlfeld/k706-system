#!/bin/bash
# Server-Seite (mag): liest den K706-Systemdienst ueber den einzigen im Tailnet freigegebenen Kanal (ADB 9876).
#   ./k706_server.sh            -> JSON-Zustand
#   ./k706_server.sh png [datei]-> Dashboard, auf dem Geraet offscreen gerendert
#   ./k706_server.sh watch      -> 1x pro Sekunde Kurzzeile
set -euo pipefail
D=${K706_ADB:-$("$(dirname "$0")/ops/k706-device.sh")}   # Tailscale-Adresse des K706, zur Laufzeit ermittelt
adb connect $D >/dev/null 2>&1 || true
adb -s $D forward tcp:8706 tcp:8706 >/dev/null
case "${1:-state}" in
  png)   curl -s -m 20 -o "${2:-k706_dash.png}" http://127.0.0.1:8706/dash.png && echo "${2:-k706_dash.png}";;
  watch) while sleep 1; do curl -s -m 3 http://127.0.0.1:8706/state | python3 -c 'import sys,json;d=json.load(sys.stdin);c=d["can"];g=d["gps"];print(f"{c[\"speedKmh\"]:6.1f} km/h {c[\"rpm\"]:5.0f} U/min {c[\"voltV\"]:4.1f} V {c[\"outTempC\"]} C | GPS {g[\"speedKmh\"]:.1f} km/h {g[\"satsUsed\"]} Sat | {d[\"guard\"]}")' || true; done;;
  *)     curl -s -m 8 http://127.0.0.1:8706/state | python3 -m json.tool;;
esac
