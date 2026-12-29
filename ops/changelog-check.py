#!/usr/bin/env python3
"""v2.18 Versionsprotokoll-Pruefung: ohne passenden Eintrag im Aenderungsprotokoll wird nichts gebaut/veroeffentlicht.

  python3 -I ops/changelog-check.py [repo]            # prueft <repo>/core (Standard: Repo dieses Skripts)
  python3 -I ops/changelog-check.py [repo] --lines    # gibt die Zeilen aus, die die App an den Renderer schickt
  python3 -I ops/changelog-check.py [repo] --top      # nur der Eintrag der gebauten Version (Release-Notiz)

Quelle: core/src/local/k706/guard/Changelog.java (Block BEGIN-/END-CHANGELOG, Format dort beschrieben).
Verlangt:
  - oberster Eintrag = versionName UND versionCode aus core/AndroidManifest.xml, mit mindestens einem nicht leeren Punkt
  - BuildInfo.java = Manifest (dieselbe Version, die das Radio anzeigt)
  - jede Version mit Titel und mindestens einem Punkt; versionCode streng fallend, Namen eindeutig, Datum gueltig und
    nicht steigend
  - Fahrertext: keine Backslashes/Escapes, keine Commit-Kennungen, Links, Koordinaten, Schluessel oder Dateinamen; nur
    Zeichen der eingebetteten Schrift (ASCII, Umlaute, ss, Halbgeviertstrich, Mittelpunkt, Grad)
Exit 0 = ok, 1 = Befund (Meldung nennt den Grund).
"""
import datetime
import os
import re
import sys

JARGON = re.compile(r"\b(commit|merge|refactor|jni|ndk|egl|fbo|workflow|stacktrace|todo|fixme)\b|\.(java|cpp|h|py|sh|yml)\b"
                    r"|https?:|www\.", re.I)
HASH = re.compile(r"\b(?=[0-9a-f]*[a-f])(?=[0-9a-f]*[0-9])[0-9a-f]{7,40}\b")
COORD = re.compile(r"\b\d{1,3}[.,]\d{4,}\b")
# Zeichen, die die eingebettete Schrift sicher hat (ohne Ausweichschrift; sonst Kaestchen auf dem Radio)
GLYPHS = re.compile("[^ -~\u00e4\u00f6\u00fc\u00c4\u00d6\u00dc\u00df\u2013\u00b7\u00b0]")
SECRET = re.compile(r"[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}|gh[pousr]_|tskey-")
HEAD = re.compile(r"^@ (\d+\.\d+(?:\.\d+)?) \| (\d+) \| (\d{4}-\d{2}-\d{2}) \| (\S.*\S|\S)$")
VNAME = re.compile(r"^\d+\.\d+(?:\.\d+)?$")


def fail(msg):
    print("Versionsprotokoll: " + msg)
    sys.exit(1)


