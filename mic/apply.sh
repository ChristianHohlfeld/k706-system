#!/system/bin/sh
# K706 Mikrofon-Tuning (Claude, 2026-12-26). Nach jedem Reboot erneut ausfuehren:
#   adb -s <K706-Tailscale-IP>:9876 shell sh /data/local/k706-mic/apply.sh
D=/data/local/k706-mic
cp $D/audio_config.xml /data/vendor/local/media/audio_config.xml
chown audioserver:audio /data/vendor/local/media/audio_config.xml; chmod 644 /data/vendor/local/media/audio_config.xml
chcon u:object_r:sprd_audio_file:s0 /data/vendor/local/media/audio_config.xml
chcon u:object_r:vendor_configs_file:s0 $D/audio_effects.xml; chmod 644 $D/audio_effects.xml
grep -q " /vendor/etc/audio_effects.xml " /proc/mounts || mount -o bind,ro $D/audio_effects.xml /vendor/etc/audio_effects.xml
setprop persist.sys.mainmic.gain ${MAINGAIN:-7}
kill $(pidof android.hardware.audio@2.0-service) $(pidof audioserver)
