#!/bin/sh
# Rollback aller Mikrofon-Änderungen am K706 (von mag aus ausführen)
D=${K706_ADB:-$("$(dirname "$0")/../ops/k706-device.sh")}
adb -s "$D" shell '
rm -f /data/vendor/local/media/audio_config.xml
umount /vendor/etc/audio_effects.xml 2>/dev/null
umount /vendor/etc/audio_params/sprd/audio_process.xml 2>/dev/null
rm -f /data/adb/service.d/k706-mic.sh /data/local/k706-mic/* 2>/dev/null
setprop persist.sys.mainmic.gain 7
setprop persist.sys.secondmic.gain 3
kill $(pidof android.hardware.audio@2.0-service) $(pidof audioserver)
'
echo "Rollback fertig (HAL + audioserver neu gestartet)"