def read(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read()
    except OSError as e:
        fail("nicht lesbar: %s (%s)" % (os.path.basename(path), e.strerror))


def literals(src):
    """String-Literale im Block BEGIN-/END-CHANGELOG (ein Literal je Zeile, keine Escapes)."""
    m = re.search(r"// BEGIN-CHANGELOG\n(.*?)\n\s*// END-CHANGELOG", src, re.S)
    if not m:
        fail("Block BEGIN-CHANGELOG/END-CHANGELOG fehlt in Changelog.java")
    body = m.group(1)
    if "static final String[] TEXT = {" not in body or not re.search(r"\n\s*};\s*$", body):
        fail("Block muss genau 'static final String[] TEXT = { ... };' enthalten")
    out = []
    for n, raw in enumerate(body.split("\n")[1:-1], 1):
        s = raw.strip()
        if not s or s.startswith("//"):
            continue
        lm = re.fullmatch(r'"([^"\\]*)",', s)
        if not lm:
            fail("Zeile %d im Block ist kein einfaches Literal \"...\", (Backslash/Escape oder Code?)" % n)
        out.append(lm.group(1))
    return out


def parse(lines):
    entries = []
    for s in lines:
        if s.startswith("@"):
            h = HEAD.match(s)
            if not h:
                fail("Kopf ungueltig: '%s' (erwartet '@ 2.18.0 | 59 | JJJJ-MM-TT | Titel')" % s[:80])
            try:
                d = datetime.date.fromisoformat(h.group(3))
            except ValueError:
                fail("Datum ungueltig bei %s" % h.group(1))
            entries.append({"name": h.group(1), "code": int(h.group(2)), "date": d, "title": h.group(4), "items": []})
        elif s.startswith("- "):
            if not entries:
                fail("Punkt vor dem ersten Versionskopf")
            entries[-1]["items"].append(s[2:].strip())
        else:
            fail("Zeile weder Kopf '@ ' noch Punkt '- ': '%s'" % s[:60])
    return entries


def manifest(core):
    src = read(os.path.join(core, "AndroidManifest.xml"))
    m = re.search(r'android:versionCode="(\d+)"\s+android:versionName="([^"]+)"', src)
    if not m:
        fail("versionCode/versionName im Manifest nicht gefunden")
    return m.group(2), int(m.group(1))


def check(core):
    vn, vc = manifest(core)
    bi = read(os.path.join(core, "src/local/k706/guard/BuildInfo.java"))
    bn = re.search(r'VERSION = "([^"]+)"', bi); bc = re.search(r"CODE = (\d+);", bi)
    if not bn or not bc or bn.group(1) != vn or int(bc.group(1)) != vc:
        fail("BuildInfo (%s/%s) passt nicht zum Manifest (%s/%d)" % (bn and bn.group(1), bc and bc.group(1), vn, vc))
    if not VNAME.match(vn):
        fail("versionName '%s' hat kein Format x.y[.z]" % vn)
    entries = parse(literals(read(os.path.join(core, "src/local/k706/guard/Changelog.java"))))
    if not entries:
        fail("kein einziger Eintrag")
    top = entries[0]
    if top["name"] != vn or top["code"] != vc:
        mine = [e for e in entries if e["name"] == vn or e["code"] == vc]
        where = " (steht nicht oben)" if mine else ""
        fail("kein Eintrag fuer die gebaute Version %s (versionCode %d)%s – oberster Eintrag ist %s (%d). "
             "Bitte in Changelog.java oben einen Eintrag fuer diese Version schreiben." % (vn, vc, where, top["name"], top["code"]))
    seen = set()
    prev = None
    for e in entries:
        tag = "%s (%d)" % (e["name"], e["code"])
        if e["name"] in seen:
            fail("Version doppelt: " + e["name"])
        seen.add(e["name"])
        if not e["items"] or not all(len(t) >= 10 for t in e["items"]):
            fail("Eintrag %s ohne Punkt oder mit zu kurzem Punkt (mind. 10 Zeichen)" % tag)
        if prev is not None:
            if e["code"] >= prev["code"]:
                fail("versionCode nicht streng fallend bei %s nach %s" % (tag, prev["name"]))
            if e["date"] > prev["date"]:
                fail("Datum steigt bei %s (neueste Version muss oben stehen)" % tag)
        for t in [e["title"]] + e["items"]:
            if len(t) > 160:
                fail("Text zu lang (> 160 Zeichen) bei %s" % tag)
            for rule, rx in (("Entwickler-Jargon/Link/Dateiname", JARGON), ("Commit-Kennung", HASH),
                             ("Koordinate", COORD), ("Schluessel/Token", SECRET),
                             ("Zeichen ausserhalb der eingebetteten Schrift", GLYPHS)):
                if rx.search(t):
                    fail("%s im Fahrertext bei %s" % (rule, tag))
        prev = e
    if top["date"] > datetime.date.today() + datetime.timedelta(days=2):
        fail("Datum der neuesten Version liegt in der Zukunft")
    return vn, vc, entries


def main(argv):
    args = [a for a in argv if not a.startswith("--")]
    root = os.path.abspath(args[0]) if args else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    core = os.path.join(root, "core")
    vn, vc, entries = check(core)
    if "--lines" in argv:
        sys.stdout.write("# %s | %d\n" % (vn, vc))
        sys.stdout.write("\n".join(literals(read(os.path.join(core, "src/local/k706/guard/Changelog.java")))) + "\n")
        return 0
    if "--top" in argv:                                   # Release-Notiz: genau der Eintrag dieser Version
        t = entries[0]
        sys.stdout.write("%s (%s): %s\n" % (t["name"], t["date"].strftime("%d.%m.%Y"), t["title"]))
        sys.stdout.write("".join("- %s\n" % i for i in t["items"]))
        return 0
    n = sum(len(e["items"]) for e in entries)
    print("Versionsprotokoll ok: %s (versionCode %d) mit %d Punkt(en); %d Versionen (%s .. %s), %d Punkte gesamt"
          % (vn, vc, len(entries[0]["items"]), len(entries), entries[-1]["name"], entries[0]["name"], n))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
