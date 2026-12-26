# K706-Fix 2026-12-26
Status:   adb shell dumpsys activity service local.k706.guard/.GuardService
Quellcode guard/, Build guard/build.sh (guard.jks fuer Updates aufheben!), Sicherung backup/

## Aenderungen auf dem K706
1. car.config launcher_default_app=app.lawnchair (durch Auswahl im Werksmenue 15:31:58, nicht durch uns)
2. power_ex Typ 4/5/6 = 2 (erlaubt) fuer com.tailscale.ipn (vorher Autostart 1/1/0), app.lawnchair, local.k706.guard
3. /great/sleep/sleep_whitelist neu: tailscale, guard, lawnchair
4. settings global wifi_scan_throttle_enabled=0
5. App local.k706.guard + Standortrechte, SYSTEM_ALERT_WINDOW, Akku-Ausnahme
6. Lawnchair per set-home-activity erneut gesetzt

## Rueckweg
adb uninstall local.k706.guard
adb shell rm /great/sleep/sleep_whitelist
adb shell settings delete global wifi_scan_throttle_enabled
adb shell service call power_ex 30 s16 com.tailscale.ipn i32 4 i32 1   # 1 = blockiert (!), 0 = auto, 2 = erlaubt
