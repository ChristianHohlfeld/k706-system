# K706 Autoradio – Schritt 2: Vorlage zur Prüfung durch ChatGPT Astra
Stand 2026-12-26 16:25 · Gerät K706 (QF001.20250902.170510, Android 10, UNISOC ums512, 1280×720, 160 dpi) · VW Golf V (PQ35)
Bilder: `k706_after_step2_for_astra.png` (echter Screenshot 16:21, Dashboard live während der Fahrt) ·
`dash_offscreen.png` (gleiches Dashboard, auf dem Gerät offscreen gerendert, v2.3) · Rohdaten: `state_sample.json`

---

## 1. Inventar: was das K706 tatsächlich liefert (live gemessen, nicht aus Datenblättern)

Datenweg: Fahrzeug-CAN → **CAN-Box** (Protokoll Kopf `0x2E`, Firmware `V3.89.104BYPS`, Profil „Golf 03–07“) → UART → **MCU** → Binder `mcu_service` (`android.qf.mcu.IMcuManager`) → Android.

| Signal | Quelle | Status | Beispielwert |
|---|---|---|---|
| Geschwindigkeit (Tacho) | CAN 41/02 | **live**, auf Anfrage 1 Hz | 94,3 km/h |
| Drehzahl | CAN 41/02 | **live** | 2940 U/min |
| Bordspannung | CAN 41/02 · zusätzlich MCU-Messung (Kdo 0x29) | **live** | 14,2 V (CAN) / 14,0 V (MCU) |
| Außentemperatur | CAN 41/02 | **live** | 10,0 °C |
| Kilometerstand | CAN 41/02 | **live** | 213 666 km |
| Tankinhalt | CAN 41/02 | **live** | 52 L |
| Lenkwinkel | CAN 0x26 | **live** (Skala 0,1° angenommen) | −13,6° |
| Türen VL/VR/HL/HR, Heckklappe | CAN 41/01 | **live** (alle zu) | Bits 0 |
| Handbremse, Gurt, Waschwasser | CAN 41/01 | **live** | Waschwasser = niedrig |
| Öldruck-, Batteriewarnung | CAN 41/03 | **live** | aus |
| 41/01 Bytes 5–8 | CAN | live, **nicht dekodiert** – letztes Byte wechselt im Blinkertakt (≈0,45 s) → vermutlich Blinker/Licht | `0000a0xx` |
| Klima | CAN 0x21 | Box schickt nur **leere** Frames → Golf hat hier keine CAN-Klimadaten (Climatic statt Climatronic?) | – |
| Einparkradar | CAN 0x22/0x23 | **keine Frames** gesehen (kein OPS oder nur im Rückwärtsgang) | – |
| Lenkradtasten | CAN 0x20 / MCU 0x20 | vorhanden (Werks-App verarbeitet sie) | – |
| Motorhaube | CAN 0x24 | Frame im Parser vorgesehen, noch nicht gesehen | – |
| Rückwärtsgang, Licht, Handbremse (Draht), ACC | MCU 0x28/0x22/0x23/0x24, `sys.qf.is.acc.on` | ACC = an; Rest noch nicht gesendet | – |
| GPS/GNSS | Android Location (BeiDou/GPS) | **live** | 14 von 22 Sat., ±3,8 m, 93,2 km/h |
| Medien (Radio, BT-Audio, Apps) | Android MediaSession | Pfad aktiv, gerade **keine Wiedergabe** | – |
| Bluetooth | QF-BT-SDK | an, Name „K706“ | – |
| SoC-Temperatur | thermal zones | nur für system lesbar | ≈53 °C |
| Netz | WLAN, Tailscale | verbunden / an | – |

Nicht vorhanden: Reifendruck, Verbrauch, Gang, Kühlwassertemperatur (liefert die Box für PQ35 nicht).

## 2. CAN-Frage von Chris (Punkt 5): Schreibt das Radio auf den CAN-Bus?

**Kurz: Unser Direktcode liest nur. Die Werks-Software des Radios schreibt dagegen sehr wohl an die CAN-Box.**

