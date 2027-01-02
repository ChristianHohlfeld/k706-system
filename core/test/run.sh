#!/bin/bash
# Lokale Tests (ohne Android-Geraet): bash core/test/run.sh
# Tempowarnung (LimitGate, SpeedLimit), ab v2.6.3 SelfUpdate-Signaturflags, ab v2.5.15 Bildtakt (FramePacer) und ab v2.5.13 die Cockpit-Designs (pruefen.sh: Astra-Hosttest + SvgPathTest)
# ab v2.6 mit ANDROID_NDK=<ndk> zusaetzlich der native Kern (core/native/test/run.sh)
set -euo pipefail
cd "$(dirname "$0")"
J=${JAVA_HOME:-}; [ -n "$J" ] && PATH=$J/bin:$PATH
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
S=../src/local/k706/guard
javac -encoding UTF-8 -d "$O" $(find stubs -name "*.java") $S/LimitGate.java $S/SpeedLimit.java $S/FramePacer.java LimitGateTest.java SpeedLimitTest.java FramePacerTest.java
java -cp "$O" local.k706.guard.LimitGateTest
java -cp "$O" local.k706.guard.SpeedLimitTest
java -cp "$O" local.k706.guard.FramePacerTest
# v2.8: Elektronik aus, Kombi-Dimmer, Beifahrer-Zuordnung, Fahrtenbuch-Zahlformat
javac -encoding UTF-8 -d "$O" $S/Kombi.java KombiTest.java
java -cp "$O" local.k706.guard.KombiTest
# v2.15 (4b): Tank-Lagesensor – Ruhe-/Vorwaerts-Einmessung, drei+ gedrehte Sensorbasen, Pruefabelle, Vorzeichenpruefung, Speichern
javac -encoding UTF-8 -d "$O" $S/TiltCalib.java TiltCalibTest.java
java -cp "$O" local.k706.guard.TiltCalibTest
grep -q 'Native.onTilt' $S/TiltSensor.java && ! grep -nE 'sendFrame|CanTx|TX_SEND|FileOutputStream|FileWriter|getLatitude|gpsLat|gpsLon' $S/TiltSensor.java $S/TiltCalib.java \
  || { echo 'TiltSensor: CAN-Sendung, Datei oder Position'; exit 1; }
# v2.11 (Gegencheck 07): Kombi-Dimmer – serialisierter Schreibweg, Sicherung, Ruecklesen, Licht-Bestaetigung
javac -encoding UTF-8 -d "$O" $S/Kombi.java $S/DimControl.java BrightnessTest.java
java -cp "$O" local.k706.guard.BrightnessTest
# v2.9: Meine Designs (Kodierung, Namen) und eingebettete Maxim-Strecke (Pruefsumme, 960 x 540)
# v2.13: Wetter – Open-Meteo-Antwort, Position auf 0,05° gerundet, Abruf-Faelligkeit, Zeilen fuer den Renderer
javac -encoding UTF-8 -d "$O" $S/WeatherData.java WeatherTest.java
java -cp "$O" local.k706.guard.WeatherTest
# v2.13: Wetterabruf darf nie aus dem CAN-Pfad senden und keine Position ungerundet verwenden
grep -q 'WeatherData.round(lat)' $S/Weather.java && ! grep -nE 'sendFrame|CanTx|TX_SEND' $S/Weather.java $S/WeatherData.java \
  || { echo 'Weather: ungerundete Position oder CAN-Sendung'; exit 1; }
# v2.16: Energie-Audit – Root-Ausgabe, Segmente (wach/Tiefschlaf/Luecken), CPU/Prozesse/Weckquellen, Modell, Fortsetzen, Neustart
javac -encoding UTF-8 -d "$O" $S/EnergyAudit.java EnergyAuditTest.java
java -cp "$O" local.k706.guard.EnergyAuditTest
! grep -nE 'sendFrame|CanTx|TX_SEND|HttpURLConnection|new URL|getLatitude|getLongitude|gpsLat|gpsLon' $S/Energie.java $S/EnergyAudit.java \
  && [ "$(grep -o 'snapCmd() {' $S/EnergyAudit.java | wc -l)" = 1 ] && ! sed -n '/snapCmd() {/,/^    }/p' $S/EnergyAudit.java | grep -E '(^|[^2&])> */(sys|proc|dev|data)' \
  && grep -q 'Energie.start(this)' $S/GuardService.java \
  || { echo 'Energie-Audit: CAN/Netz/Position oder schreibende Root-Abfrage'; exit 1; }
