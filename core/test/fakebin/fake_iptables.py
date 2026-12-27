#!/usr/bin/env python3
"""Testdoppel fuer iptables/ip6tables und *-restore (nur die von Root.firewall genutzten Teile, Tabelle filter).
Zustand je Werkzeug in $FW_STATE/<tool>.json; Protokoll aller Aufrufe in $FW_STATE/calls.
Fehlerinjektion: FW_NO_RESTORE=1 (restore fehlt), FW_NO_W=1 (restore kennt -w nicht), FW_FAIL_APPEND=1 (-A scheitert),
FW_DROP_LOST=1 (restore uebernimmt die DROP-Regel nicht),
FW_DUP=1 (restore leert die bestehende Kette nicht -> doppelte Regeln)."""
import json, os, sys

tool = os.path.basename(sys.argv[0])
base = tool.replace("-restore", "")
st = os.environ["FW_STATE"]
path = os.path.join(st, base + ".json")
state = json.load(open(path)) if os.path.exists(path) else {"INPUT": [], "chains": {}}
args = [a for a in sys.argv[1:]]
with open(os.path.join(st, "calls"), "a") as f:
    f.write(tool + " " + " ".join(args) + "\n")


def save():
    json.dump(state, open(path, "w"))


def norm(spec):
    return " ".join(spec)


if tool.endswith("-restore"):
    if os.environ.get("FW_NO_RESTORE"):
        sys.exit(127)
    if "-w" in args and os.environ.get("FW_NO_W"):
        sys.exit(2)
    if "--noflush" not in args:
        sys.exit(3)
    new = dict(state["chains"])
    for line in sys.stdin.read().splitlines():
        line = line.strip()
        if line in ("*filter", "COMMIT", ""):
            continue
        if line.startswith(":"):
            c = line[1:].split()[0]
            if not (os.environ.get("FW_DUP") and c in new):
                new[c] = []
        elif line.startswith("-A "):
            p = line.split()
            if p[1] not in new:
                sys.exit(1)
            if os.environ.get("FW_DROP_LOST") and p[2:] == ["-j", "DROP"]:
                continue
            new[p[1]].append(norm(p[2:]))
        else:
            sys.exit(1)
    state["chains"] = new          # atomar: alles oder nichts
    save()
    sys.exit(0)

if args and args[0] == "-w":
    args = args[1:]
op, rest = args[0], args[1:]
if op == "-N":
    if rest[0] in state["chains"]:
        sys.exit(1)
    state["chains"][rest[0]] = []
elif op == "-F":
    if rest[0] not in state["chains"]:
        sys.exit(1)
    state["chains"][rest[0]] = []
elif op == "-A":
    if os.environ.get("FW_FAIL_APPEND") or rest[0] not in state["chains"]:
        sys.exit(1)
    state["chains"][rest[0]].append(norm(rest[1:]))
elif op == "-I":
    ch, spec = rest[0], rest[1:]
    if spec and spec[0].isdigit():
        spec = spec[1:]
    (state["INPUT"] if ch == "INPUT" else state["chains"][ch]).insert(0, norm(spec))
elif op == "-C":
    ch, spec = rest[0], norm(rest[1:])
    rules = state["INPUT"] if ch == "INPUT" else state["chains"].get(ch)
    sys.exit(0 if rules is not None and spec in rules else 1)
elif op == "-S":
    ch = rest[0]
    if ch not in state["chains"]:
        sys.exit(1)
    print("-N " + ch)
    for r in state["chains"][ch]:
        print("-A %s %s" % (ch, r))
    sys.exit(0)
else:
    sys.exit(2)
save()
