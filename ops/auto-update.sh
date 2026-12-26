#!/bin/bash
# K706 auto-update. Runs on mag from the systemd user timer k706-auto-update.timer (every 2 min).
#
#  1. git fetch origin main (if GitHub is unreachable, the last fetched origin/main is used).
#  2. Fast-forward the checkout to origin/main, but only if it is on branch main, has no local
#     changes to tracked files and is strictly behind. After a fast-forward the script re-executes
#     itself, so a new version of this script takes effect immediately.
#  3. If origin/main != .last_deployed_sha (new merged commit, or the K706 was offline/busy):
#       - core/ unchanged since the deployed commit -> only record the commit (device untouched).
#       - core/ changed -> wait until the K706 is reachable and idle (no phone call, no ringing,
#         no microphone recording, no other adb session from mag, no .deploy-hold file), then
#         build the exact commit from a clean `git archive` export with the local core/guard.jks,
#         check signature certificate (must equal the installed one), package name and
#         versionCode (no downgrade), save the installed APK as rollback copy, adb install -r,
#         verify (installed APK identical, GuardService running, HTTP /state valid JSON),
#         bring the dashboard back to the foreground if it was there before.
#         If the built APK is content-identical to the installed one, nothing is installed.
#       - On install/verification failure the previous APK is reinstalled (install -r -d),
#         GuardService restarted, dashboard restored, and the commit is written to
#         .last_failed_sha so it is not retried in a loop. Any new commit on main is tried again.
#     If the K706 is offline or busy, nothing is recorded; the next run retries.
#  Never touches branches other than main, never discards local changes, never pushes.
#
#  Usage:  ops/auto-update.sh            normal run (what the timer does)
#          ops/auto-update.sh --dry-run  fetch, report, and (if core/ changed) build + pre-checks in a
#                                        temp dir; no checkout change, no install, no state change
#  Files (repo root, all gitignored): auto-update.log, .last_deployed_sha, .last_failed_sha,
#          .deploy-hold (create to pause deploys), .deploy-backup/, .auto-update.lock, .auto-update.lastmsg
#  Env:    K706_ADB=<serial> override device address; K706_REPO, K706_BT, K706_SETTLE,
#          K706_RETRY_SLEEP are only meant for the test harness (ops/test/).
set -uo pipefail

SELF=$(readlink -f "$0")
REPO=${K706_REPO:-$(cd "$(dirname "$SELF")/.." && pwd)}
LOG=$REPO/auto-update.log
STATE=$REPO/.last_deployed_sha
FAILED=$REPO/.last_failed_sha
LASTMSG=$REPO/.auto-update.lastmsg
HOLD=$REPO/.deploy-hold
LOCK=$REPO/.auto-update.lock
BACKUPS=$REPO/.deploy-backup
PKG=local.k706.guard
BT=${K706_BT:-/home/chris/k706-fix-20261226/tools/dl-bt/android-14}
SETTLE=${K706_SETTLE:-6}
RETRY_SLEEP=${K706_RETRY_SLEEP:-5}
DRY=0
case "${1:-}" in
  --dry-run) DRY=1 ;;
  "") ;;
  *) echo "usage: $0 [--dry-run]" >&2; exit 2 ;;
esac

export PATH=$PATH:/usr/local/bin:/usr/bin:/bin
export LC_ALL=C.UTF-8 LANG=C.UTF-8   # javac (JDK 17) derives the source encoding from the locale

TTY=0; [ -t 1 ] && TTY=1
log() {
  local line
  line="$(date '+%Y-%m-%d %H:%M:%S %Z') $([ $DRY = 1 ] && echo '[dry-run] ')$*"
  printf '%s\n' "$line" >> "$LOG"
  if [ $TTY = 1 ] || [ $DRY = 1 ]; then printf '%s\n' "$line"; fi
}
# note: for states that repeat every run (offline, busy, hold, ...): log only when the message
# changes, or once per hour as a heartbeat. Keeps the log readable.
note() {
  local msg=$* now last_msg last_ts
  now=$(date +%s)
  if [ $DRY = 1 ]; then log "$msg"; return; fi
  if [ -f "$LASTMSG" ]; then
    last_ts=$(head -1 "$LASTMSG" 2>/dev/null); last_msg=$(tail -n +2 "$LASTMSG" 2>/dev/null)
    if [ "$last_msg" = "$msg" ] && [ $((now - ${last_ts:-0})) -lt 3600 ]; then return; fi
  fi
  log "$msg"
  printf '%s\n%s\n' "$now" "$msg" > "$LASTMSG"
}
clear_note() { rm -f "$LASTMSG"; }
record_failed() { [ $DRY = 1 ] || echo "$TARGET" > "$FAILED"; }

