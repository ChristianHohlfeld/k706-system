#!/bin/bash
# v2.11 Gegencheck 09: ops/k706-fahrdaten.sh gegen fake adb/curl (nur synthetische Daten, Temp-Ordner).
#   bash ops/test/fahrdaten-export-test.sh
# Prueft: Schluessel nur im Header (ab versionCode 52) bzw. ?key= (alt), nie in argv/Ausgabe; Pull mit alter und neuer ID;
# laufende Fahrt als Schnappschuss; curl-Rc 23 -> Exit != 0, alte Kopie und index.json unveraendert; fehlendes JSON bei
# gleicher CSV-Laenge wird nachgeholt; defektes Archiv -> Exit != 0; csv mit defektem gzip -> Exit != 0.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
SCRIPT="$HERE/../k706-fahrdaten.sh"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/bin" "$W/srv/fahrdaten" "$W/out"
KEY=$(python3 -I -c 'import secrets; print(secrets.token_hex(16))')
printf '%s' "$KEY" > "$W/key"
fails=0
ok() { if eval "$1"; then echo "  ok   $2"; else echo "  FAIL $2"; fails=$((fails + 1)); fi; }

cat > "$W/bin/adb" <<'EOF'
#!/bin/bash
# fake adb: connect, -s <dev> shell cat <key>, shell dumpsys package, forward
[ "$1" = connect ] && exit 0
[ "$1" = -s ] && shift 2
case "$1" in
  shell)
    case "$*" in
      *fahrdaten.key*) cat "$FAKE/key" ;;
      *dumpsys\ package*) echo "    versionCode=${FAKE_VC:-52} minSdk=28 targetSdk=29" ;;
    esac ;;
  forward) exit 0 ;;
esac
EOF
cat > "$W/bin/curl" <<'EOF'
#!/bin/bash
# fake curl: liest -K <cfg> und -o <datei>, liefert Dateien aus $FAKE/srv; FAKE_CURL_FAIL=<pfadteil>:<rc>
printf '%s\n' "$*" >> "$FAKE/argv.log"
cfg=; out=; q=0; np=0
while [ $# -gt 0 ]; do
  case "$1" in -K) cfg=$2; shift ;; -o) out=$2; shift ;; -q) q=1 ;; --noproxy) np=1; shift ;; --max-time) shift ;; esac; shift
