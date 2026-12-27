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
# v2.11 (Gegencheck 03/09): Der Schluessel geht ab App-versionCode 52 nur im Header "X-K706-Key" (nie in URL, Kommandozeile
# oder Ausgabe; curl liest ihn aus einer Konfigurationsdatei im privaten Temp-Ordner, umask 077, ohne fremde .curlrc,
# ohne Proxy, nur 127.0.0.1). Fuer aeltere App-Versionen (< 52) noch ?key= in der lokalen URL.
# pull: jede Datei erst in eine Temp-Datei, abgeschlossene Fahrten werden geprueft (Laenge, gzip -t, JSON mit passender ID),
# eine vorhandene gueltige Kopie bleibt bis zum Erfolg erhalten, index.json wird zuletzt geschrieben, jeder Fehler ergibt
# Exit != 0. Die laufende Fahrt wird als vorlaeufiger Schnappschuss <id>.laufend.csv.gz abgelegt.
# Das Skript legt nichts im Repository ab (Zielordner ausserhalb jedes Git-Arbeitsbaums, Rechte 700). Kein Timer, kein Push.
set -euo pipefail
umask 077
cd "$(dirname "$0")"
DEV=$(bash ./k706-device.sh) || { echo "K706 nicht gefunden (Tailscale)" >&2; exit 1; }
ADB=(timeout 20 adb -s "$DEV")
PORT=${K706_FAHRDATEN_PORT:-18707}
OUT=${K706_FAHRDATEN:-$HOME/k706-fahrdaten}
ID_RE='^[0-9]{8}-[0-9]{6}(-[0-9a-f]{4})?$'
cmd=${1:-index}

TMPD=$(mktemp -d); chmod 700 "$TMPD"
trap 'rm -rf "$TMPD"' EXIT
timeout 10 adb connect "$DEV" >/dev/null 2>&1 || true
KEY=$("${ADB[@]}" shell cat /data/user_de/0/local.k706.guard/files/fahrdaten.key 2>/dev/null | tr -dc '0-9a-f')
[ ${#KEY} -eq 32 ] || { echo "Schluessel nicht lesbar (K706 offline oder Version < 2.8.0)" >&2; exit 1; }
VC=$("${ADB[@]}" shell dumpsys package local.k706.guard 2>/dev/null | grep -m1 -oE 'versionCode=[0-9]+' | grep -oE '[0-9]+' || true)
VC=${VC:-0}
"${ADB[@]}" forward "tcp:$PORT" tcp:8706 >/dev/null
trap 'rm -rf "$TMPD"; "${ADB[@]}" forward --remove "tcp:$PORT" >/dev/null 2>&1 || true' EXIT

get() {   # get <pfad> <datei> – Schluessel nur in der curl-Konfiguration im privaten Temp-Ordner
  local url="http://127.0.0.1:$PORT$1"
  {
    if [ "$VC" -ge 52 ]; then
      printf 'url = "%s"\n' "$url"
      printf 'header = "X-K706-Key: %s"\n' "$KEY"
    else
      printf 'url = "%s?key=%s"\n' "$url" "$KEY"
    fi
  } > "$TMPD/cfg"
  curl -q -sS -f --noproxy '*' --max-time "${3:-600}" -K "$TMPD/cfg" -o "$2"
}

# gueltige abgeschlossene Fahrt? <csv.gz> <json> <id> <bytes laut index>
valid_trip() {
  [ "$(stat -c %s "$1" 2>/dev/null || echo -1)" = "$4" ] || { echo "  $3: Laenge passt nicht" >&2; return 1; }
  gzip -t "$1" 2>/dev/null || { echo "  $3: Archiv defekt (gzip -t)" >&2; return 1; }
  python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1], encoding="utf-8"))
sys.exit(0 if isinstance(d, dict) and d.get("id") == sys.argv[2] else 1)
' "$2" "$3" 2>/dev/null || { echo "  $3: Zusammenfassung ungueltig" >&2; return 1; }
}

