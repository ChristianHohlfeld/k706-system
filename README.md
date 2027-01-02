# K706 System

Repository für das einheitliche K706-Autoradio-System (Android 10): Wächter, CAN-Dashboard, Mikrofon-Tuning und Selbst-Update.

**Öffentlich sichtbar** (GitHub-Sichtbarkeit: public). Deshalb keine Tokens, Schlüssel, Tailscale-IP-Adressen, APKs, Aufnahmen, Logs oder Fahrdaten (Fahrtenbuch, GPS-Spuren, Tempolimit-Traces, echte Fahrtausschnitte in Doku) committen. Ab v2.11 prüft `ops/privacy-check.py` den versionierten Inhalt vor dem Push (`ops/git-hooks/pre-push`, einrichten mit `git config core.hooksPath ops/git-hooks`) und in CI; ausgegeben werden nur Regel und bereinigter Dateiname.

## Inhalt

| Pfad | Inhalt |
|---|---|
| `core/` | Quellcode `local.k706.guard` inkl. `SelfUpdate` (Selbst-Update) und `UpdateToast` |
| `mic/` | Mikrofon-Tuning und Rückweg |
| `rollback/` | Wächter Schritt 1 (Rückweg) |
| `docs/` | Übergaben und Berichte |
| `ops/osm-speed-index.py` | Baut auf mag den lokalen OSM-Tempolimit-Index (v2.5) |
| `docs/v2.5-cockpit.md` | v2.5-OEM-Cockpit: Umsetzung, Drehmomentmodell, Messwerte |
| `core/native/` | v2.6: nativer Kern `libk706.so` (C++/NDK: GL-Renderer, CAN, Tempowarnung, Drehmoment, FFT) und Host-Tests |
| `ops/k706-fahrdaten.sh` | v2.8: privates Fahrtenbuch vom K706 holen (nur über Tailscale-ADB; der Zugangsschlüssel wird per Root-ADB gelesen und liegt nur kurz in einer curl-Konfigurationsdatei in einem privaten Temp-Ordner auf mag, ab v2.11 im Header statt in der URL; Ziel außerhalb des Repos) |
| `ops/k706-state.sh` | v2.11: `/state` bzw. `/dash.png` lesen – `adb forward tcp:18706 tcp:8706`, Zugangsschlüssel im Header `X-K706-Key` (der HTTP-Dienst ist ab v2.11 standardmäßig geschlossen) |
| `ops/privacy-check.py` | v2.11: Datenschutzprüfung des versionierten Inhalts (lokal vor dem Push und in CI) |
| `docs/v2.13-spiel-wetter.md` | v2.13: Spiel-Ebene (Wert-Deltas mit Partikeln, Herzschlag, Echo, Flow-Kette), Wettereffekte an der GPS-Position (Open-Meteo, Schalter in den Einstellungen), Dimmer-Fix |
| `docs/v2.22-dashboard.md` | 2.22: Dashboard mit 3D-Fenster in der Bildmitte und den Anzeigen ringsum (Bestandsaufnahme aller früheren Anzeigen, Layout je Theme), Gebäude von oben in Minimap und Vollbildkarte aus den Kacheln der 3D-Fahrt, nie ein leeres Fenster oder Hinweistext, letzter Standort über Neustarts, Gesten der Karte |
| `docs/v2.22.2-ortung.md` | 2.22.2: Ortung für Karte und 3D-Fenster – Straße gerade im Bild, Ort von jetzt, GPS-Lücken, GPS vom Handy |
| `docs/v2.22.7-flackern.md` | 2.22.7: Flackern, schwarze Kacheln und schwarzes Bild nach der Rückkehr aus einer anderen App; Kachelmarke, neue Ausgabefläche |
| `docs/v2.22.8-last.md` | 2.22.8: Home und Zurück in den Einstellungen, CPU-Sparprofil aus, in Fahrt wieder rund 30 Bilder je Sekunde, verlorene Bildrückrufe, ruhige Drehzahl |
| `docs/v2.22.9-rueckkehr.md` | 2.22.9: schwarzer Bildschirm nach Home aus einer anderen App, Bildprobe, ruhiges Drehmoment |
| `docs/v2.22.6-drehung-markierung.md` | 2.22.6: Blick dreht mit der gemessenen Drehung des Autos, Kamera auf der rechten Spur, Fahrbahnmarkierung nach Astra, Bildvergleich mit 2.22.0 |
| `docs/v2.22.5-bildtakt.md` | 2.22.5: ein Bild je Displaytakt, Schritte nach der Zeit des Displays, halber Takt bei Überlast oder Wärme, gemessener Verzug |
| `docs/v2.22.3-sensorfusion.md` | 2.22.3 und 2.22.4: GPS von Radio und Handy, Tacho, Lenkrad und Straßen zugleich, vorausgerechnet bis zum Display; Messwerte |
| `docs/v2.22.1-karte.md` | 2.22.1: Karte in jedem Maßstab (zwei Kachelstufen), Karte von oben im 3D-Fenster ohne Weltbild, Laden mit Rückzug, Kartenbild in Streifen, Datenschutz beim Abrufen, Grenzen |
| `docs/v2.19-karte.md` | v2.19: Streckenkarte je Theme (Astra-Vorgabe Stufe 1) – Fahrt auf Offline-Straßennetz aus dem vorhandenen Tempolimit-Index, laufende Fahrt mit mitfahrender Kamera, Großansicht, Lücken ehrlich; Garage, Maxim/Nitro-Sprit und Regen/Schnee korrigiert; keine Netzzugriffe der Karte |
| `docs/v2.18-was-ist-neu.md` | v2.18: Was ist neu – Änderungsprotokoll je Version in den Einstellungen (oben rechts), offline im APK; ohne Eintrag für genau Manifest-versionName/-versionCode schlagen build-check und release fehl (`ops/changelog-check.py`) |
| `docs/v2.17-spritkosten.md` | v2.17: Spritkosten automatisch – E5- und E10-Kosten je Fahrt; ohne Schlüssel Tankorakel-Tageswert (vorläufig) und Historie (fest), mit persönlichem Tankerkönig-Schlüssel + Freischaltung regional am Start; serialisierte Abruflogik, keine Wiederholungen ohne Bedarf |
| `docs/v2.16-fahrtenbuch.md` | v2.16: Fahrtenbuch – Liter je Fahrt automatisch aus Motordaten (Drehzahl × Leistung, Reibung, Wirkungsgrad), selbst am Tankstand abgeglichen, kein Verbrauchsprofil mehr; Fahrten löschen (zweistufig, laufende Fahrt geschützt) |
| `docs/v2.16-fahrgefuehl.md` | v2.16: Fahrgefühl – Maxim-Straße läuft streng proportional zum echten Tempo; Gas (Drehzahlanstieg/Last) gibt Schub: Fahrspuren laufen schneller, Schub-Licht aus dem Fluchtpunkt jeder Familie, Drehzahl hebt den Fluss |
| `docs/v2.16-energie-audit.md` | v2.16: Energie-Audit – je Fahrt, Stand und Standby: Bildschirm/Helligkeit, Audio/Lautstärke, CPU je Cluster und Prozess, Tiefschlafanteil, Weckquellen, SoC-Temperatur, Bordspannung; geschätzte Wh je Komponente; `/energie` |
| `docs/v2.15.1-sparprofil.md` | v2.16 (zuerst 2.15.1): Cockpit-Sparprofil – großer CPU-Cluster leicht gedeckelt (≤ 80 %), nur solange das Cockpit vorn ist und kein Video läuft; jede andere App (YouTube & Co.) sofort mit vollem Takt |
| `docs/v2.15-designrevision3.md` | v2.15: Designrevision 3 – drei Familien Apex/Maxim/Nitro je Hell und Dunkel, Geschwindigkeitsfluss ohne Plus/Minus-Einblendungen, schwappender 2D-Tank in allen Familien, Fahrtenbuch-Detail mit Spritkosten (Tankerkönig, CC BY 4.0), Strom: bitgleiche Bilder ohne GPU/Swap, ein Upload je Bild, weniger Draw-Calls |
| `docs/v2.14-tuer-tank.md` | v2.14: großes Werks-Tür-Popup (`com.qf.vehicle`) aus – das kleine Türsymbol reicht; Maxim-Tank als schwappende Flüssigkeit wie Eigen |
| `docs/v2.12-fahrtenbuch.md` | v2.12: Fahrtenbuch – Fahrt von Motor an bis Motor aus, Fortsetzen nach Update/Prozessende |
| `docs/v2.11-gegencheck.md` | v2.11: Umsetzung des Astra-Gegenchecks 2.6.5–2.9.0 (Befunde 01–14) |
| `docs/v2.6-ndk.md` | v2.6-NDK-Umbau: Aufteilung nativ/Java, Absturz-Rückfall, Schalter, Bauen und Testen; ab v2.7 „K706 Flow“ (Live-Effekte, Bewegungssprache, Meine Garage) |
| `.github/workflows/build-check.yml` | CI-Prüfung (Syntax, Hygiene, Probebau) |
| `.github/workflows/release.yml` | Baut und signiert die APK und veröffentlicht das Release `latest` – ab v2.6.1 erst, wenn `build-check` für genau diesen Commit grün ist; ab v2.6.2 zieht es auch den Git-Tag `latest` auf diesen Commit |

