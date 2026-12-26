#!/bin/bash
# Simulation test of ops/auto-update.sh on mag, WITHOUT touching the real K706:
#   - a temporary bare "origin" + clone (the real checkout and its state files are not used),
#   - a fake adb (ops/test/fake-adb) that simulates the device (install, services, HTTP, busy states),
#   - real builds with the local core/guard.jks and the real build tools.
# Usage: ops/test/simulate.sh            (takes ~2-3 minutes, mostly builds)
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$HERE/../.." && pwd)               # checkout whose ops/auto-update.sh is tested
LIVE=${K706_LIVE_REPO:-/home/chris/k706-system}
BT=/home/chris/k706-fix-20261226/tools/dl-bt/android-14
KEY=$LIVE/core/guard.jks
[ -f "$KEY" ] || KEY=$SRC/core/guard.jks
[ -f "$KEY" ] || { echo "need core/guard.jks"; exit 2; }

T=$(mktemp -d /tmp/k706-sim.XXXXXX)
cleanup() { [ -n "${HTTPPIDS:-}" ] && kill $HTTPPIDS 2>/dev/null; [ -n "${SLEEPER:-}" ] && kill "$SLEEPER" 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT
mkdir -p "$T/bin" "$T/dev"
cp "$HERE/fake-adb" "$T/bin/adb"; chmod +x "$T/bin/adb"
export PATH=$T/bin:$PATH FAKE_DEV=$T/dev K706_BT=$BT K706_ADB=fake-k706:9876 K706_SETTLE=0 K706_RETRY_SLEEP=0
[ "$(command -v adb)" = "$T/bin/adb" ] || { echo "fake adb not first in PATH"; exit 2; }

# HTTP endpoints for /state: good (JSON) and bad (garbage)
mkdir -p "$T/www_good" "$T/www_bad"
echo '{"guard":"ok","can":{},"gps":{}}' > "$T/www_good/state"; echo 'not json' > "$T/www_bad/state"
freeport() { python3 -I -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1])'; }
GP=$(freeport); BP=$(freeport)
python3 -I -m http.server "$GP" --bind 127.0.0.1 --directory "$T/www_good" >/dev/null 2>&1 & HTTPPIDS="$!"
python3 -I -m http.server "$BP" --bind 127.0.0.1 --directory "$T/www_bad" >/dev/null 2>&1 & HTTPPIDS="$HTTPPIDS $!"
echo "$GP" > "$T/dev/good_port"; echo "$BP" > "$T/dev/bad_port"
sleep 1

cat > "$T/dev/dumpsys_audio" <<'EOF'
Audio Focus stack entries (last is top of stack):


No external focus policy

- mode (internal) = NORMAL
PlaybackActivityMonitor dump time: 16:33:10
  players:
  ID:15 -- type:android.media.MediaPlayer -- u/pid:1000/4147 -- state:idle -- attr:AudioAttributes: usage=USAGE_NOTIFICATION_RINGTONE content=CONTENT_TYPE_SONIFICATION

RecordActivityMonitor dump time: 16:31:30


Audio event log: recording activity received by AudioService
12-26 16:23:07:553 rec start riid:143 uid:0 session:89 src:MIC pack:
EOF
IDLE_AUDIO=$(cat "$T/dev/dumpsys_audio")

# origin + clone
git -C "$T" init -q --bare -b main origin.git
git clone -q "$T/origin.git" "$T/repo" 2>/dev/null
git -C "$SRC" archive HEAD | tar -x -C "$T/repo"
cp "$HERE/../auto-update.sh" "$T/repo/ops/auto-update.sh"   # the version under test (may be uncommitted)
cp "$KEY" "$T/repo/core/guard.jks"
R=$T/repo
g() { git -C "$R" -c user.name=sim -c user.email=sim@localhost "$@"; }
g add -A >/dev/null; g commit -qm "sim: initial" && g push -q origin main
# an editor clone that pushes new commits to origin (like a merged PR)
git clone -q "$T/origin.git" "$T/ed"; cp "$KEY" "$T/ed/core/guard.jks"
e() { git -C "$T/ed" -c user.name=sim -c user.email=sim@localhost "$@"; }
BUMP="core/src/local/k706/guard/Http.java"
bump() { echo "class SimTag$1 {}" >> "$BUMP"; }
push_change() {  # $1 = message, then a shell snippet run in the editor clone
  local msg=$1; shift; (cd "$T/ed" && eval "$*") && e add -A >/dev/null && e commit -qm "$msg" && e push -q origin main
}

