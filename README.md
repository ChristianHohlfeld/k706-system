# K706 System

Privates Repository für das einheitliche K706-Autoradio-System (Android 10): Wächter, CAN-Dashboard, Mikrofon-Tuning und Selbst-Update.

**Privat.** Keine Tokens, Schlüssel, Tailscale-IP-Adressen, APKs, Aufnahmen, Logs oder Fahrdaten (Fahrtenbuch, GPS-Spuren) committen.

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
| `ops/k706-fahrdaten.sh` | v2.8: privates Fahrtenbuch vom K706 holen (nur über Tailscale-ADB, Schlüssel bleibt auf dem Gerät, Ziel außerhalb des Repos) |
| `docs/v2.6-ndk.md` | v2.6-NDK-Umbau: Aufteilung nativ/Java, Absturz-Rückfall, Schalter, Bauen und Testen; ab v2.7 „K706 Flow“ (Live-Effekte, Bewegungssprache, Meine Garage) |
| `.github/workflows/build-check.yml` | CI-Prüfung (Syntax, Hygiene, Probebau) |
| `.github/workflows/release.yml` | Baut und signiert die APK und veröffentlicht das Release `latest` – ab v2.6.1 erst, wenn `build-check` für genau diesen Commit grün ist; ab v2.6.2 zieht es auch den Git-Tag `latest` auf diesen Commit |

Der feste Signaturschlüssel liegt als GitHub-Actions-Secret `K706_KEYSTORE_BASE64` (+ `K706_KEYSTORE_PASSWORD`) und lokal auf mag unter `core/guard.jks` (gitignored).

## Gesamtkonzept: Commit -> CI-Release -> K706 holt selbst -> Update-Toast

1. **Entwicklung:** Claude Opus 5.5 und ChatGPT Astra arbeiten auf Branches (`claude/...`, `astra/...`) und bringen Änderungen per Pull Request nach `main`. mag dient nur zum Programmieren.
2. **Release:** Jeder Push auf `main` startet `build-check`; erst wenn er für genau diesen Commit grün ist (und der Commit noch die Spitze von `main` ist), startet `release`. GitHub Actions baut `core/` (ab v2.6 inkl. `libk706.so` für arm64-v8a und armeabi-v7a aus `core/native/src`), signiert mit dem festen Schlüssel und aktualisiert das Release `latest` mit `k706-core.apk`, `SHA256SUMS` und `release.json` (versionCode, versionName, Commit, SHA-256).
3. **Pull durch das Radio:** Das K706 fragt selbst alle 2 Minuten `releases/latest` ab (in `local.k706.guard`, `SelfUpdate`, per `HttpsURLConnection`). Dafür liegt ein nur lesender GitHub-Token privat auf dem K706 in den App-Daten (`github.token`, chmod 600).
4. **Prüfung:** SHA-256 gegen `SHA256SUMS`, Paketname, Signaturzertifikat gleich der installierten App, versionCode muss höher sein. Bei Telefonat wird gewartet. Ab v2.6.3 liest der Updater die Zertifikate der APK mit `GET_SIGNATURES | GET_SIGNING_CERTIFICATES` (Android 10 liefert mit `GET_SIGNING_CERTIFICATES` allein keine, bis 2.6.2 wurde deshalb jedes Update als „Signaturzertifikat weicht ab“ abgelehnt). Eine bereits geladene APK mit passender SHA-256 wird wiederverwendet, eine abgelehnte SHA-256 nicht erneut geladen (`files/update/rejected.sha256`).
5. **Installation:** per lokalem Root (`pm install -r`). Schlägt sie fehl, bleibt die bisherige Version.
6. **Update-Toast:** Nach dem Neustart zeigt das K706 den einheitlichen, dezenten Toast „K706 aktualisiert auf <Version>“ (Fläche #0B0D10, weißer Text, Akzent #4FC3F7, ca. 4 s).

mag installiert nichts automatisch und hat keinen Update-Timer.

Für jede Version, die das Radio übernehmen soll, `versionCode` in `core/AndroidManifest.xml` erhöhen.
