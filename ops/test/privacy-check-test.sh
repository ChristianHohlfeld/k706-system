#!/bin/bash
# v2.11 Abnahme Befund 01: synthetisches, bereits versioniertes Fahrt-JSON, eingebetteter Trace und ein falsches
# Testtoken stoppen jeweils die Veroeffentlichung; kein Testwert erscheint in der Ausgabe.
# Die Testwerte entstehen erst zur Laufzeit, damit dieses Skript selbst die Pruefung besteht.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
fail=0
run_case() {   # run_case <name> <datei> <inhalt> <geheimer Wert, der nicht in der Ausgabe stehen darf>
  local name=$1 file=$2 content=$3 secret=$4 r="$W/$1"
  git init -q "$r"; git -C "$r" config user.email t@example.invalid; git -C "$r" config user.name t
  echo "sauber" > "$r/README.md"; git -C "$r" add README.md; git -C "$r" commit -qm init
  (cd "$r" && python3 -I "$here/privacy-check.py" >/dev/null) || { echo "FAIL $name: sauberer Stand abgelehnt"; fail=1; return; }
  mkdir -p "$r/$(dirname "$file")"; printf '%s\n' "$content" > "$r/$file"
  git -C "$r" add -f "$file"; git -C "$r" commit -qm "$name"
  for mode in "" "--rev HEAD"; do
    set +e; out=$(cd "$r" && python3 -I "$here/privacy-check.py" $mode 2>&1); rc=$?; set -e
    if [ $rc -eq 0 ]; then echo "FAIL $name ($mode): nicht gestoppt"; fail=1; fi
    if printf '%s' "$out" | grep -qF -- "$secret"; then echo "FAIL $name ($mode): Testwert in der Ausgabe"; fail=1; fi
  done
  echo "ok   $name gestoppt, Ausgabe ohne Testwert"
}
day=2005; tok="gh""p_$(head -c 36 /dev/zero | tr '\0' 'Q')"
way=$((40000000 + 1234567)); trip="${day}0101-010203"
run_case fahrt-json "x/$trip.json" "{\"id\":\"$trip\",\"kmIntegriert\":1.5,\"laeuft\":false}" "$trip"
run_case trace "docs/notiz.md" "Trace: $way 130 9 eind 103kmh bestaetige 130 | $way 130 9 eind 104kmh" "$way"
run_case token "core/x.txt" "token=$tok" "$tok"
run_case koordinaten "docs/punkt.md" "Fix bei 48.$((12345 + 11111)), 9.$((54321 + 11111))" "$((12345 + 11111))"
# Hook: Push eines Commits mit Testtoken wird lokal gestoppt
r="$W/hook"; git init -q "$r"; git -C "$r" config user.email t@example.invalid; git -C "$r" config user.name t
printf 'token=%s\n' "$tok" > "$r/a.txt"; git -C "$r" add a.txt; git -C "$r" commit -qm x
mkdir -p "$r/ops"; cp "$here/privacy-check.py" "$r/ops/"
set +e; out=$(cd "$r" && printf 'refs/heads/main %s refs/heads/main %s\n' "$(git rev-parse HEAD)" 0000000000000000000000000000000000000000 | bash "$here/git-hooks/pre-push" 2>&1); rc=$?; set -e
if [ $rc -eq 0 ] || printf '%s' "$out" | grep -qF -- "$tok"; then echo "FAIL pre-push"; fail=1; else echo "ok   pre-push stoppt den Push"; fi
[ $fail -eq 0 ] && echo "privacy-check-test OK" || { echo "privacy-check-test FEHLER"; exit 1; }