# initial device: APK built from the initial commit, dashboard in the foreground, service running
(cd "$R/core" && bash build.sh >/dev/null 2>&1) || { echo "initial build failed"; exit 2; }
cp "$R/core/k706-core.apk" "$T/dev/installed.apk"; rm -rf "$R/core/build" "$R/core/k706-core.apk" "$R/core/k706-core.apk.idsig"
echo "local.k706.guard/.DashActivity" > "$T/dev/resumed"; touch "$T/dev/svc_running" "$T/dev/online"
g rev-parse HEAD > "$R/.last_deployed_sha"

AU=$R/ops/auto-update.sh
run() { K706_REPO=$R "$AU" "$@" >/dev/null 2>&1; echo $?; }
PASS=0; FAIL=0
ok()   { PASS=$((PASS+1)); echo "  ok   $*"; }
bad()  { FAIL=$((FAIL+1)); echo "  FAIL $*"; }
check(){ local d=$1; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
deployed() { cat "$R/.last_deployed_sha"; }
origin_head() { git -C "$T/origin.git" rev-parse main; }
installs() { [ -f "$T/dev/installs" ] && wc -l < "$T/dev/installs" || echo 0; }
lastlog() { tail -n 1 "$R/auto-update.log"; }
loghas() { grep -qF -- "$1" "$R/auto-update.log"; }
inst_md5() { md5sum "$T/dev/installed.apk" | awk '{print $1}'; }
set_audio() { printf '%s\n' "$1" > "$T/dev/dumpsys_audio"; }

echo "== 1 up to date"
rc=$(run); check "rc 0 and nothing logged" [ "$rc" = 0 -a ! -s "$R/auto-update.log" ]

echo "== 2 docs-only commit, K706 offline: recorded without touching the device"
rm -f "$T/dev/online"
push_change "docs" 'echo x >> README.md'
rc=$(run)
check "fast-forwarded" [ "$(g rev-parse HEAD)" = "$(origin_head)" ]
check "recorded" [ "$(deployed)" = "$(origin_head)" ]
check "no install" [ "$(installs)" = 0 ]

echo "== 3 core commit, K706 offline: pending, retried, log not spammed"
push_change "core v1" "bump 1"
before=$(deployed)
rc=$(run); n1=$(wc -l < "$R/auto-update.log"); rc2=$(run); n2=$(wc -l < "$R/auto-update.log")
check "not recorded while offline" [ "$(deployed)" = "$before" ]
check "pending logged once (no spam)" [ "$n1" = "$n2" ]
check "pending message" loghas "K706 not reachable"

echo "== 4 busy states block the deploy"
touch "$T/dev/online"
set_audio "${IDLE_AUDIO/mode (internal) = NORMAL/mode (internal) = IN_CALL}"; run >/dev/null
check "audio mode IN_CALL -> busy" loghas "busy (audio mode IN_CALL)"
set_audio "${IDLE_AUDIO/RecordActivityMonitor dump time: 16:31:30/RecordActivityMonitor dump time: 16:31:30
  session:9 -- source:MIC -- uid:0 -- pack:}"; run >/dev/null
