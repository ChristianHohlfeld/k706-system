#!/bin/bash
# v2.18 Abnahme Versionsprotokoll: der echte Stand besteht; eine Version ohne (passenden, nicht leeren) Eintrag und
# kaputte Eintraege halten ops/changelog-check.py an (= kein build-check, kein Release). Arbeitet auf Kopien in mktemp.
set -euo pipefail
here=$(cd "$(dirname "$0")/../.." && pwd)
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
G=core/src/local/k706/guard
fail=0
fresh() {   # fresh <name>: Kopie von Manifest, BuildInfo und Changelog unter $W/<name>
  local r="$W/$1"; mkdir -p "$r/$G"
  cp "$here/core/AndroidManifest.xml" "$r/core/"; cp "$here/$G/BuildInfo.java" "$here/$G/Changelog.java" "$r/$G/"
  echo "$r"
}
bump() {    # bump <repo> <name> <code>: Manifest und BuildInfo auf eine neue Version (wie bei jedem Release)
  sed -i -E "s/android:versionCode=\"[0-9]+\" android:versionName=\"[^\"]+\"/android:versionCode=\"$3\" android:versionName=\"$2\"/" "$1/core/AndroidManifest.xml"
  sed -i -E "s/VERSION = \"[^\"]+\"/VERSION = \"$2\"/; s/CODE = [0-9]+;/CODE = $3;/" "$1/$G/BuildInfo.java"
}
entry() {   # entry <repo> <zeilen...>: Zeilen oben in den Block einfuegen
  local r=$1; shift; local ins=""
  for l in "$@"; do ins+="        \"$l\","$'\n'; done
  python3 -I -c 'import sys; p,i=sys.argv[1],sys.argv[2]; s=open(p,encoding="utf-8").read(); k="TEXT = {\n"; open(p,"w",encoding="utf-8").write(s.replace(k,k+i,1))' "$r/$G/Changelog.java" "$ins"
}
expect() {  # expect <ok|fail> <name> <repo> [Text in der Meldung]
  set +e; out=$(python3 -I "$here/ops/changelog-check.py" "$3" 2>&1); rc=$?; set -e
  if [ "$1" = ok ] && [ $rc -ne 0 ]; then echo "FAIL $2: abgelehnt: $out"; fail=1; return; fi
  if [ "$1" = fail ] && [ $rc -eq 0 ]; then echo "FAIL $2: nicht gestoppt"; fail=1; return; fi
  if [ -n "${4:-}" ] && ! printf '%s' "$out" | grep -qF -- "$4"; then echo "FAIL $2: Meldung ohne '$4': $out"; fail=1; return; fi
  echo "ok   $2 -> $out"
}
v=$(grep -oE 'VERSION = "[^"]+"' "$here/$G/BuildInfo.java" | cut -d'"' -f2); c=$(grep -oE 'CODE = [0-9]+' "$here/$G/BuildInfo.java" | grep -oE '[0-9]+')
n=$((c + 1)); d=$(sed -nE 's/^ *"@ [^|]+\| [0-9]+ \| ([0-9-]+) \|.*/\1/p' "$here/$G/Changelog.java" | head -1)
r=$(fresh echt);           expect ok   "echter Stand $v ($c)" "$r"
r=$(fresh ohne);           bump "$r" 9.9.9 "$n"; expect fail "neue Version ohne Eintrag" "$r" "kein Eintrag fuer die gebaute Version 9.9.9"
r=$(fresh mit);            bump "$r" 9.9.9 "$n"; entry "$r" "@ 9.9.9 | $n | $d | Test" "- Ein verstaendlicher Punkt fuer den Fahrer."
                           expect ok   "neue Version mit Eintrag" "$r"
r=$(fresh leer);           bump "$r" 9.9.9 "$n"; entry "$r" "@ 9.9.9 | $n | $d | Test"; expect fail "Eintrag ohne Punkt" "$r" "ohne Punkt"
r=$(fresh kurz);           bump "$r" 9.9.9 "$n"; entry "$r" "@ 9.9.9 | $n | $d | Test" "- kurz"; expect fail "nur leerer/kurzer Punkt" "$r" "zu kurzem Punkt"
r=$(fresh code);           bump "$r" 9.9.9 "$n"; entry "$r" "@ 9.9.9 | $c | $d | Test" "- Ein verstaendlicher Punkt fuer den Fahrer."
                           expect fail "Eintrag mit falschem versionCode" "$r" "kein Eintrag fuer die gebaute Version"
r=$(fresh unten);          bump "$r" 9.9.9 "$n"; python3 -I -c 'import sys; p=sys.argv[1]; s=open(p,encoding="utf-8").read(); k="    };\n    // END-CHANGELOG"; open(p,"w",encoding="utf-8").write(s.replace(k,"        \"@ 9.9.9 | 1 | 2026-01-01 | Test\",\n        \"- Ein verstaendlicher Punkt fuer den Fahrer.\",\n"+k,1))' "$r/$G/Changelog.java"
                           expect fail "Eintrag nicht oben" "$r" "steht nicht oben"
r=$(fresh buildinfo);      sed -i -E "s/CODE = [0-9]+;/CODE = $n;/" "$r/$G/BuildInfo.java"; expect fail "BuildInfo weicht vom Manifest ab" "$r" "BuildInfo"
h="abc$((1000 + 234))f"
r=$(fresh jargon);         bump "$r" 9.9.9 "$n"; entry "$r" "@ 9.9.9 | $n | $d | Test" "- Behoben in $h und mehr."; expect fail "Commit-Kennung im Text" "$r" "Commit-Kennung"
r=$(fresh escape);         bump "$r" 9.9.9 "$n"; entry "$r" "@ 9.9.9 | $n | $d | Test" '- Ein Punkt mit '"$(printf '\\')"'n Zeilenumbruch fuer den Fahrer.'; expect fail "Escape im Literal" "$r" "Backslash"
r=$(fresh datum);          bump "$r" 9.9.9 "$n"; entry "$r" "@ 9.9.9 | $n | 2020-01-01 | Test" "- Ein verstaendlicher Punkt fuer den Fahrer."; expect fail "aelteres Datum oben" "$r" "Datum steigt"
q=$(printf '\xe2\x80\x9e')
r=$(fresh glyphe);         bump "$r" 9.9.9 "$n"; entry "$r" "@ 9.9.9 | $n | $d | Test" "- Ein Punkt mit ${q}Anfuehrung fuer den Fahrer."; expect fail "Zeichen ohne Glyphe" "$r" "eingebetteten Schrift"
[ $fail -eq 0 ] && echo "changelog-check-test OK" || { echo "changelog-check-test FEHLER"; exit 1; }