Der feste Signaturschlüssel liegt als GitHub-Actions-Secret `K706_KEYSTORE_BASE64` (+ `K706_KEYSTORE_PASSWORD`) und lokal auf mag unter `core/guard.jks` (gitignored).

## Gesamtkonzept: Commit -> CI-Release -> K706 holt selbst -> Update-Toast

1. **Entwicklung:** Claude Opus 5.5 und ChatGPT Astra arbeiten auf Branches (`claude/...`, `astra/...`) und bringen Änderungen per Pull Request nach `main`. mag dient nur zum Programmieren.
2. **Release:** Jeder Push auf `main` startet `build-check`; erst wenn er für genau diesen Commit grün ist (und der Commit noch die Spitze von `main` ist), startet `release`. GitHub Actions baut `core/` (ab v2.6 inkl. `libk706.so` für arm64-v8a und armeabi-v7a aus `core/native/src`), signiert mit dem festen Schlüssel und aktualisiert das Release `latest` mit `k706-core.apk`, `SHA256SUMS` und `release.json` (versionCode, versionName, Commit, SHA-256).
3. **Pull durch das Radio:** Das K706 fragt selbst alle 2 Minuten `releases/latest` ab (in `local.k706.guard`, `SelfUpdate`, per `HttpsURLConnection`). Dafür liegt ein nur lesender GitHub-Token privat auf dem K706 in den App-Daten (`github.token`, chmod 600).
4. **Prüfung:** SHA-256 gegen `SHA256SUMS`, ab v2.11 verbindlich auch gegen `release.json` (SHA-256 und versionCode; ein gemischter Stand wird nie installiert, sondern 2 min später erneut geprüft), Paketname, Signaturzertifikat gleich der installierten App, versionCode muss höher sein. Bei Telefonat wird gewartet. Ab v2.6.3 liest der Updater die Zertifikate der APK mit `GET_SIGNATURES | GET_SIGNING_CERTIFICATES` (Android 10 liefert mit `GET_SIGNING_CERTIFICATES` allein keine, bis 2.6.2 wurde deshalb jedes Update als „Signaturzertifikat weicht ab“ abgelehnt). Eine bereits geladene APK mit passender SHA-256 wird wiederverwendet, eine abgelehnte SHA-256 nicht erneut geladen (`files/update/rejected.sha256`).
5. **Installation:** per lokalem Root (`pm install -r`), vollautomatisch und auch während der Fahrt (Entscheidung Chris, v2.11 bestätigt; keine Parkfreigabe). Ab v2.12 wird vorher die laufende Fahrtenbuch-Fahrt gesichert (nicht beendet); der neue Prozess setzt dieselbe Fahrt fort (Details: `docs/v2.12-fahrtenbuch.md`). Schlägt sie fehl, bleibt die bisherige Version; `files/update/status.txt` nennt danach eindeutig „installiert“ bzw. „nicht abgeschlossen“.
6. **Update-Toast:** Nach dem Neustart zeigt das K706 den einheitlichen, dezenten Toast „K706 aktualisiert auf <Version>“ (Fläche #0B0D10, weißer Text, Akzent #4FC3F7, ca. 4 s).

mag installiert nichts automatisch und hat keinen Update-Timer.

Für jede Version, die das Radio übernehmen soll, `versionCode` in `core/AndroidManifest.xml` erhöhen.

## 3D-Fahrt und Datenschutz (2.21)

Die 3D-Fahrt ist nach dem Update eingeschaltet; ausdrücklich gespeichertes AUS bleibt erhalten. Unter Datenquellen lässt sie sich abschalten. Bei gültigem GPS und verfügbarem Netz lädt sie automatisch Kartenausschnitte von OpenFreeMap, auch im Stand bis die Sicht geladen ist. Der Dienst kann daraus die ungefähre Gegend erkennen. Fahrzeugkennung, Rohpositionen, Fahrtrouten und Diagnosewerte werden nicht übertragen. Der private Kachelcache ist auf 64 MiB begrenzt. Details und Quellen: [3D-Fahrt](docs/v2.21-3d-fahrt.md).

## Dashboard, Karte und letzter Standort (2.22)

Seit 2.22 steht die 3D-Fahrt als Fenster in der Bildmitte, die Anzeigen stehen ringsum; Minimap und Vollbildkarte zeigen Gebäude von oben. Die Karte liest dafür dieselben Kartenausschnitte wie die 3D-Fahrt aus deren Zwischenspeicher und ruft fehlende Ausschnitte nur ab, solange die 3D-Fahrt eingeschaltet ist und Abrufe erlaubt. Verschiebt man die Karte, erfährt OpenFreeMap die Gegend des gewählten Ausschnitts. Damit Fenster und Karte nach dem Start nicht leer sind, merkt sich die App den letzten Standort (ein Standort, privater nicht gesicherter App-Speicher, wird überschrieben, nie exportiert oder gesendet). Details: [Dashboard 2.22](docs/v2.22-dashboard.md).

Seit 2.22.1 liegt die Karte in Fahrtrichtung und fährt in jedem Bild mit. Sie zeigt in jedem Maßstab Inhalt (weit herausgezoomt die gröbere Kachelstufe z12) und ruft fehlende Ausschnitte auch im Stand und in der Wärmepause ab, solange sie zu sehen ist und die 3D-Fahrt eingeschaltet ist. Ist die 3D-Fahrt abgeschaltet oder pausiert sie wegen Wärme, zeigt das Fenster die Karte von oben statt Himmel und Boden, ohne Hinweistext. Details: [Karte 2.22.1](docs/v2.22.1-karte.md).

Seit 2.22.2 kommen Ort und Richtung von Karte und 3D-Fenster aus einer gemeinsamen Ortung (`core/native/src/ortung.h`): GPS, Tempo vom Tacho, Lenkwinkel und die Straßen der geladenen Kartenausschnitte. Ein Handy mit NMEA-App im WLAN-Hotspot ist eine zweite GPS-Quelle.
