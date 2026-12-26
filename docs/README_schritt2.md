# K706 Schritt 2 – 2026-12-26

Ein eigenes Paket `local.k706.guard` v2.3 (Label „K706“), Quellcode `core/`, Build `core/build.sh`
(gleicher Schlüssel `core/guard.jks` wie in Schritt 1, Update ohne Datenverlust).
Status: `adb shell dumpsys activity service local.k706.guard/.GuardService`
Server (mag): `./k706_server.sh` | `./k706_server.sh png` | `./k706_server.sh watch`

## Aenderungen auf dem K706 (zusaetzlich zu Schritt 1)
1. `local.k706.guard` 1.0 → 2.3: Waechter + CAN/MCU-Leser + GPS + Dashboard + HTTP 8706 + Root-Hook
2. iptables/ip6tables: Kette `k706in`, Ports 9876 (Root-ADB) und 8706 nur von `lo` und `tun+`; wird vom Dienst alle 10 min neu gesetzt
3. settings global: package_verifier_enable=0, verifier_verify_adb_installs=0, package_verifier_user_consent=-1,
   upload_apk_enable=0, hidden_api_policy=1, location_background_throttle_package_whitelist=local.k706.guard
4. Notification-Listener `local.k706.guard/.MediaListener` erlaubt (Medienanzeige/-tasten)

## Rueckweg
    adb shell 'for T in iptables ip6tables; do for P in 9876 8706; do $T -D INPUT -p tcp --dport $P -j k706in; done; $T -F k706in; $T -X k706in; done'
    adb shell settings put global package_verifier_enable 1; adb shell settings put global package_verifier_user_consent 1
    adb shell settings delete global verifier_verify_adb_installs; adb shell settings delete global upload_apk_enable
    adb shell settings delete global hidden_api_policy; adb shell settings delete global location_background_throttle_package_whitelist
    adb install -r /home/chris/k706-fix-20261226/guard/k706-guard.apk   # nur mit -d (Downgrade) moeglich: adb install -r -d ...
Hinweis: Solange v2.x installiert ist, setzt der Dienst Firewall und Settings selbst wieder. Erst Paket zuruecksetzen, dann Rueckweg.
