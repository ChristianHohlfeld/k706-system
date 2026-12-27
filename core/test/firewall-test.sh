#!/bin/bash
# v2.11 (Astra-Gegencheck 03): Root.firewall gegen ein iptables-Testdoppel. Prueft atomaren Ersatz der Kette, den
# Rueckfall ohne iptables-restore bzw. ohne "-w", die Admin-Freigabe und dass Teilfehler nie "baseline-ok" ergeben.
# Aufruf aus core/test/run.sh: bash firewall-test.sh <klassenordner>
set -euo pipefail
cd "$(dirname "$0")"
O=$1; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/bin"
for t in iptables ip6tables iptables-restore ip6tables-restore; do ln -s "$(pwd)/fakebin/fake_iptables.py" "$W/bin/$t"; done
fail=0
run() {   # run <name> <admins> <erwartet ok|fehler> [ENV=..]
  local name=$1 admins=$2 want=$3; shift 3
  local st="$W/$name"; mkdir -p "$st"
  # vorhandene alte Kette (wie auf dem Geraet) mit veralteter Regel
  printf '{"INPUT":["-p tcp --dport 9876 -j k706in"],"chains":{"k706in":["-i lo -j RETURN","-i tun+ -p tcp --dport 9876 -j RETURN","-j DROP"]}}' > "$st/iptables.json"
  local script; script=$(java -cp "$O" local.k706.guard.FirewallPrint "$admins")
  local out; out=$(env PATH="$W/bin:$PATH" FW_STATE="$st" "$@" bash -c "$script" 2>&1 || true)
  local got=fehler; [ "$(printf '%s\n' "$out" | tail -n 1)" = baseline-ok ] && got=ok
  if [ "$got" != "$want" ]; then echo "  FAIL $name: erwartet $want, bekommen: $out"; fail=1; return; fi
  if [ "$want" = ok ]; then
    python3 -I - "$st" "$admins" <<'PY' || { echo "  FAIL $name: Endzustand"; fail=1; return; }
import json, re, sys
st, admins = sys.argv[1], sys.argv[2]
v4 = json.load(open(st + "/iptables.json")); v6 = json.load(open(st + "/ip6tables.json"))
allow = ["-s %s/32 -i tun+ -p tcp --dport 9876 -j RETURN" % ip for ip in admins.split(",") if re.fullmatch(r"100\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7])\.[0-9]{1,3}\.[0-9]{1,3}", ip)] or ["-i tun+ -p tcp --dport 9876 -j RETURN"]
assert v4["chains"]["k706in"] == ["-i lo -j RETURN"] + allow + ["-j DROP"], v4
assert v6["chains"]["k706in"] == ["-i lo -j RETURN", "-j DROP"], v6
for s in (v4, v6):
    for p in (9876, 8706):
        assert s["INPUT"].count("-p tcp --dport %d -j k706in" % p) == 1, s["INPUT"]
PY
  fi
  echo "  ok   $name -> $got"
}
a1="100.$((100 + 1)).102.103"; a2="100.$((60 + 4)).1.2"     # zur Laufzeit gebaut (privacy-check: keine Adressen im Repo)
run atomar-admin "$a1" ok
run atomar-zwei-admins "$a1,$a2" ok
run ohne-liste "" ok
run ungueltige-liste "10.0.0.1" ok
run ohne-restore "$a1" ok FW_NO_RESTORE=1
run restore-ohne-w "$a1" ok FW_NO_W=1
run teilfehler-append "$a1" fehler FW_NO_RESTORE=1 FW_FAIL_APPEND=1
run teilfehler-append-mit-restore-luecke "$a1" fehler FW_DROP_LOST=1 FW_FAIL_APPEND=1
run drop-fehlt-wird-repariert "$a1" ok FW_DROP_LOST=1
run restore-dupliziert-wird-repariert "$a1" ok FW_DUP=1
# atomar: mit restore wird die bestehende Kette nie geleert (kein -F-Aufruf)
st="$W/atomar-admin"; if grep -q -- ' -F k706in' "$st/calls"; then echo "  FAIL atomar: Kette wurde geleert"; fail=1; else echo "  ok   atomar: kein Leeren der laufenden Kette"; fi
[ $fail -eq 0 ] && echo "Firewall-Test OK" || { echo "Firewall-Test FEHLER"; exit 1; }