rotate_log() {
  if [ -f "$LOG" ] && [ "$(stat -c %s "$LOG")" -gt 1048576 ]; then
    tail -n 2000 "$LOG" > "$LOG.tmp" && mv "$LOG.tmp" "$LOG"
  fi
}

cd "$REPO" || exit 1

# ---- single instance ----
# The lock fd (9) is closed for every child (adb, build) so that a background adb server
# started from here can never keep the lock. After a fast-forward the script re-execs itself
# with the lock still held (K706_AU_LOCKED=1).
if [ "${K706_AU_LOCKED:-0}" != 1 ]; then
  exec 9>"$LOCK"
  if ! flock -n 9; then log "another run is active, skipping"; exit 0; fi
fi
rotate_log

ADB_BIN=$(command -v adb || true)
# every external command that may leave a background process (adb starts its server daemon)
# runs through tmo, which closes the lock fd
tmo() { local s=$1; shift; timeout "$s" "$@" 9>&-; }
GIT="git -c safe.directory=$REPO"

# ---- 1. fetch (skipped right after our own fast-forward + re-exec) ----
if [ "${K706_AU_LOCKED:-0}" != 1 ] && ! tmo 60 $GIT fetch --quiet origin main 2>>"$LOG"; then
  if $GIT rev-parse -q --verify origin/main >/dev/null; then
    note "fetch failed (offline or GitHub unreachable): continuing with last fetched origin/main"
  else
    note "fetch failed and no origin/main known yet, will retry next run"; exit 0
  fi
fi

REMOTE=$($GIT rev-parse origin/main) || exit 1
HEAD=$($GIT rev-parse HEAD) || exit 1
BRANCH=$($GIT rev-parse --abbrev-ref HEAD)

# ---- 2. checkout must be main, clean and equal to (or fast-forwardable to) origin/main ----
if [ "$BRANCH" != "main" ]; then
  note "checkout is on branch '$BRANCH', not main: not updating or deploying (origin/main ${REMOTE:0:8})"; exit 0
fi
if [ -n "$($GIT status --porcelain --untracked-files=no)" ]; then
  note "local uncommitted changes in tracked files: not updating or deploying (origin/main ${REMOTE:0:8})"; exit 0
fi
if [ "$HEAD" != "$REMOTE" ]; then
  if ! $GIT merge-base --is-ancestor "$HEAD" "$REMOTE"; then
    note "local main (${HEAD:0:8}) is ahead of or diverged from origin/main (${REMOTE:0:8}): not touching it"; exit 0
  fi
  if [ $DRY = 1 ]; then
    log "would fast-forward ${HEAD:0:8} -> ${REMOTE:0:8}"
  elif [ "${K706_AU_LOCKED:-0}" = 1 ]; then
    log "fast-forward loop detected, stopping"; exit 1
  else
    if $GIT merge --ff-only --quiet "$REMOTE" 9>&- >>"$LOG" 2>&1; then
      log "fast-forwarded ${HEAD:0:8} -> ${REMOTE:0:8}"; clear_note
      K706_AU_LOCKED=1 exec "$SELF" "$@"
    fi
    log "fast-forward failed"; exit 1
  fi
fi

TARGET=$REMOTE
DEPLOYED=$(cat "$STATE" 2>/dev/null || true)

if [ "$DEPLOYED" = "$TARGET" ]; then
  [ $DRY = 1 ] && log "up to date: deployed ${DEPLOYED:0:8} == origin/main"
  exit 0
fi

if [ -f "$FAILED" ] && [ "$(cat "$FAILED")" = "$TARGET" ]; then
  note "commit ${TARGET:0:8} failed to deploy before (see log): not retrying until main changes"
  exit 0
fi

# ---- 3. does core/ differ from what is deployed? ----
CORE_CHANGED=1
if [ -n "$DEPLOYED" ] && $GIT cat-file -e "$DEPLOYED^{commit}" 2>/dev/null; then
  if $GIT diff --quiet "$DEPLOYED" "$TARGET" -- core/; then CORE_CHANGED=0; fi
fi

record_deployed() {
  echo "$TARGET" > "$STATE.tmp" && mv "$STATE.tmp" "$STATE"
  rm -f "$FAILED"; clear_note
}