- **Werks-Software (com.qf.vehicle):** schickt an die Box Bestätigungen (`FF`), Leseanfragen (`0x90`) und Info-Frames: Quelle (`0xC0`), Radio (`0xC2`), Medien (`0xC3`), Lautstärke (`0xC4`), Telefon (`0xC5`, im Log 12× gesehen: `2E C5 07 …`), Symbole (`0xC1`). Dazu gibt es Einstell-Befehle: Verstärker/DSP (`0xA0`), Parkpiepser (`0xC6`), Reifendruck-Reset (`0xA7`), Werks-Fahrzeugeinstellungen (`0xA4`).
- **Was die Box daraus auf den Fahrzeug-Bus legt**, bestimmt ihre geschlossene Firmware. Typisch sind Texte für das Kombi-Display (Radio/Titel/Telefon) und das Netzwerkmanagement, das jedes Radio am Infotainment-CAN braucht. Ohne CAN-Sniffer ist das **nicht nachgemessen**.
- **Steuerbefehle an die Fahrzeugelektronik:** Die Box hängt am Infotainment-CAN. Motor, Bremse und Lenkung liegen hinter dem Gateway. Das Box-Protokoll hat dafür keine Befehle und auch keinen Durchgang für beliebige CAN-IDs. Der Binder-Aufruf `RPC_SendCANInfo` prüft keine Berechtigung, also könnte jede App die oben genannten Box-Befehle senden. Unbekannte Befehle in der geschlossenen Box-Firmware kann ich nicht ausschließen.
- **Unser Code (`Car.java`):** hat genau einen Sendeweg mit festem Aufbau `2E 90 02 <Gruppe> <Sub> <Prüfsumme>` = „Box, schick mir Gruppe X“. Die Box beantwortet das aus ihrem Zwischenspeicher. Es gibt keinen Code für Einstell- oder Steuer-Frames.
- **„Darf“** entscheidet Chris. Mein Vorschlag: lesend bleiben, denn das Dashboard braucht nichts anderes.

## 3. Einheitliche Architektur (Server + Hardware + Firmware / Direktcode)

```
 Fahrzeug-CAN ─ CAN-Box ─UART─ MCU ─ QF-Framework (mcu_service, Binder) ─┐
 GNSS ─ LocationManager ─────────────────────────────────────────────────┤
 MediaSession ─ NotificationListener ────────────────────────────────────┤
                                     ┌───────────────────────────────────┘
                                     ▼
            local.k706.guard  (EIN Paket, EIN Prozess, Label „K706“)
            ├─ GuardService   Wächter/Reparatur: WLAN, Tailscale, Launcher (Schritt 1)
            ├─ Car            direkter Binder-Listener am mcu_service + CAN-Parser + GPS
            ├─ Root           Systemschicht über lokalen Root-adbd (127.0.0.1:9876), alle 10 min
            ├─ DashActivity   Autoradio-Dashboard (eine Canvas-View, keine Layouts/Listen)
            └─ Http :8706     /state (JSON), /dash.png  → Server
                                     │  (Tailnet-ACL lässt nur 9876 durch → adb forward)
                                     ▼
            mag: k706_server.sh  (state | png | watch)
```

**Entscheidung Wächter vs. Firmware/Daemon:** Der Wächter wird nicht ersetzt, sondern zum Systemdienst erweitert, und alles läuft in diesem einen Paket. Was auf diesem Gerät technisch geht:
- `/system` und `/vendor` sind schreibgeschützt (dm-verity enforcing, verified boot „green“, Bootloader gesperrt). Eigene init-Dienste oder Firmware-Änderungen würden einen Neustart nicht überleben und riskieren einen Bootloop. Das kommt nicht infrage.
- MCU- und Box-Firmware sind geschlossen. Ihr Update-Weg existiert, bringt hier aber nichts.
- Root gibt es nur über den Hersteller-adbd (`ro.secure=0`). Den nutzt der Dienst lokal als „Root-Hook“ und setzt damit bei jedem Start Firewall und Einstellungen selbst durch.
- Eine Oberfläche braucht unter Android einen App-Prozess. „Direktcode“ heißt hier: eigener Quelltext direkt gegen die Hersteller-Binder, ohne com.qf.vehicle als Zwischenschicht, ohne Gradle und ohne Fremdbibliotheken (37 KB APK). Wächter und Dashboard sind keine getrennten Apps.
- Der Paketname bleibt `local.k706.guard`. Ein neuer Name hieße Neuinstallation und Verlust von Energie-Whitelist, Standortrechten und Autostart-Freigaben aus Schritt 1.

**Play Protect** (Chris: „Wir haben Root. Google soll uns da nicht stören“): Die Paketprüfung ist aus (`package_verifier_enable=0`, `verifier_verify_adb_installs=0`, `package_verifier_user_consent=-1`, `upload_apk_enable=0`). Der Dienst setzt das alle 10 min erneut. Der Dialog „unsichere App blockiert“ (PlayProtectDialogsActivity, 15:51) kommt damit für eigene Installationen nicht mehr. Updates v2.0–v2.3 liefen ohne Dialog.

**Root-ADB-Port 9876:** Vorher lauschte root-adbd ohne Authentifizierung (`ro.adb.secure=0`) auf allen Schnittstellen, also auch im Handy-Hotspot und über die globale IPv6. Jetzt ist er per iptables/ip6tables nur noch über `lo` und `tun+` (Tailscale) erreichbar. Getestet mit automatischem Rückbau, die Tailscale-Verbindung blieb dabei bestehen. Die Regel wird alle 10 min erneuert.

