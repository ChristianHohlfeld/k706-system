# K706 v2.4 – Bericht für Chris und Astra (26.12.2026)

**Stand:** v2.4 (versionCode 24) ist auf dem K706 installiert, ist **Standard-Startbildschirm (HOME)** statt Lawnchair und läuft live im Vordergrund. Installiert wurde während der Fahrt, wie von Chris angewiesen. Vor jeder Installation habe ich geprüft: kein Telefonat, Audio-Modus NORMAL, keine Mikrofon-Aufnahme.
Screenshot (echter Bildschirm, 1280×720): `/home/chris/k706-radio-20261226/k706_v24_foreground.png`
Toast-Beispiel: `/home/chris/k706-radio-20261226/k706_v24_toast.png`

---

## (1) Was umgesetzt wurde

### Homescreen / Optik (Astra-Layout, kein Sci-Fi)
- **Neuer Homescreen** (`DashView.java`, komplett neu). Er ist ruhig und flächig gestaltet: keine Rahmen, keine Schatten, keine Trennlinien, keine gesperrten Großbuchstaben. Schrift Roboto (Regular/Medium) mit tabellarischen Ziffern.
  - links: Geschwindigkeit **136 px** (vorher 190, Astra: 125–140), darunter Drehzahl 52 px mit schmalem Band
  - Mitte: große **Navigations-Kachel** (die installierte Navi-App wird automatisch erkannt, aktuell Google Maps). Darunter der **Schnellstart** Radio · Telefon · Musik und der sichtbare **„Apps"-Button**
  - rechts: Außen · Bordnetz · Tank, je 54 px, Einheiten 24 px, Beschriftungen 21 px
  - Uhr 30 px. Der **Kilometerstand ist aus der Hauptansicht entfernt** (nur noch in der Diagnose).
- **Sichtbares App-Raster:** 6×3 Symbolraster mit Seiten und Beschriftung. In der Fußzeile „Lawnchair öffnen" als Rückweg. Alle Touchflächen sind ≥ 80×80 px; bei 160 dpi entspricht das ≥ 80 dp.
- **Tag/Nacht:** Taste oben rechts schaltet Auto → Hell → Dunkel, die Wahl bleibt gespeichert.
  - Nacht: Hintergrund #101419 (Astra), Text #F2F5F8, Sekundärtext #A9B4C0, Akzent #4FC3F7
  - Tag: #F2F4F6 / #0D1217 / #46515C / Akzent #0369A8
  - Alle Textfarben liegen deutlich über 4,5:1 Kontrast. Ein Tageslichttest im Auto steht noch aus.
  - Auto nutzt das MCU-Beleuchtungssignal, **sobald die MCU es je meldet** (bisher kam es nie, Wert -1). Bis dahin entscheidet der Sonnenstand am GPS-Ort, ohne GPS die Uhrzeit. **Keine experimentelle CAN-Interpretation.**
- **Golf-V-Draufsicht nur bei Ereignis:** eigene Canvas-Pfade (Proportionen 4,20 × 1,76 m, Spiegel, Front- und Heckscheibe).
  - Erscheint nur, solange eine Tür, die Heckklappe oder die Motorhaube offen ist, plus 4 s danach. Sie ersetzt dann die Navi-Kachel.
  - Offene Teile werden farbig markiert **und im Klartext genannt**, z. B. „Fahrertür offen". Es gibt keine Räder-Animation und keinen Lenkwinkel.
- **Warnungen nur, wenn aktiv**, als Text-Chips. Öldruck und Ladekontrolle tragen ein „!", Farbe ist also nie das einzige Merkmal.
  - **Waschwasser:** 10 s voller Chip „Waschwasser nachfüllen", danach kompakt unten rechts, aber nie ganz ausgeblendet (live verifiziert).