check "active recording -> busy" loghas "busy (microphone recording active)"
set_audio "${IDLE_AUDIO/state:idle -- attr:AudioAttributes: usage=USAGE_NOTIFICATION_RINGTONE/state:started -- attr:AudioAttributes: usage=USAGE_NOTIFICATION_RINGTONE}"; run >/dev/null
check "ringtone playing -> busy" loghas "busy (call/ringtone audio playing)"
set_audio "${IDLE_AUDIO/No external focus policy/  source:x -- pack: com.qf.bt -- gain: GAIN_TRANSIENT -- attr: AudioAttributes: usage=USAGE_VOICE_COMMUNICATION
No external focus policy}"; run >/dev/null
check "voice focus -> busy" loghas "busy (call/ringtone holds audio focus)"
set_audio "$IDLE_AUDIO"
printf '@@CALL\n    mCallState=1\n@@PS\n@@AUDIO\n@@END\n' > "$T/dev/busy_output"; run >/dev/null
check "telephony call -> busy" loghas "busy (phone call (telephony))"
printf '@@CALL\n    mCallState=0\n@@PS\napp_process /system/bin Rec 1 48000 4 /data/local/tmp/x.wav 1\n@@AUDIO\n@@END\n' > "$T/dev/busy_output"; run >/dev/null
check "Rec tool running -> busy" loghas "busy (microphone tool running on K706)"
rm -f "$T/dev/busy_output"
bash -c 'exec -a "adb -s fake-k706:9876 shell sh /data/local/k706-mic/apply.sh" sleep 60' & SLEEPER=$!; sleep 0.3
run >/dev/null; kill $SLEEPER; SLEEPER=""
check "other adb shell session on mag -> busy" loghas "busy (another adb session to the K706 is active on mag)"
touch "$R/.deploy-hold"; run >/dev/null
check "hold file -> pending" loghas "deploy hold active"
rm -f "$R/.deploy-hold"
check "still nothing installed, nothing recorded" [ "$(installs)" = 0 -a "$(deployed)" = "$before" ]

echo "== 5 dry-run changes nothing"
cp "$R/auto-update.log" "$T/log.before"; ls -a "$R" > "$T/ls.before"
K706_REPO=$R "$AU" --dry-run > "$T/dry.out" 2>&1
check "dry-run says it would install" grep -q "would install now" "$T/dry.out"
check "dry-run: no install, no state" [ "$(installs)" = 0 -a "$(deployed)" = "$before" -a ! -f "$R/.last_failed_sha" ]
ls -a "$R" > "$T/ls.after"; check "dry-run: no new files" cmp -s "$T/ls.before" "$T/ls.after"

echo "== 6 idle -> build, install, verify, dashboard restored"
rc=$(run)
check "rc 0" [ "$rc" = 0 ]
check "recorded" [ "$(deployed)" = "$(origin_head)" ]
check "one install" [ "$(installs)" = 1 ]
check "dashboard back in foreground" grep -q DashActivity "$T/dev/resumed"
check "service running" [ -f "$T/dev/svc_running" ]
check "DEPLOYED logged" loghas "DEPLOYED $(origin_head | cut -c1-8) OK"
check "rollback copy kept" [ -s "$R/.deploy-backup/previous.apk" ]
check "no artefacts in checkout" [ ! -e "$R/core/build" -a ! -e "$R/core/k706-core.apk" ]
check "checkout clean" [ -z "$(g status --porcelain --untracked-files=no)" ]
GOOD_MD5=$(inst_md5)
rc=$(run); check "second run: nothing to do" [ "$rc" = 0 -a "$(installs)" = 1 ]

echo "== 7 broken commit (GuardService does not start) -> rollback, not retried"
push_change "core broken" "bump 2"
g fetch -q; BROKEN=$(origin_head)
touch "$T/dev/svc_fail"
# make the fake fail the service for any APK other than the known good one
sed -i "s|grep -qx \"\$(md5 \"\$D/installed.apk\")\" \"\$D/svc_fail\"|[ \"\$(md5 \"\$D/installed.apk\")\" != \"\$(cat \"\$D/good_md5\")\" ]|" "$T/bin/adb"
echo "$GOOD_MD5" > "$T/dev/good_md5"
rc=$(run)
check "rc 1" [ "$rc" = 1 ]
check "rolled back to previous APK" [ "$(inst_md5)" = "$GOOD_MD5" ]
check "rollback logged" loghas "rolled back to the previous APK"
check "failed commit marked" [ "$(cat "$R/.last_failed_sha" 2>/dev/null)" = "$BROKEN" ]
check "deployed sha unchanged" [ "$(deployed)" != "$BROKEN" ]
check "dashboard restored after rollback" grep -q DashActivity "$T/dev/resumed"
check "service running after rollback" [ -f "$T/dev/svc_running" ]
n=$(installs); rc=$(run); rc2=$(run)
check "not retried (no further install, rc 0)" [ "$(installs)" = "$n" -a "$rc" = 0 -a "$rc2" = 0 ]
rm -f "$T/dev/svc_fail"; cp "$HERE/fake-adb" "$T/bin/adb"; chmod +x "$T/bin/adb"

