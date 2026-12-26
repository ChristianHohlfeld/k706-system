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
| `ops/k706-device.sh` | ermittelt die ADB-Adresse des K706 zur Laufzeit aus Tailscale |
| `ops/systemd/`, `ops/install-timer.sh` | systemd-User-Timer (alle 2 Minuten) und Installation |
| `ops/test/simulate.sh` | Simulationstest des Auto-Updates mit nachgebildetem Gerät (fasst das K706 nicht an) |
| `ops/ci-build.sh` | APK-Probebau in der CI (Runner-SDK, Wegwerf-Schlüssel) |
| `.github/workflows/build-check.yml` | CI-Prüfung für Pushes und Pull Requests |

Der Signaturschlüssel `core/guard.jks` liegt nur lokal auf mag und ist per `.gitignore` ausgeschlossen.
Updates müssen mit genau diesem Schlüssel signiert sein, sonst verweigert Android die Installation.

Bauen (auf mag): `cd core && bash build.sh`

## Zusammenarbeit über GitHub (Claude Opus 5.5 und ChatGPT Astra)

`main` ist der Stand, der auf dem K706 läuft. **Alles, was auf `main` landet, spielt mag innerhalb von
etwa 2 Minuten automatisch auf das Auto.** Deshalb gilt:

1. Direkt auf `main` wird nicht gearbeitet. Jede Änderung kommt auf einen eigenen Branch
   (`claude/<thema>` für Claude Opus 5.5, `astra/<thema>` für ChatGPT Astra) und wird als Pull Request gegen `main` geöffnet.
2. Die CI (`build-check`) muss grün sein:
   - **hygiene**: `bash -n` + `shellcheck` (Fehlerstufe) für alle Skripte; keine APKs, Schlüssel, Aufnahmen,
     Logs oder Bilder im Repo; keine Tailscale-Adressen, Tokens oder privaten Schlüssel; Laufzeitdateien sind ignoriert.
   - **android-build**: `core/` und `rollback/schritt1-guard/` werden mit dem Android-10-SDK (API 29) wirklich
     gebaut (javac, d8, aapt2, Signatur mit Wegwerf-Schlüssel); Paketname und versionCode werden geprüft.
     Das CI-APK wird weder veröffentlicht noch installiert.
3. Die jeweils andere Seite prüft den Pull Request (Code und Optik). Astra ist nicht im Tailnet und arbeitet nur über
   GitHub; Rückmeldungen laufen über PR-Kommentare oder über Chris.
4. Erst nach Freigabe durch Chris bzw. die prüfende Seite wird gemergt (Merge-Commit oder Squash, **nie Force-Push auf `main`**).
5. Nach dem Merge holt mag den neuen Stand selbst und spielt ihn auf das K706 (siehe unten). Ergebnis steht in `auto-update.log`.
6. Wer eine Änderung zurücknehmen will, macht einen Revert-PR. Der Revert ist ein neuer Commit und wird genauso deployt.

Hinweise für Änderungen an `core/`:
- `versionCode` in `core/AndroidManifest.xml` darf nicht sinken (das Auto-Update verweigert Downgrades).
  Für jede inhaltliche Änderung `versionCode`/`versionName` erhöhen, damit man im Log und auf dem Gerät sieht, was läuft.
- Paketname bleibt `local.k706.guard`, signiert wird ausschließlich auf mag mit `core/guard.jks`.
- Mikrofon-Dateien unter `mic/` werden vom Auto-Update **nicht** auf das Gerät gespielt.

## Automatisches Update (mag)

systemd-User-Timer `k706-auto-update.timer`: 1 Minute nach dem Boot, danach alle 2 Minuten `ops/auto-update.sh`.

Ablauf eines Laufs:
1. `git fetch origin main`. Ist GitHub nicht erreichbar, wird mit dem zuletzt geholten Stand weitergemacht.
2. Der Checkout `/home/chris/k706-system` wird per Fast-Forward auf `origin/main` gebracht, **nur** wenn er auf `main`
   steht, keine lokalen Änderungen an versionierten Dateien hat und echt dahinter liegt. Sonst passiert gar nichts
   (kein Update, kein Deploy), und das steht im Log. Nach dem Fast-Forward startet sich das Skript neu, damit eine neue
   Version des Skripts sofort gilt.