if [ $CORE_CHANGED = 0 ]; then
  if [ $DRY = 1 ]; then log "${TARGET:0:8}: core/ unchanged since ${DEPLOYED:0:8}, would only record"; exit 0; fi
  record_deployed
  log "commit ${TARGET:0:8} recorded (core/ unchanged since ${DEPLOYED:0:8}, nothing to install)"
  exit 0
fi

if [ -f "$HOLD" ]; then
  note "commit ${TARGET:0:8} pending: deploy hold active ($HOLD exists)"; exit 0
fi

# ---- environment: build tools and the signing key must exist (never build with a new key) ----
for f in "$BT/apksigner" "$BT/aapt2" "$REPO/core/guard.jks"; do
  if [ ! -e "$f" ]; then note "ENVIRONMENT PROBLEM: $f missing, cannot deploy ${TARGET:0:8}"; exit 1; fi
done
if [ -z "$ADB_BIN" ]; then note "ENVIRONMENT PROBLEM: adb not found"; exit 1; fi

# ---- device reachability ----
DEV=$("$REPO/ops/k706-device.sh" 2>/dev/null 9>&- || true)
online=0
if [ -n "$DEV" ]; then
  tmo 15 adb connect "$DEV" >/dev/null 2>&1 || true
  [ "$(tmo 10 adb -s "$DEV" get-state 2>/dev/null)" = "device" ] && online=1
fi
if [ $online = 0 ]; then
  note "commit ${TARGET:0:8} pending: K706 not reachable, will retry"; exit 0
fi
dsh() { local t=$1; shift; tmo "$t" adb -s "$DEV" shell "$@" 2>/dev/null | tr -d '\r'; }

# ---- busy check: never disturb a phone call, ringing, a mic recording or other adb work ----
busy_reason() {
  local host_ip=${DEV%:*} out mode
  # other adb sessions from mag to the K706 (e.g. the microphone work), not counting the adb server
  if pgrep -af 'adb' 2>/dev/null | grep -v 'fork-server' | grep -F -- "$host_ip" \
       | grep -qE ' (shell|install|install-multiple|push|pull|exec-out|sideload)( |$)'; then
    echo "another adb session to the K706 is active on mag"; return
  fi
  out=$(dsh 25 'echo "@@CALL"; dumpsys telephony.registry 2>/dev/null | grep mCallState
    echo "@@PS"; ps -A -o ARGS 2>/dev/null | grep -E "app_proces[s].* Rec( |$)|[k]706-mic"
    echo "@@AUDIO"; dumpsys audio 2>/dev/null
    echo "@@END"')
  case "$out" in *@@END*) ;; *) echo "busy check failed (no answer from K706)"; return;; esac
  sect() { printf '%s\n' "$out" | awk -v s="@@$1" '$0==s{f=1;next} /^@@/{f=0} f'; }
  local audio; audio=$(sect AUDIO)
  if sect CALL | grep -qE 'mCallState=[12]'; then echo "phone call (telephony)"; return; fi
  mode=$(printf '%s\n' "$audio" | grep -m1 -oE 'mode \(internal\) = [A-Z_]+')
  case "$mode" in *IN_CALL*|*IN_COMMUNICATION*|*RINGTONE*) echo "audio mode ${mode##*= }"; return;; esac
  # audio focus stack: indented entries below the header, up to the next unindented line
  if printf '%s\n' "$audio" | awk '/^Audio Focus stack entries/{f=1;next} f && /^[^ \t]/{f=0} f' \
       | grep -qE 'usage=USAGE_(VOICE_COMMUNICATION|NOTIFICATION_RINGTONE)'; then
    echo "call/ringtone holds audio focus"; return
  fi
  if printf '%s\n' "$audio" | grep -qE 'state:started.*usage=USAGE_(VOICE_COMMUNICATION|NOTIFICATION_RINGTONE)'; then
    echo "call/ringtone audio playing"; return
  fi
  # active recordings are listed between the RecordActivityMonitor header and its event log
  if printf '%s\n' "$audio" | awk '/^RecordActivityMonitor dump time/{f=1;next} /^Audio event log/{f=0} f && NF' | grep -q .; then
    echo "microphone recording active"; return
  fi
  if [ -n "$(sect PS)" ]; then echo "microphone tool running on K706"; return; fi
}
busy=$(busy_reason)
if [ -n "$busy" ]; then
  note "commit ${TARGET:0:8} pending: K706 busy ($busy), will retry"; exit 0
fi