echo "== 8 next commit on main is deployed again"
push_change "core fixed" "bump 3"
rc=$(run)
check "deployed new commit" [ "$rc" = 0 -a "$(deployed)" = "$(origin_head)" ]
check "failed marker cleared" [ ! -f "$R/.last_failed_sha" ]

echo "== 9 HTTP /state broken -> rollback"
push_change "core http" "bump 4"
PREV_MD5=$(inst_md5)
sed -i "s|grep -qx \"\$(md5 \"\$D/installed.apk\")\" \"\$D/http_fail\"|[ \"\$(md5 \"\$D/installed.apk\")\" != \"\$(cat \"\$D/good_md5\")\" ]|" "$T/bin/adb"
echo "$PREV_MD5" > "$T/dev/good_md5"; touch "$T/dev/http_fail"
rc=$(run)
check "rc 1 + rolled back" [ "$rc" = 1 -a "$(inst_md5)" = "$PREV_MD5" ]
check "reason logged" loghas "HTTP /state not answering valid JSON after install"
rm -f "$T/dev/http_fail"; cp "$HERE/fake-adb" "$T/bin/adb"; chmod +x "$T/bin/adb"

echo "== 10 install failure -> no reinstall needed, marked failed"
push_change "core inst" "bump 5"
touch "$T/dev/fail_install"; n=$(installs)
rc=$(run)
check "rc 1, device APK unchanged" [ "$rc" = 1 -a "$(inst_md5)" = "$PREV_MD5" ]
check "only the one failed install attempt" [ "$(installs)" = $((n+1)) ]
check "logged" loghas "installed APK is still the previous one"
rm -f "$T/dev/fail_install"

echo "== 11 build error -> nothing installed, not retried"
push_change "core syntax error" "echo 'class Broken {' >> core/src/local/k706/guard/Http.java"
n=$(installs); rc=$(run)
check "rc 1, build failed logged, no install" [ "$rc" = 1 -a "$(installs)" = "$n" ] && loghas "BUILD FAILED"
rc=$(run); check "not retried" [ "$rc" = 0 -a "$(installs)" = "$n" ]
push_change "core syntax fix" "git checkout HEAD~1 -- core/src/local/k706/guard/Http.java && bump 6"
rc=$(run); check "fix commit deploys" [ "$rc" = 0 -a "$(deployed)" = "$(origin_head)" ]

echo "== 12 versionCode downgrade refused"
push_change "core downgrade" "sed -i 's/android:versionCode=\"[0-9]*\"/android:versionCode=\"1\"/' core/AndroidManifest.xml"
n=$(installs); rc=$(run)
check "refused, no install" [ "$rc" = 1 -a "$(installs)" = "$n" ] && loghas "VERSION DOWNGRADE"
push_change "core undo downgrade" "git checkout HEAD~1 -- core/AndroidManifest.xml"

echo "== 13 wrong signing key refused"
cp "$R/core/guard.jks" "$T/guard.jks.real"
keytool -genkeypair -keystore "$T/other.jks" -storepass k706guard -keypass k706guard -alias g -keyalg RSA -keysize 2048 -validity 1 -dname CN=other >/dev/null 2>&1
cp "$T/other.jks" "$R/core/guard.jks"
push_change "core key test" "bump 7"
n=$(installs); rc=$(run)
check "refused, no install" [ "$rc" = 1 -a "$(installs)" = "$n" ] && loghas "SIGNING KEY MISMATCH"
cp "$T/guard.jks.real" "$R/core/guard.jks"