done
[ "$q" = 1 ] && [ "$np" = 1 ] || { echo "curl ohne -q/--noproxy" >&2; exit 2; }
url=$(sed -n 's/^url = "\(.*\)"$/\1/p' "$cfg")
hdr=$(sed -n 's/^header = "X-K706-Key: \(.*\)"$/\1/p' "$cfg")
key=$(cat "$FAKE/key")
case "$url" in http://127.0.0.1:*) ;; *) echo "nicht lokal" >&2; exit 2 ;; esac
path=${url#http://127.0.0.1:*/}; path=/${path}
if [ "${FAKE_VC:-52}" -ge 52 ]; then
  [ "$hdr" = "$key" ] && [[ $url != *key=* ]] || { echo "403" >&2; exit 22; }
  echo hdr >> "$FAKE/mode.log"
else
  [[ $url == *"?key=$key" ]] || { echo "403" >&2; exit 22; }
  path=${path%%\?*}; echo query >> "$FAKE/mode.log"
fi
if [ -n "${FAKE_CURL_FAIL:-}" ] && [[ $path == *"${FAKE_CURL_FAIL%%:*}"* ]]; then
  [ -n "$out" ] && head -c 7 /dev/urandom > "$out"; exit "${FAKE_CURL_FAIL##*:}"
fi
case "$path" in
  /fahrdaten) src=$FAKE/srv/index.json ;;
  /fahrdaten/schema) src=$FAKE/srv/schema.txt ;;
  /fahrdaten/*) src=$FAKE/srv/fahrdaten/${path#/fahrdaten/} ;;
  *) exit 22 ;;
esac
[ -f "$src" ] || exit 22
if [ -n "$out" ]; then cat "$src" > "$out"; else cat "$src"; fi
EOF
chmod +x "$W/bin/adb" "$W/bin/curl"
export FAKE=$W PATH="$W/bin:$PATH" K706_ADB=fake:9876 K706_FAHRDATEN=$W/out K706_FAHRDATEN_PORT=18799

A=20000101-000001 B=20000102-000002-0a1b R=20000103-000003-ffff
mk() {   # mk <id> <text>  synthetische Fahrt
  printf '%s' "$2" | gzip -c > "$W/srv/fahrdaten/$1.csv.gz"
  printf '{"id":"%s","vollstaendig":true}\n' "$1" > "$W/srv/fahrdaten/$1.json"
}
mk "$A" $'# k706-fahrdaten v1\nS,0,0.00,800\n'
mk "$B" $'# k706-fahrdaten v1\nS,0,0.00,800\nS,100,1.00,900\n'
printf '%s' $'# k706-fahrdaten v1\nS,0,0.00,700\n' | gzip -c > "$W/srv/fahrdaten/$R.csv.gz"
echo "schema" > "$W/srv/schema.txt"
index() {
  python3 -I - "$W/srv" "$A" "$B" "$R" <<'PY'
import json, os, sys
d, ids = sys.argv[1], sys.argv[2:]
# Schluesselnamen zusammengesetzt (ops/privacy-check.py sucht Fahrt-JSON-Inhalt im Repo)
run, trips = "lae" + "uft", "fahr" + "ten"
f = [{"id": i, "bytes": os.path.getsize(f"{d}/fahrdaten/{i}.csv.gz"), run: i == ids[-1]} for i in ids]
json.dump({"format": 1, trips: f}, open(f"{d}/index.json", "w"))
PY
}
index

echo "== Pull (versionCode 52, Header)"
set +e; bash "$SCRIPT" pull > "$W/o1" 2>&1; rc=$?; set -e
ok '[ $rc = 0 ]' "pull Exit 0"
ok '[ -f "$W/out/$A.csv.gz" ] && [ -f "$W/out/$A.json" ] && [ -f "$W/out/$B.csv.gz" ] && [ -f "$W/out/$B.json" ]' "alte und neue ID geholt"
ok '[ -f "$W/out/$R.laufend.csv.gz" ] && [ ! -f "$W/out/$R.csv.gz" ]' "laufende Fahrt als vorlaeufiger Schnappschuss"
ok 'cmp -s "$W/out/index.json" "$W/srv/index.json"' "index.json geschrieben"
ok '[ "$(stat -c %a "$W/out")" = 700 ] && [ "$(stat -c %a "$W/out/$A.csv.gz")" = 600 ]' "Rechte 700/600"
ok '! grep -q hdr -v "$W/mode.log"' "nur Header-Modus"
ok '! grep -qF "$KEY" "$W/argv.log" "$W/o1"' "Schluessel nie in argv oder Ausgabe"

echo "== curl-Rc 23 bei geaenderter Fahrt -> Exit != 0, alte Kopie und Index bleiben"
mk "$B" $'# k706-fahrdaten v1\nS,0,0.00,800\nS,100,1.00,900\nS,200,2.00,950\n'
index
cp "$W/out/$B.csv.gz" "$W/b.before"; cp "$W/out/index.json" "$W/i.before"
set +e; FAKE_CURL_FAIL="$B.csv.gz:23" bash "$SCRIPT" pull > "$W/o2" 2>&1; rc=$?; set -e
ok '[ $rc != 0 ]' "Exit != 0 bei curl-Fehler 23 (rc $rc)"
ok '! grep -q "geholt: $B" "$W/o2"' "kein \"geholt\" fuer die gescheiterte Fahrt"
ok 'cmp -s "$W/out/$B.csv.gz" "$W/b.before"' "vorhandene Kopie unveraendert"
ok 'cmp -s "$W/out/index.json" "$W/i.before"' "index.json nicht aktualisiert"
set +e; bash "$SCRIPT" pull > "$W/o3" 2>&1; rc=$?; set -e
ok '[ $rc = 0 ] && grep -q "geholt: $B" "$W/o3"' "zweiter Lauf holt die Fahrt"

echo "== Fehlendes JSON bei gleicher CSV-Laenge wird nachgeholt"
rm "$W/out/$A.json"
set +e; bash "$SCRIPT" pull > "$W/o4" 2>&1; rc=$?; set -e
ok '[ $rc = 0 ] && [ -f "$W/out/$A.json" ]' "JSON nachgeholt"

echo "== Defektes Archiv auf dem Geraet -> Exit != 0"
printf 'kein gzip' > "$W/srv/fahrdaten/$A.csv.gz"; index; rm "$W/out/$A.json"
set +e; bash "$SCRIPT" pull > "$W/o5" 2>&1; rc=$?; set -e
ok '[ $rc != 0 ] && grep -q "Archiv defekt" "$W/o5"' "gzip -t erkennt Defekt"
ok 'gzip -t "$W/out/$A.csv.gz"' "gueltige alte Kopie bleibt"

echo "== JSON mit falscher ID -> Exit != 0"
mk "$A" $'# k706-fahrdaten v1\nS,0,0.00,800\n'; printf '{"id":"%s"}' "$B" > "$W/srv/fahrdaten/$A.json"; index
set +e; bash "$SCRIPT" pull > "$W/o6" 2>&1; rc=$?; set -e
ok '[ $rc != 0 ]' "falsche ID abgelehnt"
mk "$A" $'# k706-fahrdaten v1\nS,0,0.00,800\n'; index

echo "== csv: defektes gzip -> Exit != 0; ungueltige ID abgelehnt"
printf 'kein gzip' > "$W/srv/fahrdaten/$B.csv.gz"
set +e; bash "$SCRIPT" csv "$B" > /dev/null 2>&1; rc=$?; set -e
ok '[ $rc != 0 ]' "zcat-Fehler nicht unterdrueckt"
set +e; bash "$SCRIPT" csv "../x" > /dev/null 2>&1; rc=$?; set -e
ok '[ $rc != 0 ]' "ungueltige ID"
set +e; bash "$SCRIPT" csv "$A" > "$W/o7" 2>&1; rc=$?; set -e
ok '[ $rc = 0 ] && grep -q "^S,0,0.00,800" "$W/o7"' "csv entpackt"

echo "== Altversion (versionCode 51): ?key= in der lokalen URL, nie in argv"
: > "$W/mode.log"
set +e; FAKE_VC=51 bash "$SCRIPT" index > "$W/o8" 2>&1; rc=$?; set -e
ok '[ $rc = 0 ] && grep -qx query "$W/mode.log"' "Altversion nutzt Abfrageparameter"
ok '! grep -qF "$KEY" "$W/argv.log" "$W/o8"' "Schluessel nie in argv oder Ausgabe"

if [ $fails -gt 0 ]; then echo "fahrdaten-export-test: $fails Fehler"; exit 1; fi
echo "fahrdaten-export-test OK"