case "$cmd" in
  index) get /fahrdaten "$TMPD/i.json" 60; cat "$TMPD/i.json" ;;
  schema) get /fahrdaten/schema "$TMPD/s.txt" 60; cat "$TMPD/s.txt" ;;
  csv)
    id=${2:?id fehlt}; [[ $id =~ $ID_RE ]] || { echo "id ungueltig" >&2; exit 1; }
    get "/fahrdaten/$id.csv.gz" "$TMPD/f.gz"; zcat "$TMPD/f.gz" ;;
  pull)
    # Nie in einen Git-Arbeitsbaum (das Repo ist oeffentlich)
    mkdir -p "$OUT"; chmod 700 "$OUT"
    if git -C "$OUT" rev-parse --is-inside-work-tree >/dev/null 2>&1; then echo "Zielordner $OUT liegt in einem Git-Arbeitsbaum – abgebrochen" >&2; exit 1; fi
    get /fahrdaten "$TMPD/index.json" 60
    list=$(python3 -I -c '
import json, sys
for f in json.load(open(sys.argv[1], encoding="utf-8")).get("fahrten", []):
    print(f["id"], int(f["bytes"]), 1 if f.get("laeuft") else 0)
' "$TMPD/index.json") || { echo "Index ungueltig" >&2; exit 1; }
    fail=0; n=0
    while read -r id bytes running; do
      [ -n "$id" ] || continue
      [[ $id =~ $ID_RE ]] || { echo "  unbekannte ID uebersprungen" >&2; fail=1; continue; }
      if [ "$running" = 1 ]; then
        # laufende Fahrt: vorlaeufiger Schnappschuss, eigener Name (wird bei Fahrtende durch die gepruefte Fahrt ersetzt)
        if get "/fahrdaten/$id.csv.gz" "$TMPD/$id.part" && gzip -t "$TMPD/$id.part" 2>/dev/null; then
          mv -f "$TMPD/$id.part" "$OUT/$id.laufend.csv.gz"; echo "Schnappschuss: $id (laeuft, vorlaeufig)"; n=$((n + 1))
        else echo "FEHLER: $id (laufend) nicht geholt" >&2; fail=1; fi
        continue
      fi
      have=$(stat -c %s "$OUT/$id.csv.gz" 2>/dev/null || echo -1)
      if [ "$have" = "$bytes" ] && [ -s "$OUT/$id.json" ] && valid_trip "$OUT/$id.csv.gz" "$OUT/$id.json" "$id" "$bytes" 2>/dev/null; then
        rm -f "$OUT/$id.laufend.csv.gz"; continue
      fi
      if get "/fahrdaten/$id.csv.gz" "$TMPD/$id.csv.gz" && get "/fahrdaten/$id.json" "$TMPD/$id.json" 60 \
         && valid_trip "$TMPD/$id.csv.gz" "$TMPD/$id.json" "$id" "$bytes"; then
        mv -f "$TMPD/$id.csv.gz" "$OUT/$id.csv.gz"; mv -f "$TMPD/$id.json" "$OUT/$id.json"
        rm -f "$OUT/$id.laufend.csv.gz"
        echo "geholt: $id ($bytes Bytes)"; n=$((n + 1))
      else
        echo "FEHLER: $id nicht geholt (vorhandene Kopie bleibt unveraendert)" >&2; fail=1
        rm -f "$TMPD/$id.csv.gz" "$TMPD/$id.json"
      fi
    done <<< "$list"
    if [ "$fail" != 0 ]; then echo "Fahrdaten unvollstaendig geholt ($n ok) – index.json nicht aktualisiert" >&2; exit 1; fi
    mv -f "$TMPD/index.json" "$OUT/index.json"
    echo "Fahrdaten in $OUT ($n neu/aktualisiert)" ;;
  *) echo "Aufruf: $0 index|schema|pull|csv <id>" >&2; exit 2 ;;
esac