echo "== 14 missing guard.jks -> environment problem, never a new key"
push_change "core nokey" "bump 8"
mv "$R/core/guard.jks" "$T/jks.away"; d=$(deployed)
rc=$(run)
check "rc 1, not recorded, no key created" [ "$rc" = 1 -a "$(deployed)" = "$d" -a ! -e "$R/core/guard.jks" ] && loghas "ENVIRONMENT PROBLEM"
mv "$T/jks.away" "$R/core/guard.jks"
rc=$(run); check "deploys once the key is back" [ "$rc" = 0 -a "$(deployed)" = "$(origin_head)" ]

echo "== 15 build-only change with identical APK content -> recorded, no install"
push_change "core build comment" "sed -i '2i # comment only' core/build.sh"
n=$(installs); rc=$(run)
check "recorded without install" [ "$rc" = 0 -a "$(installs)" = "$n" -a "$(deployed)" = "$(origin_head)" ] && loghas "identical to installed APK"

echo "== 16 checkout protections"
push_change "docs 2" 'echo y >> README.md'
echo "local edit" >> "$R/README.md"; d=$(deployed); h=$(g rev-parse HEAD)
run >/dev/null; check "dirty checkout: not updated" [ "$(g rev-parse HEAD)" = "$h" -a "$(deployed)" = "$d" ] && loghas "local uncommitted changes"
g checkout -q -- README.md
g checkout -q -b feature; run >/dev/null
check "other branch: not updated" [ "$(g rev-parse HEAD)" = "$h" ] && loghas "not main"
g checkout -q main; g branch -qD feature
g commit -q --allow-empty -m "local only"; h2=$(g rev-parse HEAD); run >/dev/null
check "diverged main: not touched" [ "$(g rev-parse HEAD)" = "$h2" ] && loghas "diverged"
g reset -q --hard "$h"; rc=$(run)
check "clean again: fast-forwarded + recorded" [ "$rc" = 0 -a "$(g rev-parse HEAD)" = "$(origin_head)" -a "$(deployed)" = "$(origin_head)" ]

echo "== 17 GitHub unreachable: pending deploy still happens with the last fetched state"
push_change "core v9" "bump 9"
rm -f "$T/dev/online"; run >/dev/null            # fetches + fast-forwards, device offline
mv "$T/origin.git" "$T/origin.away"; touch "$T/dev/online"
rc=$(run)
check "deployed while fetch fails" [ "$rc" = 0 -a "$(deployed)" = "$(g rev-parse origin/main)" ] && loghas "continuing with last fetched origin/main"
mv "$T/origin.away" "$T/origin.git"

echo "== 18 lock: a second instance skips"
( flock 9; sleep 3 ) 9>"$R/.auto-update.lock" & sleep 0.3
run >/dev/null; wait $!
check "skipped" loghas "another run is active, skipping"

echo "== 18b an adb server started by a run must not keep the lock"
push_change "core v10" "bump 10"
touch "$T/dev/spawn_server"; rm -f "$T/dev/online"
run >/dev/null; sleep 0.5; : > "$R/auto-update.log.check"
rc=$(run)
if grep -q "another run is active" <(tail -n 2 "$R/auto-update.log"); then bad "lock leaked to background adb"; else ok "lock not leaked to background adb"; fi
rm -f "$T/dev/spawn_server" "$R/auto-update.log.check"; touch "$T/dev/online"; pkill -f "adb fork-server server .fake." || true
rc=$(run); check "deploys after that" [ "$rc" = 0 -a "$(deployed)" = "$(origin_head)" ]

echo "== 19 log rotation"
head -c 1200000 /dev/zero | tr '\0' 'x' | fold -w 100 >> "$R/auto-update.log"; run >/dev/null
check "log trimmed below 1 MB" [ "$(stat -c %s "$R/auto-update.log")" -lt 1048576 ]

echo "== 20 fake adb saw no unknown commands"
check "no unknown adb calls" [ ! -s "$T/dev/unknown" ]
[ -s "$T/dev/unknown" ] && cat "$T/dev/unknown"

echo
echo "RESULT: $PASS passed, $FAIL failed"
[ $FAIL = 0 ]
