#!/usr/bin/env python3
"""v2.11 Datenschutzpruefung vor jeder Veroeffentlichung (Astra-Gegencheck, Befund 01).

Prueft den TATSAECHLICH versionierten Inhalt (nicht nur .gitignore-Muster):
  python3 -I ops/privacy-check.py              # Arbeitsstand aller versionierten Dateien (CI, vor dem Commit)
  python3 -I ops/privacy-check.py --rev <rev>  # Inhalt eines Commits (vor dem Push, siehe ops/git-hooks/pre-push)

Regeln: Fahrtdateien (Fahrt-JSON/CSV/Index/Exporte, auch ausserhalb der gesperrten Ordner), Fahrt-JSON-Inhalt,
eingebettete Tempolimit-Traces bzw. OSM-Wegkennungen, GPS-Koordinatenpaare, Zugangsdaten (GitHub-/Tailscale-Token,
private Schluessel), Tailscale-Adressen sowie Binaer-/Aufnahme-/Schluesseldateien.

Ausgabe: nur Regelname und ein bereinigter Dateiname (Ziffernfolgen ab 4 Stellen -> #). Kein Trefferinhalt, keine
Zeilennummer mit Inhalt – das Jobprotokoll von GitHub Actions ist oeffentlich. Exit 1 bei mindestens einem Treffer.
"""
import hashlib
import os
import re
import subprocess
import sys

# Audited immutable upstream shader/math coefficients trigger the coordinate heuristic.
# Only this one rule is exempt, and only for the exact reviewed bytes. Any edit fails closed.
KERN_MATH_HASHES = {'core/native/kern/src/gfx/sky.cpp': 'ccf7a3d377dbfa198d2f557d4897cbfc367d6b0dccbcf01f1bd4d9827b210a0e', 'core/native/kern/src/gfx/standard_shader.cpp': '3449883cf6473ac486a0084302b9b965dbd580981815cc531abd1740e8d08868', 'core/native/kern/third_party/musl_math/src/expm1f.c': 'a7d4e8f8b41f04d4b977deb59e6bf96067371387062a5987fcc3b4464f54f5e9'}

PATH_RULES = [
    ("fahrdaten-ordner", re.compile(r"(^|/)(k706-)?fahrdaten/")),
    ("fahrt-datei", re.compile(r"(^|/)\d{8}-\d{6}[^/]*\.(json|csv|gz)$")),
    ("fahrt-export", re.compile(r"\.(csv|gz|gpx|kml|jsonl)$", re.I)),
    ("binaer-oder-schluessel", re.compile(
        r"\.(apk|aab|wav|mp3|log|jks|keystore|p12|pem|key|idsig|dex|class|jar|png|jpg|jpeg|zip)$", re.I)),
]

CONTENT_RULES = [
    ("zugangsdaten", re.compile(
        r"gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{20,}|tskey-[A-Za-z0-9-]{10,}"
        r"|BEGIN [A-Z ]*PRIVATE KEY|AKIA[0-9A-Z]{16}")),
    ("tailscale-adresse", re.compile(
        r"\b100\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7])\.[0-9]{1,3}\.[0-9]{1,3}\b(?!/10)|fd7a:115c:a1e0:[0-9a-f]|\.ts\.net\b")),
    # Fahrt-JSON/Index des Fahrtenbuchs (Java-Quelltext enthaelt die Schluessel nur escaped: \"fahrten\")
    ("fahrt-json", re.compile(r'(?<!\\)"(fahrten|kmIntegriert|laeuft|kmQuelle)"\s*:')),
    # SpeedLimit-Trace "<way> <limit> <score> <marge> <n>kmh ..." und konkrete OSM-Wegkennungen
    ("tempolimit-trace", re.compile(r"\b\d{5,12} (\d{1,3}|-) \d+ (eind|\d+) \d+kmh\b|OSM-Weg\s*\d{5,}|\bway[/ #=]\d{6,}")),
    # Koordinatenpaar mit >= 5 Nachkommastellen (Fahrtenbuch schreibt 5); Grafik-Floats (…f) zaehlen nicht
    ("gps-koordinaten", re.compile(
        r"(?<![\d.])-?\d{1,2}\.\d{5,}(?![\df])\s*[,;\t ]\s*-?\d{1,3}\.\d{5,}(?![\df])")),
]


def sanitize(path):
    return re.sub(r"\d{4,}", "#", path)


def git(*args):
    return subprocess.run(["git", *args], check=True, stdout=subprocess.PIPE).stdout


def files(rev):
    if rev:
        names = git("ls-tree", "-r", "-z", "--name-only", rev).split(b"\0")
    else:
        names = git("ls-files", "-z").split(b"\0")
    return [n.decode("utf-8", "surrogateescape") for n in names if n]


def blobs(rev, names):
    """Inhalte ueber git cat-file --batch (rev) bzw. aus dem Arbeitsbaum (versionierte Dateien, ohne rev)."""
    if not rev:
        for n in names:
            try:
                with open(n, "rb") as f:
                    yield n, f.read()
            except OSError:
                yield n, None
        return
    p = subprocess.Popen(["git", "cat-file", "--batch"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    for n in names:
        p.stdin.write(((rev or "") + ":" + n + "\n").encode("utf-8", "surrogateescape"))
        p.stdin.flush()
        head = p.stdout.readline().split()
        if len(head) < 3 or head[1] != b"blob":
            if len(head) >= 3:
                p.stdout.read(int(head[2]) + 1)
            yield n, None
            continue
        size = int(head[2])
        data = p.stdout.read(size)
        p.stdout.read(1)
        yield n, data
    p.stdin.close()
    p.wait()


def main(argv):
    rev = None
    if len(argv) >= 2 and argv[0] == "--rev":
        rev = argv[1]
    elif argv:
        print("Aufruf: privacy-check.py [--rev <rev>]")
        return 2
    os.chdir(git("rev-parse", "--show-toplevel").decode().strip())
    names = files(rev)
    hits = []
    for n in names:
        for rule, rx in PATH_RULES:
            if rx.search(n):
                hits.append((rule, n))
    for n, data in blobs(rev, names):
        if data is None or b"\0" in data[:8192]:
            continue
        text = data.decode("utf-8", "replace")
        for rule, rx in CONTENT_RULES:
            if rule == "gps-koordinaten" and KERN_MATH_HASHES.get(n) == hashlib.sha256(data).hexdigest():
                continue
            if rule == "tailscale-adresse":
                found = any(m.group(0) and not text[m.end():m.end() + 3] == "/10" for m in rx.finditer(text))
            else:
                found = rx.search(text) is not None
            if found:
                hits.append((rule, n))
    for rule, n in sorted(set(hits)):
        print("privacy-check: Regel %s: %s" % (rule, sanitize(n)))
    if hits:
        print("privacy-check: %d Treffer – Veroeffentlichung gestoppt" % len(set(hits)))
        return 1
    print("privacy-check: ok (%d Dateien%s)" % (len(names), ", " + rev[:12] if rev else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