## 4. UI-Spezifikation (1280×720 quer, Referenzkoordinaten, skaliert)

Grundsatz: **ein Bildschirm, keine Listen, keine Rahmen, keine Menüs.** Hintergrund `#0B0D10`. Text weiß 92 % / 55 % / 25 %. Akzent `#4FC3F7`, Warnung `#FFB300`, Alarm `#FF5252`. Ziffern in Tabellenbreite (`tnum`), damit nichts springt. Fehlende Werte zeigen „–“, nie 0.

| Zone | Fläche | Inhalt |
|---|---|---|
| Kopf | y 0–64 | links Uhr (30 px). Rechts vier Statuspunkte WLAN · VPN · GPS n · CAN (grün = ok, gelb = Problem, grau = keine Daten). **Tippen** zeigt 6 s lang den Reparaturstatus des Wächters. |
| Links | x 40–520 | Tempo 190 px, CAN bevorzugt, sonst GPS (dann „km/h · GPS“). Darunter Drehzahlband 0–7000 (Akzent, ab 5500 gelb) und „2.930 U/min“. |
| Mitte | x 540–760 | Auto von oben: Türen klappen gelb auf, Haube und Klappe heben sich, die Vorderräder drehen mit dem Lenkwinkel (÷15). Radarbögen und Klimazeile erscheinen **nur, wenn das Auto solche Daten sendet**. |
| Rechts | 2×2 ohne Rahmen | AUSSEN °C · BORDNETZ V (gelb < 11,8 / > 15,0) · TANK L mit dünnem Balken (55 L, gelb < 8) · KM-STAND |
| Warnchips | y 548–584, mittig | nur aktive: Rückwärtsgang, Handbremse, Gurt, Waschwasser (gelb), Öldruck, Batterie (rot) |
| Medien | y 600–720 | Titel / Interpret oder Quelle. Rechts drei große Tasten ◀◀ ▶/❚❚ ▶▶ (Trefferfläche je ≈110×120 px) |

Bewegung: Werte werden exponentiell geglättet (Tempo τ 0,18 s, Drehzahl 0,15 s, Lenkung 0,2 s). Neu gezeichnet wird mit 60 fps nur, solange etwas animiert, sonst 4 fps. Gemessen auf dem K706: 159 Frames, Median 8 ms, 1 Ruckler (0,6 %).

## 5. Bitte prüfen und widersprechen, Astra

1. **Hierarchie:** Ist Tempo links groß richtig, obwohl der Golf einen eigenen Tacho hat? Wäre die Mitte besser mit Navigation oder Medien belegt?
2. **Rechte 2×2-Werte:** Liest sich das trotz fehlender Rahmen wie eine Liste? Ist der Kilometerstand dort überhaupt nötig, oder gehört Reichweite bzw. Uhrzeit hin?
3. **Auto-Grafik:** Lohnt der Platz, obwohl Türen während der Fahrt fast immer zu sind? Alternative: die Grafik nur bei Ereignissen einblenden (Tür auf, Rückwärtsgang).
4. **Kontrast und Größe** für Tageslicht bei 160 dpi: Labels mit 15 px und 25 % Weiß sind vermutlich zu schwach.
5. **Statuszeile:** Reichen vier Punkte, oder soll ein Problem (z. B. Tailscale aus) aktiv als Chip erscheinen?
6. **Medienleiste:** Fehlen Quellenwechsel (FM/BT/USB) oder Lautstärke? Beides ginge über das QF-Framework, wäre aber Schreibzugriff auf Audio, nicht auf den CAN.
7. **Warnchips:** Der Waschwasser-Hinweis ist dauerhaft aktiv. Soll er abschaltbar sein oder nach 10 s verblassen?
8. **Soll das Dashboard der Home-Bildschirm werden** (statt Lawnchair, Apps über eine Geste)? Technisch geht das mit demselben Paket. Wegen des Launcher-Ausfalls in Schritt 1 ist es bewusst noch nicht umgesetzt.
9. **Architektur:** Gibt es Einwände gegen einen Prozess für Wächter und UI, also dass ein Absturz der UI den Wächter mitnimmt? Alternative wäre `android:process=":ui"` im selben Paket.
10. **Datenwahrheit:** Die Lenkwinkel-Skala (0,1°) und das Blinker-Byte sind Annahmen. Sollen sie angezeigt werden, bevor sie bestätigt sind?

Astra ist nicht im Tailnet. Chris gibt die Rückmeldungen weiter. Änderungen trage ich gesammelt als „umgesetzt / nicht umgesetzt + Grund“ zurück.
