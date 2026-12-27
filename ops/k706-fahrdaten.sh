#!/bin/bash
# v2.8 Privates Fahrtenbuch vom K706 holen (nur lesend, nur ueber Tailscale-ADB).
#
#   bash ops/k706-fahrdaten.sh index            # Uebersicht der Fahrten (JSON)
#   bash ops/k706-fahrdaten.sh schema           # Spaltenbeschreibung
#   bash ops/k706-fahrdaten.sh pull             # neue/geaenderte Fahrten nach $K706_FAHRDATEN (Standard ~/k706-fahrdaten)
#   bash ops/k706-fahrdaten.sh csv <id>         # eine Fahrt entpackt nach stdout (auch die laufende)
#
# Datenschutz: Die Fahrdaten liegen auf dem K706 in den privaten App-Daten und werden nur mit dem Schluessel aus
# /data/user_de/0/local.k706.guard/files/fahrdaten.key ausgeliefert (HTTP nur auf Loopback, mag kommt per adb forward).
# Das Skript gibt den Schluessel nie aus und legt nichts im Repository ab (Zielordner ausserhalb jedes Git-Arbeitsbaums,
# Rechte 700). Kein Timer, kein Push: nur auf Aufruf.
set -euo pipefail
cd "$(dirname "$0")"
DEV=$(bash ./k706-device.sh) || { echo "K706 nicht gefunden (Tailscale)"; exit 1; }
ADB=(timeout 20 adb -s "$DEV")
PORT=${K706_FAHRDATEN_PORT:-18707}
OUT=${K706_FAHRDATEN:-$HOME/k706-fahrdaten}
cmd=${1:-index}

TMPD=$(mktemp -d); chmod 700 "$TMPD"
trap 'rm -rf "$TMPD"' EXIT
timeout 10 adb connect "$DEV" >/dev/null 2>&1 || true
KEY=$("${ADB[@]}" shell cat /data/user_de/0/local.k706.guard/files/fahrdaten.key 2>/dev/null | tr -dc '0-9a-f')
[ ${#KEY} -eq 32 ] || { echo "Schluessel nicht lesbar (K706 offline oder Version < 2.8.0)"; exit 1; }
"${ADB[@]}" forward "tcp:$PORT" tcp:8706 >/dev/null
trap 'rm -rf "$TMPD"; "${ADB[@]}" forward --remove "tcp:$PORT" >/dev/null 2>&1 || true' EXIT
get() {   # get <pfad> [datei]  (Schluessel per curl-Konfigurationsdatei im privaten Temp-Ordner, nie auf der Kommandozeile)
  printf 'url = "http://127.0.0.1:%s%s?key=%s"\n' "$PORT" "$1" "$KEY" > "$TMPD/cfg"
  if [ -n "${2:-}" ]; then curl -sf --max-time 600 -K "$TMPD/cfg" -o "$2"; else curl -sf --max-time 60 -K "$TMPD/cfg"; fi
}

case "$cmd" in
  index) get /fahrdaten ;;
  schema) get /fahrdaten/schema ;;
  csv)
    id=${2:?id fehlt}; [[ $id =~ ^[0-9]{8}-[0-9]{6}$ ]] || { echo "id ungueltig"; exit 1; }
    get "/fahrdaten/$id.csv.gz" "$TMPD/f.gz"; zcat "$TMPD/f.gz" 2>/dev/null || true ;;
  pull)
    # Nie in einen Git-Arbeitsbaum (das Repo ist oeffentlich)
    mkdir -p "$OUT"; chmod 700 "$OUT"
    if git -C "$OUT" rev-parse --is-inside-work-tree >/dev/null 2>&1; then echo "Zielordner $OUT liegt in einem Git-Arbeitsbaum – abgebrochen"; exit 1; fi
    idx=$(get /fahrdaten)
    printf '%s\n' "$idx" > "$OUT/index.json"; chmod 600 "$OUT/index.json"
    printf '%s\n' "$idx" | python3 -I -c '
import json, sys
for f in json.load(sys.stdin).get("fahrten", []):
    print(f["id"], f["bytes"], 1 if f.get("laeuft") else 0)
' | while read -r id bytes running; do
      [[ $id =~ ^[0-9]{8}-[0-9]{6}$ ]] || continue
      have=$(stat -c %s "$OUT/$id.csv.gz" 2>/dev/null || echo 0)
      if [ "$have" != "$bytes" ] || [ "$running" = 1 ]; then
        get "/fahrdaten/$id.csv.gz" "$OUT/$id.csv.gz.part" && mv "$OUT/$id.csv.gz.part" "$OUT/$id.csv.gz"
        get "/fahrdaten/$id.json" "$OUT/$id.json" 2>/dev/null || true
        chmod 600 "$OUT/$id".* 2>/dev/null || true
        echo "geholt: $id ($bytes Bytes)"
      fi
    done
    echo "Fahrdaten in $OUT" ;;
  *) echo "Aufruf: $0 index|schema|pull|csv <id>"; exit 2 ;;
esac