# v2.15.1: Cockpit-Sparprofil – nur grosser Cluster, 60..80 %, nur Cockpit vorn ohne Video, sofort zurueck, Absicherung
javac -encoding UTF-8 -d "$O" $(find stubs -name "*.java") $S/Root.java $S/CpuCap.java CpuCapTest.java
java -cp "$O" local.k706.guard.CpuCapTest
! grep -n 'scaling_governor\|scaling_min_freq\|devfreq' $S/*.java && [ "$(grep -l 'scaling_max_freq' $S/*.java | xargs -n1 basename)" = CpuCap.java ] \
  && grep -q 'CpuCap.resumed(this, false)' $S/DashActivity.java && grep -q 'CpuCap.init(this)' $S/GuardService.java && grep -q 'CpuCap.media(' $S/MediaListener.java \
  || { echo 'CpuCap: Governor/Mindesttakt/GPU geschrieben oder Aufheben/Absicherung nicht verdrahtet'; exit 1; }
# 2.22.8: Einstellungen fragen den Rekorder ohne Schloss, Home schliesst offene Fenster
grep -q 'return Fahrdaten.laeuft();' $S/TripBridge.java && grep -q 'Fenster.schliessen();' $S/DashActivity.java \
  && ! grep -n 'AlertDialog.Builder(c).*show()' $S/*.java | grep -v 'Fenster.merke(' \
  || { echo 'UI-Thread: Rekorder mit Schloss gefragt oder Fenster bleibt bei Home offen'; exit 1; }
# 2.22.9: nie ein schwarzes Cockpit – gezeichnet wird von onStart bis onStop, Bildprobe und erstes Bild verdrahtet; ruhiges Drehmoment
javac -encoding UTF-8 -d "$O" $S/BildProbe.java BildProbeTest.java $S/TorqueText.java TorqueTextTest.java
java -cp "$O" local.k706.guard.BildProbeTest
java -cp "$O" local.k706.guard.TorqueTextTest
sed -n '/void onStart()/,/^    }/p' $S/DashActivity.java | grep -q 'v.onShown();' && sed -n '/void onStop()/,/^    }/p' $S/DashActivity.java | grep -q 'v.onHidden();' \
  && [ "$(sed -n '/void onPause()/,/^    }/p' $S/DashActivity.java | grep -c 'onHidden')" = 0 ] \
  && grep -q 'surfaceRedrawNeededAsync' $S/GlDashView.java && grep -q 'PixelCopy.request' $S/GlDashView.java && grep -q 'drehmoment.text(' $S/DashView.java \
  || { echo 'Rueckkehr ins Cockpit: Lebenszyklus, Bildprobe oder Drehmoment nicht verdrahtet'; exit 1; }
javac -encoding UTF-8 -d "$O" stubs/android/content/SharedPreferences.java $S/Family.java $S/CockpitStyle.java $S/MyDesigns.java $S/GarageBits.java $S/MaximCircuit.java MyDesignsTest.java
java -Djava.awt.headless=true -cp "$O" local.k706.guard.MyDesignsTest
# v2.15 (Astra Rev. 3): drei Familien Apex/Maxim/Nitro – 25 Altpaare x drei Helligkeitsmodi, Neuinstallation, defekte Werte,
# eigener Akzent, wiederholte Migration, unberuehrte Warn-/Logo-/Flow-/Garage-Schluessel, Paletten, Tankmasken
javac -encoding UTF-8 -d "$O" stubs/android/content/SharedPreferences.java $S/Family.java $S/CockpitStyle.java $S/FahrtOption.java FamilyTest.java FahrtOptionTest.java
java -cp "$O" local.k706.guard.FamilyTest
java -cp "$O" local.k706.guard.FahrtOptionTest
javac -encoding UTF-8 -d "$O" $S/DoorSignal.java DoorSignalTest.java
java -Djava.awt.headless=true -cp "$O" local.k706.guard.DoorSignalTest
# v2.11 (Gegencheck 04): CAN nur lesend – einzige Sende-Stelle CanTx (Allowlist, passiver Modus = null Sendungen)
javac -encoding UTF-8 -d "$O" $S/CanTx.java CanTxTest.java
java -cp "$O" local.k706.guard.CanTxTest
[ "$(grep -c 'transact(TX_SEND_CAN' $S/Car.java)" = 1 ] && grep -q 'new CanTx(Car::sendFrame)' $S/Car.java \
  && [ "$(grep -v '^ *\*\|^ */\*\*' $S/Car.java | grep -c 'sendFrame')" = 2 ] \
  && ! grep -l 'TX_SEND_CAN\|transact(25' $S/*.java | grep -v '/Car.java$' | grep -q . || { echo 'CAN: TX_SEND_CAN ausserhalb der CanTx-Sende-Stelle'; exit 1; }
echo "CAN: einzige Sende-Stelle Car.sendFrame <- CanTx (Allowlist)"
# v2.11 (Gegencheck 05/09): Fahrtenbuch – kollisionsfreie IDs, Gzip-Members/Reparatur, Schreibfehler, Paar-Loeschung, km/-1 °C, Ereignisse
javac -encoding UTF-8 -d "$O" $S/FahrdatenStore.java $S/FuelModel.java $S/FahrdatenEvents.java $S/BuildInfo.java FahrdatenTest.java
java -cp "$O" local.k706.guard.FahrdatenTest
# v2.12: Fahrt = Motor an bis Motor aus; Update/Prozessende setzt dieselbe Fahrt fort (offen.json, 2.11-Uebernahme)
javac -encoding UTF-8 -d "$O" $S/FahrtGrenze.java $S/FahrdatenStore.java $S/FuelModel.java $S/BuildInfo.java FahrtGrenzeTest.java
java -cp "$O" local.k706.guard.FahrtGrenzeTest
grep -q 'Fahrdaten.suspendForUpdate' $S/SelfUpdate.java && ! grep -q 'finishForUpdate' $S/*.java \
  || { echo 'SelfUpdate: Fahrt vor dem Update beenden statt sichern'; exit 1; }
# v2.15: Fahrtenbuch-Ansicht – Leser (Liste, Gzip-Members, Kopfzeilen, Spur, Verlauf, Ereignisse, Cursor) und Sprit (Festkomma, Profil, Beleg, E5/E10-Mittel, eingefroren)
javac -encoding UTF-8 -d "$O" $S/FahrdatenStore.java $S/BuildInfo.java $S/Kombi.java $S/TripFmt.java $S/TripReader.java $S/TripText.java \
  $S/FuelCalc.java $S/FuelFetch.java $S/FuelStore.java $S/FuelModel.java $S/FuelPlan.java $S/FuelHttp.java TripReaderTest.java FuelCalcTest.java FuelModelTest.java FuelPlanTest.java
java -cp "$O" local.k706.guard.TripReaderTest
java -cp "$O" local.k706.guard.FuelCalcTest
# v2.17: Spritkosten (Astra-Spezifikation §7) – kontrollierte Uhr, Netz-/Standortereignisse, lokaler HTTP-Server, gezaehlte Anfragen
if [ "${K706_SKIP_LOOPBACK_TESTS:-0}" = 1 ]; then echo "SKIP: FuelPlanTest (lokale Sockets in dieser Umgebung gesperrt)"; else java -cp "$O" local.k706.guard.FuelPlanTest; fi
# v2.16: Verbrauch aus Motordaten (kein Profil), Tankabgleich, Fahrt loeschen (nur eigene ID, nie die laufende)
java -cp "$O" local.k706.guard.FuelModelTest
! grep -n 'fuel_l100' $S/*.java ../native/src/*.cpp ../native/src/*.h && grep -q 'FuelModel.configure' $S/Torque.java \
  && grep -q 'sum.power(now' $S/Fahrdaten.java && grep -q 'CMD_TRIP_DELETE' $S/GlDashView.java && grep -q 'Fahrdaten.deleteTrip' $S/TripBridge.java \
  && [ "$(grep -l 'deletePair(' $S/*.java | xargs -n1 basename | sort | tr '\n' ' ')" = "Fahrdaten.java FahrdatenStore.java " ] \
  || { echo 'Sprit/Loeschen: Profil noch verdrahtet, Modell nicht angeschlossen oder Loeschen ausserhalb des Schreib-Threads'; exit 1; }
# v2.15: Leser ohne Netz, Sprit ohne CAN; Netz nur in FuelPrice (Position gerundet), Abruf nur aus dem Fahrdaten-Takt
! grep -nE 'java\.net|HttpURLConnection|openConnection' $S/TripReader.java $S/TripText.java $S/TripBridge.java $S/TripFmt.java $S/FuelCalc.java $S/FuelStore.java $S/FuelFetch.java $S/FuelPlan.java $S/FuelKey.java \
  && ! grep -nE 'sendFrame|CanTx|TX_SEND' $S/Trip*.java $S/Fuel*.java && grep -q 'FuelFetch.round(lat)' $S/FuelPrice.java \
  && [ "$(grep -l 'FuelPrice.tick' $S/*.java | xargs -n1 basename)" = Fahrdaten.java ] \
  || { echo 'Fahrtenbuch/Sprit: Netz im Leser, CAN-Sendung, ungerundete Position oder Abruf ausserhalb des Fahrdaten-Takts'; exit 1; }
# v2.17: Netz nur ueber FuelHttp (ein Versand, keine Weiterleitung/stille Wiederholung), Netzstatus validiert, Schluessel nur
# AES-GCM/Keystore in noBackupFilesDir, nie im Log, kein Schluessel im Quelltext, Startort nur gerundet aus dem GPS-Listener
[ "$(grep -l 'java\.net\.' $S/Fuel*.java | xargs -n1 basename)" = FuelHttp.java ] && ! grep -n 'HttpURLConnection\|openConnection' $S/Fuel*.java \
  && grep -q 'registerDefaultNetworkCallback' $S/FuelPrice.java && grep -q 'NET_CAPABILITY_VALIDATED' $S/FuelPrice.java \
  && grep -q 'AES/GCM/NoPadding' $S/FuelKey.java && grep -q '"AndroidKeyStore"' $S/FuelKey.java && grep -q 'getNoBackupFilesDir' $S/FuelKey.java \
  && ! grep -nE 'Log\.[a-z]\([^;]*(\.url|apikey|key\)|read\(app\))' $S/Fuel*.java \
  && ! grep -rnE '[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}' $S/ \
  && grep -q 'FuelPrice.onFix(ft, gpsLat, gpsLon, gpsAcc)' $S/Car.java && grep -q 'FuelKey.onResult' $S/DashActivity.java \
  || { echo 'Sprit: Netz ausserhalb FuelHttp, Netz nicht validiert, Schluessel unverschluesselt/im Log/im Quelltext oder Startort nicht angebunden'; exit 1; }
if [ "${K706_SKIP_DEVICE_SCRIPTS:-0}" = 1 ]; then echo "SKIP: Geräteskript-Testdoppel auf ausdruecklichen Wunsch (fahrdaten-export-test.sh)"; else bash ../../ops/test/fahrdaten-export-test.sh; fi
bash ./pruefen.sh
# v2.6.3: SelfUpdate muss Archiv-Zertifikate mit GET_SIGNATURES lesen (Android 9/10 liefert sonst keine -> jedes Update abgelehnt)
grep -q 'SIG_FLAGS = PackageManager.GET_SIGNATURES | PackageManager.GET_SIGNING_CERTIFICATES' $S/SelfUpdate.java
grep -q 'getPackageArchiveInfo(f.getPath(), SIG_FLAGS)' $S/SelfUpdate.java
if grep -n 'getPackageArchiveInfo([^)]*, PackageManager.GET_SIGNING_CERTIFICATES)' $S/SelfUpdate.java; then echo 'SelfUpdate: Archiv ohne GET_SIGNATURES'; exit 1; fi
echo "SelfUpdate: Archiv-Signaturflags ok"
# v2.11: release.json verbindlich an APK/SHA256SUMS gebunden; Installation haengt NICHT vom Fahrzustand ab (Entscheidung Chris),
# das Fahrtenbuch wird vor "pm install" gesichert und danach fortgesetzt (v2.12)
javac -encoding UTF-8 -d "$O" $S/UpdateMeta.java UpdateMetaTest.java
java -cp "$O" local.k706.guard.UpdateMetaTest
if grep -nE 'Car\.|LimitWarn|displaySpeed|gpsSpeed|Garage|parked|geparkt' $S/SelfUpdate.java; then echo 'SelfUpdate: Installation darf nicht vom Fahrzustand abhaengen'; exit 1; fi
awk '/Fahrdaten.suspendForUpdate/{f=NR} /pm install -r/{i=NR} END{exit !(f && i && f < i)}' $S/SelfUpdate.java || { echo 'SelfUpdate: Fahrtenbuch nicht vor pm install gesichert'; exit 1; }
echo "SelfUpdate: Metadaten verbindlich, Installation fahrzustandsunabhaengig, Fahrtenbuch vorher gesichert (wird fortgesetzt)"
# v2.11 (Gegencheck 03): Firewall atomar, kein "ok" bei Teilfehler (iptables-Testdoppel); Root.HTTP_PORT = Http.PORT
javac -encoding UTF-8 -d "$O" $(find stubs -name "*.java") $S/Root.java FirewallPrint.java
bash ./firewall-test.sh "$O"
# v2.14: Werks-Tuer-Popup aus (Settings.System KeyDoorNotShow, kein CAN) – idempotent gegen settings-Testdoppel
javac -encoding UTF-8 -d "$O" $(find stubs -name "*.java") $S/Root.java DoorPopupPrint.java
bash ./door-popup-test.sh "$O"
if grep -nE 'CanTx|cansend|/dev/tty' <(sed -n '/FACTORY_DOOR_OFF =/,/;$/p' $S/Root.java); then echo 'Werks-Tuer-Popup: darf nichts an den CAN senden'; exit 1; fi
grep -q 'static final int PORT = 8706;' $S/Http.java && grep -q 'static final int HTTP_PORT = 8706;' $S/Root.java || { echo 'Root.HTTP_PORT != Http.PORT'; exit 1; }
# v2.11 (Gegencheck 03): Zugriff von mag auf /state ueber adb forward 18706 mit Header-Schluessel (Testdoppel)
if [ "${K706_SKIP_DEVICE_SCRIPTS:-0}" = 1 ]; then echo "SKIP: Geräteskript-Testdoppel auf ausdruecklichen Wunsch (k706-state-test.sh)"; else bash ../../ops/test/k706-state-test.sh; fi
# v2.6.4: BuildInfo (Anzeige, /state, versionierte Native-Markierungen, Einrichtung pro Version) muss zum Manifest passen
mv=$(grep -oE 'android:versionCode="[0-9]+" android:versionName="[^"]+"' ../AndroidManifest.xml)
bv=$(grep -oE 'CODE = [0-9]+' $S/BuildInfo.java | grep -oE '[0-9]+'); bn=$(grep -oE 'VERSION = "[^"]+"' $S/BuildInfo.java | cut -d'"' -f2)
[ "$mv" = "android:versionCode=\"$bv\" android:versionName=\"$bn\"" ] || { echo "BuildInfo ($bn/$bv) passt nicht zum Manifest ($mv)"; exit 1; }
echo "BuildInfo = Manifest ($bn/$bv)"
# v2.18: Versionsprotokoll – ohne nicht leeren Eintrag fuer genau Manifest-versionName/-versionCode kein Build (auch release.yml);
# Negativfaelle (fehlender/leerer/falscher Eintrag) auf Kopien; App liefert dasselbe Protokoll an die Seite "Was ist neu"
python3 -I ../../ops/changelog-check.py ../..
bash ../../ops/test/changelog-check-test.sh
javac -encoding UTF-8 -d "$O" $S/BuildInfo.java $S/Changelog.java ChangelogTest.java
java -cp "$O" local.k706.guard.ChangelogTest
grep -q 'Native.setLines(8, Changelog.lines())' $S/GlDashView.java && grep -q 'kind == 8' ../native/src/jni.cpp && grep -q 'mode = VERSIONS' ../native/src/pages3.cpp \
  || { echo 'Was ist neu: Protokoll nicht an den Renderer bzw. nicht aus den Einstellungen erreichbar'; exit 1; }
# 3D-Fahrt (2.21): bounded local measurement storage.
# 2.21.1: Standortquelle – GPS zuerst, andere Quellen als Rueckfall, Neuanmeldung auch ohne Satelliten, letzter bekannter
# Standort beim Start, Kartenindex ab dem Start. Rueckfall-Standorte gehen nur an die Anzeige (kein Fahrtenbuch, kein Limit).
javac -encoding UTF-8 -d "$O" $S/Standort.java StandortTest.java
java -cp "$O" local.k706.guard.StandortTest
grep -q 'Standort.neuAnmelden(live, satsUsed, now, lastGpsKick)' $S/Car.java && ! grep -q 'satsUsed < 4' $S/Car.java \
  && grep -q 'if (fixTime == 0) letzterOrt(lm);' $S/Car.java && grep -q 'lm.getLastKnownLocation(p)' $S/Car.java \
  && grep -q 'TripBridge.mapIndex(app);' $S/Car.java && grep -q 'if (Standort.rueckfall(now, lastFix)) zeigeOrt(l, ft);' $S/Car.java \
  && [ "$(sed -n '/private static void zeigeOrt/,/^    }/p' $S/Car.java | grep -cE 'gpsLat|gpsLon|fixTime|lastFix|SpeedLimit|Fahrdaten|FuelPrice|sendFrame')" = 0 ] \
  || { echo 'Standort: Watchdog, letzter Standort, Kartenindex oder Rueckfall nicht verdrahtet'; exit 1; }
# 2.22.2: GPS des Handys (NMEA ueber TCP vom Zugangspunkt des WLANs) – nur lesend, kein offener Port, kein Ort in Log oder Datei, nur
# fuer Karte und 3D-Fenster
javac -encoding UTF-8 -d "$O" $S/Nmea.java NmeaTest.java
java -cp "$O" local.k706.guard.NmeaTest
! grep -nE 'ServerSocket|DatagramSocket|getOutputStream|FileOutputStream|Http|sendFrame|CanTx|Fahrdaten|Log\.[a-z]\([^;]*(lat|lon|getHostAddress|, e\))' $S/HandyGps.java $S/Nmea.java \
  && grep -q 'isSiteLocalAddress' $S/HandyGps.java && grep -q 'HandyGps.takt(app, acc' $S/Car.java && grep -q 'if (wahl.radio(ft, gpsLat, gpsLon, gpsAcc, now)) Native.homeFix' $S/Car.java \
  && [ "$(sed -n '/private static void handyOrt/,/^    }/p' $S/Car.java | grep -cE 'gpsLat|gpsLon|gpsSpeed|fixTime|lastFix|SpeedLimit|Fahrdaten|FuelPrice|onGps|sendFrame')" = 0 ] \
  || { echo 'GPS vom Handy: nicht verdrahtet oder nicht auf Karte und 3D-Fenster begrenzt'; exit 1; }
# 2.22: letzter bekannter Standort ueber Neustarts – ein Standort in einer privaten Datei (kein Verlauf), nur fuer Karte und
# 3D-Fenster: kein Netz, kein Log mit Werten, kein Export, nicht im Fahrtenbuch; beim Start gezeigt, je GPS-Fix selten geschrieben
javac -encoding UTF-8 -d "$O" $S/StandortMerker.java StandortMerkerTest.java
java -cp "$O" local.k706.guard.StandortMerkerTest
! grep -nE 'java\.net|Http|Log\.|sendFrame|CanTx|getExternal|Fahrdaten' $S/StandortMerker.java \
  && [ "$(grep -l 'StandortMerker\.' $S/*.java | xargs -n1 basename | sort | tr '\n' ' ')" = "Car.java " ] \
  && grep -q 'if (fixTime == 0 && gemerkt == null) gemerkterOrt();' $S/Car.java && grep -q 'getNoBackupFilesDir(), o)' $S/Car.java \
  && [ "$(sed -n '/private static void gemerkterOrt/,/^    }/p;/private static void merkeOrt/,/^    }/p' $S/Car.java | grep -cE 'Log\.[a-z]\([^;]*(lat|lon|gemerkt\.|, e\))|SpeedLimit|Fahrdaten|FuelPrice|sendFrame')" = 0 ] \
  || { echo 'StandortMerker: Netz, Log mit Werten, fremder Nutzer oder nicht verdrahtet'; exit 1; }
javac -encoding UTF-8 -d "$O" $S/FahrtRing.java FahrtRingTest.java
java -cp "$O" local.k706.guard.FahrtRingTest
# v2.6: nativer Kern (Host-Build, Paritaet mit Java, JNI auf der Host-JVM) – braucht das NDK (GL-Header)
if [ -n "${ANDROID_NDK:-}" ]; then bash ../native/test/run.sh "$ANDROID_NDK"; else echo "ANDROID_NDK nicht gesetzt: native Tests uebersprungen (bash core/native/test/run.sh <ndk>)"; fi