# ---- build the exact commit in a clean temp dir ----
WORK=$(mktemp -d "${TMPDIR:-/tmp}/k706-au.XXXXXX") || exit 1
trap 'rm -rf "$WORK"' EXIT
if ! $GIT archive "$TARGET" core | tar -x -C "$WORK"; then log "git archive failed"; exit 1; fi
cp "$REPO/core/guard.jks" "$WORK/core/guard.jks" || exit 1
[ $DRY = 1 ] || log "building ${TARGET:0:8} (deployed: ${DEPLOYED:0:8})"
if ! (cd "$WORK/core" && bash build.sh) 9>&- > "$WORK/build.log" 2>&1; then
  cat "$WORK/build.log" >> "$LOG"
  log "BUILD FAILED for ${TARGET:0:8}: nothing installed"; record_failed; exit 1
fi
APK=$WORK/core/k706-core.apk

if ! "$BT/apksigner" verify "$APK" >/dev/null 2>&1; then
  log "SIGNATURE INVALID for ${TARGET:0:8}: nothing installed"; record_failed; exit 1
fi
cert() { "$BT/apksigner" verify --print-certs "$1" 2>/dev/null | grep -m1 'certificate SHA-256 digest' | awk '{print $NF}'; }
NEWCERT=$(cert "$APK")
BADGING=$("$BT/aapt2" dump badging "$APK" 2>/dev/null)
NEWPKG=$(printf '%s\n' "$BADGING" | grep -m1 -oE "^package: name='[^']+'" | cut -d"'" -f2)
NEWVC=$(printf '%s\n' "$BADGING" | grep -m1 -oE "versionCode='[0-9]+'" | grep -oE '[0-9]+')
NEWVN=$(printf '%s\n' "$BADGING" | grep -m1 -oE "versionName='[^']*'" | cut -d"'" -f2)
if [ "$NEWPKG" != "$PKG" ] || [ -z "$NEWVC" ] || [ -z "$NEWCERT" ]; then
  log "BUILT APK INVALID for ${TARGET:0:8} (package '$NEWPKG', versionCode '$NEWVC'): nothing installed"
  record_failed; exit 1
fi

# ---- installed APK: rollback copy, certificate, versionCode, content ----
OLDPATH=$(dsh 10 pm path $PKG | grep -m1 '^package:' | cut -d: -f2)
PREV=$WORK/installed.apk
OLDVC=""
if [ -n "$OLDPATH" ]; then
  if ! tmo 60 adb -s "$DEV" pull "$OLDPATH" "$PREV" >/dev/null 2>&1 || [ ! -s "$PREV" ]; then
    note "commit ${TARGET:0:8} pending: could not copy the installed APK for rollback, will retry"; exit 0
  fi
  OLDVC=$(dsh 10 dumpsys package $PKG | grep -m1 -oE 'versionCode=[0-9]+' | cut -d= -f2)
  OLDCERT=$(cert "$PREV")
  if [ "$OLDCERT" != "$NEWCERT" ]; then
    log "SIGNING KEY MISMATCH for ${TARGET:0:8}: built with ${NEWCERT:0:16}, installed ${OLDCERT:0:16}: nothing installed"
    record_failed; exit 1
  fi
  if [ -n "$OLDVC" ] && [ "$NEWVC" -lt "$OLDVC" ]; then
    log "VERSION DOWNGRADE for ${TARGET:0:8} (versionCode $OLDVC -> $NEWVC): nothing installed"
    record_failed; exit 1
  fi
  if python3 -I - "$APK" "$PREV" <<'EOF'
import sys, zipfile, hashlib
def content(p):
    z = zipfile.ZipFile(p)
    return {n: hashlib.sha256(z.read(n)).hexdigest() for n in z.namelist() if not n.startswith('META-INF/')}
sys.exit(0 if content(sys.argv[1]) == content(sys.argv[2]) else 1)
EOF
  then
    if [ $DRY = 1 ]; then log "${TARGET:0:8}: built APK is content-identical to the installed one, would only record"; exit 0; fi
    record_deployed
    log "commit ${TARGET:0:8} recorded (built APK identical to installed APK, nothing to install)"
    exit 0
  fi
fi

if [ $DRY = 1 ]; then
  log "${TARGET:0:8} built OK (v$NEWVN, versionCode ${OLDVC:-none} -> $NEWVC, same key); would install now"
  exit 0
fi

# re-check right before touching the device (the build took a while)
busy=$(busy_reason)
if [ -n "$busy" ]; then note "commit ${TARGET:0:8} pending: K706 busy ($busy), will retry"; exit 0; fi
[ -f "$HOLD" ] && { note "commit ${TARGET:0:8} pending: deploy hold active"; exit 0; }

