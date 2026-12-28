#!/bin/bash
# v2.14: Root.FACTORY_DOOR_OFF gegen ein "settings"-Testdoppel. Prueft: setzt KeyDoorNotShow=1 (auch nach Werks-
# Zuruecksetzen auf 0), schreibt nichts, wenn schon 1, gibt den Wert danach aus und fasst nur diesen einen Schluessel an.
# Aufruf aus core/test/run.sh: bash door-popup-test.sh <klassenordner>
set -euo pipefail
O=$1; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/bin"
cat > "$W/bin/settings" <<'SH'
#!/bin/bash
# settings get|put system <key> [value] – Zustand als Dateien in $ST, jeder Aufruf wird protokolliert
echo "$*" >> "$ST/log"
[ "$2" = system ] || { echo "falsche Tabelle: $2" >&2; exit 2; }
case $1 in
  get) [ -f "$ST/$3" ] && cat "$ST/$3" || echo null ;;
  put) printf '%s\n' "$4" > "$ST/$3" ;;
  *) exit 2 ;;
esac
SH
chmod +x "$W/bin/settings"
script=$(java -cp "$O" local.k706.guard.DoorPopupPrint)
fail=0
for start in none 0 1; do
  ST="$W/$start"; mkdir -p "$ST"; [ "$start" = none ] || echo "$start" > "$ST/KeyDoorNotShow"
  out=$(env PATH="$W/bin:$PATH" ST="$ST" bash -c "$script" 2>&1)
  puts=$(grep -c '^put' "$ST/log" || true)
  keys=$(awk '{print $3}' "$ST/log" | sort -u)
  want_puts=1; [ "$start" = 1 ] && want_puts=0
  if [ "$out" != 1 ] || [ "$(cat "$ST/KeyDoorNotShow")" != 1 ] || [ "$puts" != "$want_puts" ] || [ "$keys" != KeyDoorNotShow ]; then
    echo "  FAIL Start $start: Ausgabe '$out', Schreibvorgaenge $puts (erwartet $want_puts), Schluessel $keys"; fail=1
  fi
done
[ $fail = 0 ] || exit 1
echo "Werks-Tuer-Popup: KeyDoorNotShow idempotent auf 1 (Start leer/0/1), nur Settings.System, ein Schluessel"
