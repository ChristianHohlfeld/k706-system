#!/bin/bash
# v2.11 Lesender Zugriff von mag auf den K706-HTTP-Dienst (nur Loopback 127.0.0.1:8706 auf dem Radio).
#   bash ops/k706-state.sh                    # /state als JSON
#   bash ops/k706-state.sh '/state?diag=1'    # zusaetzlich Medien, Tempolimit-Trace, Rohframes (gezielte Diagnose)
#   bash ops/k706-state.sh /dash.png > d.png  # Dashboard, auf dem Geraet offscreen gerendert
# Weg (unveraendert): Root-ADB (K706_ADB=<ip>:9876 oder Tailscale-Peer "K706") -> "adb forward tcp:18706 tcp:8706"
# -> curl auf 127.0.0.1:18706. Ab 2.11 verlangt der Dienst den Zugangsschluessel im Header X-K706-Key (Gegencheck 03).
# Der Schluessel (files/fahrdaten.key) wird per Root-ADB gelesen und nur in einer curl-Konfigurationsdatei in einem
# privaten Temp-Ordner (umask 077) abgelegt: nie ausgegeben, nie in URL oder Kommandozeile, keine fremde .curlrc, kein Proxy.
# Der Forward bleibt bestehen (wie bisher fuer Ad-hoc-Abfragen); entfernen: adb -s <geraet> forward --remove tcp:18706
set -euo pipefail
umask 077
here=$(cd "$(dirname "$0")" && pwd)
DEV=${K706_ADB:-}
[ -n "$DEV" ] || DEV=$(bash "$here/k706-device.sh") || { echo "K706 nicht gefunden (Tailscale)" >&2; exit 1; }
PORT=${K706_STATE_PORT:-18706}
path=${1:-/state}
[[ $path =~ ^/[A-Za-z0-9._/?=\&-]*$ ]] || { echo "Pfad ungueltig" >&2; exit 2; }
ADB=(timeout 20 adb -s "$DEV")
timeout 10 adb connect "$DEV" >/dev/null 2>&1 || true
KEY=$("${ADB[@]}" shell cat /data/user_de/0/local.k706.guard/files/fahrdaten.key 2>/dev/null | tr -dc '0-9a-f') || KEY=""
"${ADB[@]}" forward "tcp:$PORT" tcp:8706 >/dev/null
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
printf 'url = "http://127.0.0.1:%s%s"\n' "$PORT" "$path" > "$T/cfg"
if [ ${#KEY} -eq 32 ]; then printf 'header = "X-K706-Key: %s"\n' "$KEY" >> "$T/cfg"; else echo "Hinweis: kein Zugangsschluessel lesbar (Version < 2.11 braucht keinen)" >&2; fi
KEY=
curl -q -sS -f --noproxy '*' --max-time "${K706_STATE_TIMEOUT:-20}" -K "$T/cfg"