3. Ist `origin/main` gleich `.last_deployed_sha`: fertig.
4. Ist der Commit schon einmal gescheitert (`.last_failed_sha`): kein neuer Versuch. Erst ein neuer Commit auf `main` wird wieder versucht.
5. `core/` seit dem deployten Commit unverändert: Commit wird nur eingetragen, das Gerät wird nicht angefasst.
6. `core/` geändert:
   - Warten, bis das K706 über Tailscale erreichbar **und frei** ist. „Nicht frei“ heißt: Telefonat oder Klingeln
     (Telefonie-Status, Audio-Modus, Audio-Fokus oder Wiedergabe mit Sprach-/Klingelton-Nutzung), laufende
     Mikrofon-Aufnahme, Mikrofon-Werkzeug (`Rec`, `k706-mic`) auf dem Gerät, eine andere `adb shell/install/push/pull`-Sitzung
     von mag zum K706 oder die Datei `.deploy-hold`. Dann wird nichts eingetragen, der nächste Lauf versucht es erneut.
   - Bauen des **exakten Commits** aus einem sauberen `git archive`-Export in einem Temp-Verzeichnis, mit `core/guard.jks`.
     Fehlt der Schlüssel oder fehlen die Build-Werkzeuge, wird abgebrochen (es wird nie ein neuer Schlüssel erzeugt).
   - Vorprüfungen ohne Gerätänderung: Signatur gültig, Zertifikat **gleich dem installierten**, Paketname, kein
     versionCode-Downgrade. Ist die gebaute APK inhaltlich identisch mit der installierten (dex, Manifest, Ressourcen),
     wird nur eingetragen, nicht installiert.
   - Installierte APK als Rückweg sichern (`.deploy-backup/previous.apk`), Freiheit noch einmal prüfen, `adb install -r`.
   - Prüfen: installierte APK bytegleich mit der gebauten, `GuardService` läuft, `/state` liefert gültiges JSON
     (über eine freie lokale Portweiterleitung, `k706_server.sh` wird nicht gestört). Lief das Dashboard vorher im
     Vordergrund, wird es wieder nach vorne geholt.
   - Schlägt Installation oder Prüfung fehl: vorherige APK zurück (`adb install -r -d`), GuardService starten,
     `/state` prüfen, Dashboard zurückholen, Commit in `.last_failed_sha` eintragen.
7. Erfolgreiche Deploys: `.last_deployed_sha` = Commit, Kopie unter `.deploy-backup/deployed-<sha>.apk` (die letzten 5).

Bedienung:

| Was | Befehl |
|---|---|
| Status Timer | `systemctl --user list-timers k706-auto-update.timer` |
| Protokoll | `tail -f /home/chris/k706-system/auto-update.log` (wird bei über 1 MB gekürzt; sich wiederholende Wartemeldungen nur einmal pro Stunde) |
| Probelauf | `ops/auto-update.sh --dry-run` (baut bei `core/`-Änderung im Temp-Verzeichnis und prüft vor, installiert nichts, ändert keinen Zustand) |
| Deploys pausieren | `touch /home/chris/k706-system/.deploy-hold`, fortsetzen: `rm .deploy-hold` |
| Timer installieren/aktualisieren | `ops/install-timer.sh` |
| Simulationstest | `ops/test/simulate.sh` (ca. 2 Minuten, nachgebildetes Gerät, echte Builds) |
| Fehlgeschlagenen Commit erneut versuchen | `rm .last_failed_sha` |

Manueller Rückweg, falls das Auto-Update selbst nicht zurückkommt:
`adb -s "$(ops/k706-device.sh)" install -r -d .deploy-backup/previous.apk`, danach
`adb -s "$(ops/k706-device.sh)" shell am start-foreground-service -n local.k706.guard/.GuardService` und
`adb -s "$(ops/k706-device.sh)" shell am start -n local.k706.guard/.DashActivity`.
Notfall-Rückweg zum Wächter aus Schritt 1: Quellen unter `rollback/schritt1-guard/` (versionCode 1, nur mit `-d` installierbar).

Systemd-Hinweise: `KillMode=process`, damit ein vom Lauf gestarteter adb-Server weiterläuft (andere Arbeit auf mag
nutzt ihn mit), `TimeoutStartSec=900`, damit ein Rollback nie abgeschnitten wird. Für `systemctl --user` in einer
Shell ohne Sitzung: `export XDG_RUNTIME_DIR=/run/user/$(id -u)`.
