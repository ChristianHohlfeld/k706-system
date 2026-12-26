# K706 System

Privates Repository für das einheitliche K706-Autoradio-System (Android 10, Unisoc UIS7862):
Wächter-Dienst, CAN-Dashboard, Mikrofon-Tuning und automatisches Update.

**Dieses Repository ist privat.** Keine Tailscale-IP-Adressen, Schlüssel, APKs, OEM-APKs,
Aufnahmen oder Logs committen. Die Geräteadresse wird zur Laufzeit über den Tailscale-Namen
`K706` ermittelt (`ops/k706-device.sh`).

## Inhalt

| Pfad | Inhalt |
|---|---|
| `core/` | Quellcode des Pakets `local.k706.guard` (Wächter, CAN/MCU-Leser, GPS, Dashboard, HTTP 8706, Root-Hook), `AndroidManifest.xml`, `build.sh` |
| `k706_server.sh` | Abfrage von mag aus: `state`, `png`, `watch` |
| `mic/` | Mikrofon-Tuning (Stand während der laufenden Arbeit, Momentaufnahme): `apply.sh`, Audio-Konfiguration, `rollback.sh`, Messwerkzeug `rec/` |
| `rollback/` | Quellcode des Wächters aus Schritt 1 (Rückweg) |
| `docs/` | README Schritt 1 und 2, Übergabe an ChatGPT Astra |
| `ops/auto-update.sh` | Auto-Pull und Auto-Deploy auf mag |
| `ops/systemd/` | systemd-User-Timer (alle 2 Minuten) |
| `.github/workflows/build-check.yml` | CI-Prüfung für Pushes und Pull Requests |

Der Signaturschlüssel `core/guard.jks` liegt nur lokal auf mag und ist per `.gitignore` ausgeschlossen.
Updates müssen mit genau diesem Schlüssel signiert sein, sonst verweigert Android die Installation.

Bauen (auf mag): `cd core && bash build.sh`

## Zusammenarbeit über GitHub (Claude Opus 5.5 und ChatGPT Astra)

1. `main` ist der Stand, der auf dem K706 läuft. Direkt auf `main` wird nicht gearbeitet.
2. Jede Änderung kommt auf einen eigenen Branch, z. B. `claude/...` oder `astra/...`, und wird als Pull Request gegen `main` geöffnet.
3. Die CI (`build-check`) prüft Shell-Syntax, dass keine Binärdateien oder Schlüssel eingecheckt sind, und dass Quellen und Manifest vorhanden sind.
4. Die jeweils andere Seite prüft den Pull Request (Code und Optik). Erst nach Freigabe wird er in `main` gemergt.
5. Nach dem Merge holt mag den neuen Stand selbst und spielt ihn auf das K706.

## Automatisches Update

- systemd-User-Timer `k706-auto-update.timer` auf mag, Start 1 Minute nach dem Boot, danach alle 2 Minuten.
- Jeder Lauf: `ops/auto-update.sh`
  1. `git fetch origin main`
  2. Ist der Checkout auf `main`, sauber und hinter `origin/main`, wird per Fast-Forward aktualisiert. Lokale Änderungen, andere Branches oder ein vorausgelaufener lokaler Stand werden nie überschrieben.
  3. Ist `origin/main` ungleich `.last_deployed_sha`:
     - `core/` seit dem deployten Commit unverändert: nur den Commit eintragen.
     - `core/` geändert: `core/build.sh`, Signatur prüfen, installierte APK als Rückweg sichern, `adb install -r` über Tailscale (ADB 9876), danach prüfen: installierte APK identisch, `GuardService` läuft, `/state` liefert gültiges JSON.
     - Schlägt Installation oder Prüfung fehl, wird die vorherige APK wieder installiert (`adb install -r -d`) und dieser Commit in `.last_failed_sha` vermerkt, damit er nicht in einer Schleife neu versucht wird. Ein neuer Commit auf `main` hebt das auf.
  4. Ist das K706 offline oder beschäftigt (Telefongespräch, Mikrofon-Aufnahme), wird nichts eingetragen. Der nächste Lauf versucht es erneut, sobald das Gerät wieder da ist.
- Protokoll: `/home/chris/k706-system/auto-update.log` (wird bei über 1 MB gekürzt).
- Probelauf: `ops/auto-update.sh --dry-run`
- Status: `systemctl --user status k706-auto-update.timer`

Mikrofon-Dateien unter `mic/` werden vom Auto-Update nicht automatisch auf das Gerät gespielt.