- **Statuszeile:** Gesunde Zustände erscheinen als kleine Symbole (WLAN, VPN-Schloss, GPS-Pin). Fehler stehen im Klartext, z. B. „Tailscale startet" oder „Fahrzeugdaten veraltet". Ein Tipp auf die Statuszeile öffnet die **Diagnose**: Rohwerte (Lenkwinkel nur dort, als „nicht validiert"), Alter der CAN-Gruppen, Firewall-Zeitpunkt, Frame-Zeiten und Android-Einstellungen.
- **Vollbild ohne Status- und Navigationsleiste** (immersive sticky).

### Startbildschirm (Chris: „Lawnchair sofort ersetzen")
- `.DashActivity` hat jetzt `CATEGORY_HOME` + `CATEGORY_DEFAULT` und ist **als Standard-Home gesetzt**:
  - `cmd package set-home-activity local.k706.guard/.DashActivity`
  - zusätzlich der Herstellerweg `com.qf.action.SET_LAUNCHER` (→ `persist.sys.qf.launcher = local.k706.guard`, hält über Neustarts)
  - **Damit startet K706 beim Booten automatisch.**
- **Der Wächter setzt nicht mehr Lawnchair durch**, sondern den *gewünschten* Launcher. Weichen Android-Home oder QF-Property ab, repariert er beides auf K706.
- **Lawnchair bleibt installiert** und ist stiller Rückfall:
  - automatisch, wenn die K706-UI in 10 min ≥ 3× abstürzt (Absturzzähler im geräteseitigen Speicher)
  - bewusst per `adb shell settings put global k706_home lawnchair` (zurück: `settings delete global k706_home`)
  - jederzeit über „Apps → Lawnchair öffnen"
- Die Zurück-Taste verlässt den Homescreen nicht, sie schließt nur Overlays.
- **Nach einem Paket-Update** kommt der Homescreen selbst zurück, wenn er vorher sichtbar war. Den Fehlerfall (Android holte eine alte Bluetooth-Task nach vorn) habe ich live gesehen, behoben und nachgetestet.

### Datenwahrheit / Datenvertrag
- **„–" statt eingefrorener Werte:**
  - 1-Hz-Werte (Tempo, Drehzahl, Spannung, Außentemp., Tank) gelten nach 3 ausgebliebenen Abfragen (3,5 s) als veraltet
  - Türen und Warnlampen (3-s-Zyklus) nach 10 s
  - Bordnetz fällt auf die MCU-Spannung zurück, aber nur wenn diese ≤ 10 s alt ist
- **Quelle der Geschwindigkeit** wird intern geführt (CAN/GPS). Beim GPS-Fallback steht sichtbar „Quelle GPS" darunter.
- `/state` liefert je Gruppe Alter und Gültigkeit sowie die Tempo-Quelle (`fresh`).
- **Lenkwinkel:** nur noch Rohwert in der Diagnose. **Blinker:** keine Anzeige. **Tank 55 L:** Balken und Kapazitätsannahme entfernt, nur noch Liter. **Klima:** gilt als „unbekannt", keine Anzeige.

### Sicherheit
- **Root-ADB 9876 nur noch von mag:** iptables lässt Loopback und `tun+` **nur mit Absender = Admin-IP** durch, alles andere wird verworfen. Live geprüft: `-A k706in -s <mag>/32 -i tun+ -p tcp --dport 9876 -j RETURN`, danach `DROP`.
  - Die Admin-IP steht **nicht im Code**, sondern im Geräte-Setting `k706_adb_peer`. Das hält das Repo frei von Tailscale-IPs.
  - Fehlt das Setting, bleibt der alte tun+-Zugang offen, damit sich niemand aussperrt. Mehrere IPs sind kommagetrennt möglich.
- **HTTP 8706 nur Loopback:** Der Socket ist an Loopback gebunden (`[::1]:8706`), dazu `allowed()` nur Loopback und die Firewall nur `lo`. mag liest weiter über `adb forward`, `k706_server.sh` funktioniert unverändert.
- **IPv6:** beide Ports nur Loopback.
- **Firewall beim Boot:** Der Zeitpunkt der ersten erfolgreichen Absicherung wird gemessen und steht in `/state` als `firewallSecuredAtBootMs` und in der Diagnose. Weiterhin alle 10 min idempotent geprüft.
- **Play Protect (pragmatisch, nach Chris' „nicht zu restriktiv"):**
  - Die Paketprüfungs-Settings werden **nicht mehr alle 10 Minuten erzwungen**, sondern **einmal pro installierter Version**. Wer Play Protect danach einschaltet, wird nicht mehr überstimmt.
  - Signiert wird weiter **fest mit `core/guard.jks`**. Zertifikat SHA-256: `f3614d32766373ce72782f43c3c943f2972e4e6a0830b36f6d4b13b68a87054b`; dieser Wert kann auf mag gepinnt werden.
  - Kein zusätzlicher Freigabeschritt, Builds und Deploys bleiben gleich schnell.

### Update-Toast (Gesamtkonzept Pull → Build → Deploy → Toast)
- Neuer Empfänger `local.k706.guard/.UpdateToast`. Er ist geschützt durch `android.permission.DUMP`, die nur shell/root besitzen, also nur der ADB-Weg von mag. Andere Apps können keinen Toast fälschen.
- **Das Gerät zeigt nach einer Installation von sich aus nichts.** Der Toast kommt **nur**, wenn mag ihn nach erfolgreichem, geprüftem Rollout auslöst. Bei Rollback oder Dry-Run sendet mag einfach nichts.
- Während eines Telefonats bzw. Sprachmodus wartet der Toast bis zu 10 min.
- Optik wie vorgegeben: Fläche #0B0D10, weißer Text, Akzentpunkt #4FC3F7, keine Rahmen, oben mittig, ~4 s. Live getestet (Screenshot `k706_v24_toast.png`).
- Andock-Befehl für `ops/auto-update.sh` – an die Stelle hinter `DEPLOYED … OK` setzen, und **nur dort**:
  ```
  adb -s "$DEV" shell "am broadcast -a local.k706.guard.UPDATE_TOAST -n local.k706.guard/.UpdateToast --es version '$NEWVN' --es commit '${TARGET:0:8}' --es text 'Kurzbeschreibung'"
  ```
  (Werte mit Leerzeichen in einfache Anführungszeichen *innerhalb* des Shell-Strings setzen.) Kontrolle: `/state` → `ui.lastToast` / `ui.lastToastWall`.
- Der Abnahme-Lauf hatte bei meiner Prüfung noch **keinen** Toast-Hook gebaut. In sein Repo habe ich nicht geschrieben.

### Leistung / Architektur
- **Ein APK, ein Prozess** (siehe (2)). Der Homescreen zeichnet **ereignisgesteuert**, einmal pro Sekunde im CAN-Takt oder bei Berührung, ohne Animationen.
  - In der ersten Fassung liefen Werte weich nach. Das gab während der Fahrt ~20 fps und ~30 % CPU, deshalb habe ich es entfernt.
- Zeichenfehler werden abgefangen und können den Wächter nicht mitreißen.

### FFT-Add-on (Motorgeräusch) – **eingebaut, standardmäßig aus**
- Neue Dateien `Fft.java` (Radix-2, 4096 Punkte, Hann-Fenster, ohne Allokation pro Aufruf) und `EngineSound.java`:
  - 32 kHz Abtastrate, alle 64 ms eine Analyse
  - sucht den stärksten tonalen Peak zwischen 500 Hz und 12 kHz, mindestens 15 dB über dem lokalen Median
  - rechnet die Ordnung zur CAN-Drehzahl aus: Bleibt sie bei ≥ 10 % Drehzahländerung auf ±3 % stabil, gilt der Ton als „drehzahlsynchron" (Hinweis auf Riemen, Lager oder Lichtmaschine)
  - Anzeige als **eine ruhige Textzeile** unter der Navi-Kachel
- Pausiert automatisch bei Telefonat oder Sprachverbindung und bei Zündung aus. **Ändert keine Mikrofon-Gains.**
- **Gemessen auf dem K706** (`/fft-bench`, synthetischer Ton, ohne Mikrofon): **Median 0,253 ms, p95 0,258 ms, max 0,284 ms** pro 4096er-FFT, Peak korrekt bei 3,2 kHz → Ziel < 1 ms erfüllt.
- **Warum aus:** Der parallele Opus-Lauf stimmt gerade das Mikrofon ab. Eine zweite Aufnahme würde dessen Messungen stören (Concurrent Capture unter Android 10).
- Aktivieren, sobald der Mikrofon-Lauf fertig ist:
  ```
  adb shell pm grant local.k706.guard android.permission.RECORD_AUDIO
  adb shell settings put global k706_fft 1      # aus: ... k706_fft 0
  ```
  Status steht in `/state` → `fft`. Die Erkennungsschwellen sind noch nicht im Auto kalibriert.

---

## (2) Was bewusst NICHT umgesetzt wurde – und warum

| Punkt | Entscheidung | Begründung |
|---|---|---|
| **Astras „:ui"-Prozesstrennung** | **Nicht umgesetzt** – ein Prozess | Chris hat ausdrücklich und zuletzt (15:48, Vorrang vor seiner Aussage von 15:46) entschieden: „Kein separater Prozess, direkt in den Homescreen integriert." Ein zweiter Prozess kostet zusätzlich ~20–30 MB RAM (das Gerät hat ~5,7 GB, aber kaum freien Speicher) und einen IPC-Pfad. **Astras Ziel wird anders erreicht:** Zeichen- und Tippfehler werden abgefangen. Stürzt der Prozess doch ab, starten `START_STICKY`, der 5-min-Alarm und der 15-min-Job den Wächter neu, und Android startet den HOME-Launcher sofort wieder. Ab 3 Abstürzen in 10 min fällt der Startbildschirm auf Lawnchair zurück. Fahrzeugdaten werden weiterhin nur einmal erfasst. |
| **Play Protect: kein globales Wiedereinschalten** | Teilweise | Astras Kernpunkt „nicht zyklisch erzwingen" ist umgesetzt. Die einmalige Einstellung (Prüfung für ADB-Installationen aus) bleibt, weil Chris keine Verlangsamung der Deploys will. GMS ist installiert: Wieder eingeschaltetes Play Protect könnte die selbst signierte APK markieren oder Dialoge zeigen, im schlimmsten Fall mitten in der Fahrt. Feste Signatur und Zertifikats-Fingerprint sind vorhanden. |
| **Medienleiste** (Quellenwechsel, Lautstärke, Vor/Zurück, Play/Pause, Titel) | **Komplett entfernt** | Chris will die gesamte Wiedergabeleiste aus v2.4 heraus haben („die kann raus"). Damit entfallen auch Astras Medienleisten-Punkte. `MediaListener` läuft unverändert weiter, nur für `/state`, ohne UI. |
| **CAN-Drehmoment / Motorlast** | **Nicht verfügbar** (bestätigt) | Nur lesend geprüft, mit einer passiven Inventur aller Frames, die die CAN-Box während der Fahrt schickt. Es kommen ausschließlich `21` (Klima, leer), `26` (Lenkwinkel), `30` (Version), `41/01`, `41/02`, `41/03`. `41/02` hat 13 Byte, und jedes ist belegt: Drehzahl, Tempo, Spannung, Außentemp., km, Tank. Die unbekannten Bytes in `41/01` bleiben bei wechselnder Last konstant `a000`. Ein Last- oder Drehmoment-Signal gibt es also nicht. Plausibel, weil das Golf-V-Gateway Motormomente nicht auf den Infotainment-CAN durchreicht. **Spätere Option: OBD-II-Adapter ELM327** (Bluetooth), PID 0x04 „berechnete Motorlast", evtl. 0x62/0x63 falls das Steuergerät sie liefert. Separat und nur lesend. |
| **Fahrsperre / „Wartung nur im Stand"** | Nicht umgesetzt | Von Chris verboten (keine Sicherheitspause, keine GPS-Fahrsperre). |
| **„Updates nicht während der Fahrt installieren"** (Astra §6) | Nicht umgesetzt | Liegt im Auto-Update-Skript im Repo, das der Abnahme-Lauf gerade bearbeitet. Chris will außerdem keine zusätzlichen Hürden. |
| **Automatisches Umschalten anhand des MCU-Lichtsignals** | Vorbereitet | Der MCU-Kanal `0x22` hat bisher nie einen Wert geliefert. Sobald er kommt, wird er automatisch genutzt. |
| **Uhrzeit** | Nicht geändert, nur gemeldet | Die Geräteuhr geht **~48 min vor** (`auto_time=0`, also manuell). Die Homescreen-Uhr zeigt deshalb eine falsche Zeit. Vorschlag (nicht ausgeführt): `adb shell settings put global auto_time 1`. |

---

## (3) Verifikation (live auf dem K706, während der Fahrt)

| Prüfung | Ergebnis |
|---|---|
| Installierte Version | `versionName=2.4`, `versionCode=24`; installierte APK ist md5-gleich mit dem Build `4dcdb74b…`. Der Build ist reproduzierbar (dex + Manifest identisch). |
| Signatur | gleicher Schlüssel `core/guard.jks`, SHA-256 `f3614d32…87054b` (Update ohne Datenverlust) |
| Vordergrund | `mResumedActivity: local.k706.guard/.DashActivity` |
| Standard-Home | `resolve-activity HOME` → `local.k706.guard`; `persist.sys.qf.launcher` = `local.k706.guard`; Wächter meldet `Home: K706` und setzt nicht zurück |
| Frame-Zeit | reine Zeichenzeit p95 **4,7–5,2 ms**; gfxinfo (gesamte Pipeline) p50 11 ms, **p95 13 ms** (< 16,7 ms); einmalig max ~54 ms beim ersten Bild (Icons laden) |
| Neuzeichnen | 1 Bild/s (93 Frames in 60 s + Berührungen), keine Dauer-Animation |
| CPU | **~2,1 % eines Kerns** (128 Ticks in 60 s; 0,27 % der 8-Kern-Gesamtzeit), inkl. Wächter, CAN-Leser und GPS |
| RAM | **25 MB PSS** (`dumpsys meminfo` TOTAL 25092 kB) |
| FFT-Benchmark | 4096 Punkte: Median 0,253 ms / p95 0,258 ms / max 0,284 ms |
| Firewall | 9876: `lo` + nur mag (`-s <mag>/32 -i tun+`), sonst DROP; 8706: nur `lo`; IPv6 nur `lo`; erste Absicherung nach dem Dienststart gemessen (`firewallSecuredAtBootMs`) |
| HTTP | lauscht auf `[::1]:8706` (Loopback), `k706_server.sh` funktioniert |
| Datenaktualität | `/state.fresh`: alle Gruppen gültig, Tempo-Quelle CAN |
| Update-Toast | per Broadcast ausgelöst, angezeigt, `ui.lastToast` gesetzt |
| Nach Update zurück in den Vordergrund | getestet: zweite Installation → K706 startet sich selbst (`START … DashActivity from uid 10126`) |
| Screenshot | `/home/chris/k706-radio-20261226/k706_v24_foreground.png` (1280×720, echter Vordergrund) |
| **Nicht live getestet** (bewusst, wegen Fahrt) | Rückfall auf Lawnchair (Absturzzähler / `k706_home`), Kaltstart nach Zündung aus/an, Rückfahrkamera, Lenkradtasten, Tageslicht-Kontrast, App-Raster per Finger. Diese Tests sollten im Stand laufen. |

### Auto-Update – Schutz von v2.4
- `ops/auto-update.sh` habe ich nur gelesen. **Der Timer wurde nicht angefasst.**
- Den Schutz übernimmt **versionCode 24**:
  - Baut das alte Skript einen älteren main-Stand (v2.3 = versionCode 5), lehnt Android `adb install -r` als Downgrade ab. Das Skript spielt dann die vorher vom Gerät gesicherte APK zurück, und das ist v2.4.
  - Das neue Skript des Abnahme-Laufs bricht bei einem Downgrade ausdrücklich ab („VERSION DOWNGRADE … nothing installed").
- Sobald v2.4 in `main` liegt, ist der Stand wieder einheitlich.

### Git-Sync-Status: **sync-bereit, NICHT gepusht**
- Der Abnahme-Lauf (`k706-system-review`, seit 15:42) war bis zum Schluss aktiv. Sein Worktree `claude/abnahme-auto-update` hat ungesicherte Änderungen (u. a. `ops/auto-update.sh`, `core/build.sh`). Laut Vorgabe habe ich deshalb **weder ins Repo noch in den Worktree geschrieben und nichts gepusht**.
- Zu übernehmen: siehe `/home/chris/k706-radio-20261226/sync_v24/FILES.txt`; fertiger Patch: `sync_v24/v24-core.patch`
  - geändert: `core/AndroidManifest.xml`, `core/build.sh` (dieselbe `-encoding UTF-8`-Änderung wie im Abnahme-Branch), `Car.java`, `DashActivity.java`, `DashView.java`, `GuardService.java`, `Http.java`, `Root.java`, `StartReceiver.java`
  - neu: `BuildInfo.java`, `Prefs.java`, `UpdateToast.java`, `Fft.java`, `EngineSound.java`, dazu dieser Bericht als `docs/V24_REPORT.md`
  - nicht committen: Keystore, APKs, `build/`, Screenshots, Logs, Admin-IP
- Ablauf, sobald frei: `git -C /home/chris/k706-system switch -c claude/v2.4` → Patch anwenden → `cd core && bash build.sh` → Commit → `git push -u origin claude/v2.4` → mergen nach main. Erst danach deployt der Timer v2.4 aus main; das ist identisch zur installierten Version, also ohne Risiko.

### Rückweg
- **Nur Startbildschirm zurück auf Lawnchair:** `adb shell settings put global k706_home lawnchair`. Der Wächter setzt dann Lawnchair (QF-Property + Android-Home).
- **Ganz zurück auf v2.3:** `adb install -r -d /home/chris/k706-radio-20261226/rollback/k706-v23-installed.apk`. v2.3 kennt kein K706-HOME und stellt Lawnchair selbst wieder her; die Firewall fällt auf tun+ zurück.
- v2.4-APK als Referenz: `rollback/k706-v24.apk`; v2.3-Quellen: `backup_v23_src/`.
- CAN bleibt strikt lesend: Es gibt nur 0x90-Leseanfragen, unverändert. Die Frame-Inventur ist rein passiv.