mkdir -p "$BACKUPS"
HAVE_PREV=0
if [ -n "$OLDPATH" ]; then cp -f "$PREV" "$BACKUPS/previous.apk" && HAVE_PREV=1; fi

resumed() { dsh 10 dumpsys activity activities | grep -m1 'mResumedActivity'; }
FG_BEFORE=0
case "$(resumed)" in *"$PKG/.DashActivity"*) FG_BEFORE=1;; esac

installed_matches() {  # $1 = local apk
  local p s
  p=$(dsh 10 pm path $PKG | grep -m1 '^package:' | cut -d: -f2)
  [ -n "$p" ] || return 1
  s=$(dsh 20 md5sum "$p" | awk '{print $1}')
  [ -n "$s" ] && [ "$s" = "$(md5sum "$1" | awk '{print $1}')" ]
}
start_service() {
  for _ in 1 2 3 4 5 6; do
    if dsh 10 dumpsys activity services $PKG | grep -q "$PKG/.GuardService"; then return 0; fi
    dsh 10 am start-foreground-service -n $PKG/.GuardService >/dev/null
    sleep "$RETRY_SLEEP"
  done
  return 1
}
http_ok() {
  local port
  for _ in 1 2 3; do
    port=$(tmo 10 adb -s "$DEV" forward tcp:0 tcp:8706 2>/dev/null | tr -dc '0-9')
    if [ -n "$port" ]; then
      if curl -s -m 8 "http://127.0.0.1:$port/state" | python3 -I -c 'import sys,json; json.load(sys.stdin)' 2>/dev/null; then
        tmo 10 adb -s "$DEV" forward --remove "tcp:$port" >/dev/null 2>&1; return 0
      fi
      tmo 10 adb -s "$DEV" forward --remove "tcp:$port" >/dev/null 2>&1
    fi
    sleep "$RETRY_SLEEP"
  done
  return 1
}
restore_dashboard() {
  [ $FG_BEFORE = 1 ] || return 0
  case "$(resumed)" in *"$PKG/.DashActivity"*) return 0;; esac
  dsh 10 am start -n $PKG/.DashActivity >/dev/null
  sleep 2
  case "$(resumed)" in
    *"$PKG/.DashActivity"*) log "dashboard was in the foreground before, brought back";;
    *) log "WARNING: could not bring the dashboard back to the foreground";;
  esac
}
rollback() {
  log "DEPLOY FAILED for ${TARGET:0:8}: $1"
  record_failed
  if [ $HAVE_PREV = 0 ]; then
    log "package was not installed before, nothing to roll back to"; return
  fi
  if installed_matches "$PREV"; then
    log "installed APK is still the previous one, no reinstall needed"
  else
    local out
    out=$(tmo 120 adb -s "$DEV" install -r -d "$PREV" 2>&1); printf '%s\n' "$out" >> "$LOG"
    if printf '%s\n' "$out" | grep -q '^Success' && installed_matches "$PREV"; then
      log "rolled back to the previous APK (versionCode ${OLDVC:-?})"
    else
      log "ROLLBACK FAILED - manual check needed, previous APK: $BACKUPS/previous.apk"
    fi
  fi
  start_service || log "WARNING: GuardService not running after rollback"
  http_ok || log "WARNING: HTTP /state not answering after rollback"
  restore_dashboard
}

# ---- install ----
log "installing ${TARGET:0:8} (v$NEWVN, versionCode ${OLDVC:-none} -> $NEWVC)"
OUT=$(tmo 120 adb -s "$DEV" install -r "$APK" 2>&1); RC=$?
printf '%s\n' "$OUT" >> "$LOG"
if [ $RC -ne 0 ] || ! printf '%s\n' "$OUT" | grep -q '^Success'; then
  rollback "adb install failed (rc=$RC)"; exit 1
fi

# ---- verify ----
sleep "$SETTLE"
why=""
if ! installed_matches "$APK"; then why="installed APK differs from the built APK"
elif ! start_service; then why="GuardService not running after install"
elif ! http_ok; then why="HTTP /state not answering valid JSON after install"
fi
if [ -n "$why" ]; then rollback "$why"; exit 1; fi

restore_dashboard
cp -f "$APK" "$BACKUPS/deployed-${TARGET:0:8}.apk" 2>/dev/null || true
ls -1t "$BACKUPS"/deployed-*.apk 2>/dev/null | tail -n +6 | xargs -r rm -f
record_deployed
log "DEPLOYED ${TARGET:0:8} OK (v$NEWVN, versionCode ${OLDVC:-none} -> $NEWVC), verified APK + GuardService + /state"
exit 0
