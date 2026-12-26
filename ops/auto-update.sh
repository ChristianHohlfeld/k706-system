#!/bin/bash
# K706 auto-update (runs on mag from the systemd user timer k706-auto-update.timer, every 2 min).
#
#  1. git fetch origin main in /home/chris/k706-system
#  2. if the checkout is behind origin/main: fast-forward (only if clean and on branch main)
#  3. if origin/main != .last_deployed_sha  (new merged commit, or K706 was offline last time):
#       - if core/ changed since the deployed commit: build core, check signature + versionCode,
#         keep the currently installed APK as rollback copy, adb install -r, verify the installed
#         APK, the GuardService and HTTP /state; on failure reinstall the previous APK.
#       - if core/ did not change: nothing to install, just record the commit.
#       - record the deployed commit in .last_deployed_sha
#     If the K706 is offline or busy (phone call / mic recording), nothing is recorded and the
#     next timer run retries automatically.
#  Never touches branches other than main, never discards local changes.
#
#  Options: --dry-run   fetch + report only, no checkout change, no build, no install
#  Env:     K706_ADB=<serial>  override device address
set -uo pipefail

REPO=/home/chris/k706-system
LOG=$REPO/auto-update.log
STATE=$REPO/.last_deployed_sha
FAILED=$REPO/.last_failed_sha
LOCK=$REPO/.auto-update.lock
BACKUPS=$REPO/.deploy-backup
PKG=local.k706.guard
DRY=0
[ "${1:-}" = "--dry-run" ] && DRY=1

export PATH=/usr/local/bin:/usr/bin:/bin:$PATH

log() { printf '%s %s\n' "$(date '+%Y-%m-%d %H:%M:%S %Z')" "$*" >> "$LOG"; }

rotate_log() {
  if [ -f "$LOG" ] && [ "$(stat -c %s "$LOG")" -gt 1048576 ]; then
    tail -n 2000 "$LOG" > "$LOG.tmp" && mv "$LOG.tmp" "$LOG"
  fi
}

cd "$REPO" || exit 1
exec 9>"$LOCK"
if ! flock -n 9; then log "another run is active, skipping"; exit 0; fi
rotate_log

GIT="git -c safe.directory=$REPO"

if ! timeout 60 $GIT fetch --quiet origin main 2>>"$LOG"; then
  log "fetch failed (offline or GitHub unreachable), will retry next run"; exit 0
fi

REMOTE=$($GIT rev-parse origin/main)
HEAD=$($GIT rev-parse HEAD)
BRANCH=$($GIT rev-parse --abbrev-ref HEAD)

if [ "$HEAD" != "$REMOTE" ]; then
  if [ "$BRANCH" != "main" ]; then
    log "checkout is on branch '$BRANCH', not main: not updating (remote ${REMOTE:0:8})"; exit 0
  fi
  if [ -n "$($GIT status --porcelain --untracked-files=no)" ]; then
    log "local uncommitted changes present: not updating checkout (remote ${REMOTE:0:8})"; exit 0
  fi
  if $GIT merge-base --is-ancestor "$HEAD" "$REMOTE"; then
    if [ $DRY = 1 ]; then
      log "[dry-run] would fast-forward ${HEAD:0:8} -> ${REMOTE:0:8}"
    else
      if $GIT merge --ff-only --quiet "$REMOTE" >>"$LOG" 2>&1; then
        log "fast-forwarded ${HEAD:0:8} -> ${REMOTE:0:8}"; HEAD=$REMOTE
      else
        log "fast-forward failed"; exit 1
      fi
    fi
  else
    log "local main (${HEAD:0:8}) is ahead of or diverged from origin/main (${REMOTE:0:8}): not touching it"
    exit 0
  fi
fi

TARGET=$REMOTE
DEPLOYED=$(cat "$STATE" 2>/dev/null || true)

if [ "$DEPLOYED" = "$TARGET" ]; then
  [ $DRY = 1 ] && log "[dry-run] up to date: deployed ${DEPLOYED:0:8} == origin/main"
  exit 0
fi

if [ -f "$FAILED" ] && [ "$(cat "$FAILED")" = "$TARGET" ]; then
  log "commit ${TARGET:0:8} failed to deploy before and was rolled back: not retrying until main changes"
  exit 0
fi

# Does core/ differ from what is deployed?
CORE_CHANGED=1
if [ -n "$DEPLOYED" ] && $GIT cat-file -e "$DEPLOYED^{commit}" 2>/dev/null; then
  if $GIT diff --quiet "$DEPLOYED" "$TARGET" -- core/; then CORE_CHANGED=0; fi
fi

# ---- device reachability ----
DEV=$("$REPO/ops/k706-device.sh" 2>/dev/null || true)
online=0
if [ -n "$DEV" ]; then
  timeout 15 adb connect "$DEV" >/dev/null 2>&1 || true
  [ "$(timeout 10 adb -s "$DEV" get-state 2>/dev/null)" = "device" ] && online=1
fi
if [ $online = 0 ]; then
  log "commit ${TARGET:0:8} pending: K706 not reachable over Tailscale, will retry next run"
  exit 0
fi

if [ $CORE_CHANGED = 0 ]; then
  if [ $DRY = 1 ]; then log "[dry-run] ${TARGET:0:8}: core/ unchanged since ${DEPLOYED:0:8}, would only record"; exit 0; fi
  echo "$TARGET" > "$STATE"
  log "commit ${TARGET:0:8} deployed (core/ unchanged since ${DEPLOYED:0:8}, no install needed)"
  exit 0
fi

# ---- busy check: never disturb a phone call or an active mic recording ----
busy=""
if timeout 10 adb -s "$DEV" shell 'dumpsys telephony.registry' 2>/dev/null | grep -qE 'mCallState=[12]'; then busy="phone call"; fi
MODE=$(timeout 10 adb -s "$DEV" shell 'dumpsys audio' 2>/dev/null | grep -m1 -oE 'mode \(internal\) = [A-Z_]+' || true)
case "$MODE" in *IN_CALL*|*IN_COMMUNICATION*|*RINGTONE*) busy="audio $MODE";; esac
if timeout 10 adb -s "$DEV" shell 'ps -A -o ARGS' 2>/dev/null | grep -qE '(^|/)Rec( |$)|k706-mic/rec'; then busy="mic recording"; fi
if [ -n "$busy" ]; then
  log "commit ${TARGET:0:8} pending: K706 busy ($busy), will retry next run"
  exit 0
fi

if [ $DRY = 1 ]; then
  log "[dry-run] would build core and deploy ${TARGET:0:8} to K706 (deployed: ${DEPLOYED:0:8})"
  exit 0
fi

# ---- build ----
log "deploying ${TARGET:0:8} (previous: ${DEPLOYED:0:8})"
if ! (cd "$REPO/core" && bash build.sh) >>"$LOG" 2>&1; then
  log "BUILD FAILED for ${TARGET:0:8}: nothing installed"; echo "$TARGET" > "$FAILED"; exit 1
fi
APK=$REPO/core/k706-core.apk
BT=/home/chris/k706-fix-20261226/tools/dl-bt/android-14
if ! "$BT/apksigner" verify "$APK" >>"$LOG" 2>&1; then
  log "signature verification failed for ${TARGET:0:8}: nothing installed"; echo "$TARGET" > "$FAILED"; exit 1
fi

# ---- rollback copy of the installed APK ----
mkdir -p "$BACKUPS"
PREV=$BACKUPS/previous.apk
OLDPATH=$(timeout 10 adb -s "$DEV" shell pm path $PKG 2>/dev/null | head -1 | cut -d: -f2 | tr -d '\r')
HAVE_PREV=0
if [ -n "$OLDPATH" ] && timeout 30 adb -s "$DEV" pull "$OLDPATH" "$PREV" >/dev/null 2>&1; then HAVE_PREV=1; fi
OLDVC=$(timeout 10 adb -s "$DEV" shell dumpsys package $PKG 2>/dev/null | grep -m1 -oE 'versionCode=[0-9]+' | cut -d= -f2)
NEWVC=$("$BT/aapt2" dump badging "$APK" 2>/dev/null | grep -m1 -oE "versionCode='[0-9]+'" | grep -oE '[0-9]+')
FG_BEFORE=$(timeout 10 adb -s "$DEV" shell dumpsys activity activities 2>/dev/null | grep -m1 -oE 'local\.k706\.guard/\.DashActivity' || true)

rollback() {
  local why=$1
  log "DEPLOY FAILED for ${TARGET:0:8}: $why"
  if [ $HAVE_PREV = 1 ]; then
    if timeout 60 adb -s "$DEV" install -r -d "$PREV" >>"$LOG" 2>&1; then
      log "rolled back to previous APK (versionCode ${OLDVC:-?})"
    else
      log "ROLLBACK INSTALL FAILED - manual check needed: $PREV"
    fi
  else
    log "no previous APK saved, cannot roll back automatically"
  fi
  echo "$TARGET" > "$FAILED"
}

OUT=$(timeout 90 adb -s "$DEV" install -r "$APK" 2>&1); RC=$?
echo "$OUT" >> "$LOG"
if [ $RC -ne 0 ] || ! echo "$OUT" | grep -q '^Success'; then
  rollback "adb install failed (rc=$RC)"
  exit 1
fi

# ---- verify ----
sleep 6
ok=1; why=""
NEWPATH=$(timeout 10 adb -s "$DEV" shell pm path $PKG 2>/dev/null | head -1 | cut -d: -f2 | tr -d '\r')
SUM_DEV=$(timeout 10 adb -s "$DEV" shell md5sum "$NEWPATH" 2>/dev/null | awk '{print $1}')
SUM_LOC=$(md5sum "$APK" | awk '{print $1}')
[ -n "$SUM_DEV" ] && [ "$SUM_DEV" = "$SUM_LOC" ] || { ok=0; why="installed APK differs from built APK"; }
if [ $ok = 1 ]; then
  svc=0
  for i in 1 2 3 4 5 6; do
    if timeout 10 adb -s "$DEV" shell dumpsys activity services $PKG 2>/dev/null | grep -q "$PKG/.GuardService"; then svc=1; break; fi
    timeout 10 adb -s "$DEV" shell am start-foreground-service -n $PKG/.GuardService >/dev/null 2>&1 || true
    sleep 5
  done
  [ $svc = 1 ] || { ok=0; why="GuardService not running after install"; }
fi
if [ $ok = 1 ]; then
  timeout 10 adb -s "$DEV" forward tcp:8706 tcp:8706 >/dev/null 2>&1 || true
  if ! curl -s -m 8 http://127.0.0.1:8706/state | python3 -c 'import sys,json; json.load(sys.stdin)' 2>/dev/null; then
    ok=0; why="HTTP /state not answering valid JSON after install"
  fi
fi

if [ $ok = 0 ]; then
  rollback "$why"
  exit 1
fi

# restore dashboard if it was in the foreground before the update
if [ -n "$FG_BEFORE" ]; then
  NOW=$(timeout 10 adb -s "$DEV" shell dumpsys activity activities 2>/dev/null | grep -m1 -E 'mResumedActivity' || true)
  case "$NOW" in *local.k706.guard/.DashActivity*) ;; *)
    timeout 10 adb -s "$DEV" shell am start -n $PKG/.DashActivity >/dev/null 2>&1 || true
    log "dashboard was in foreground before update, brought back";;
  esac
fi

cp -f "$APK" "$BACKUPS/deployed-${TARGET:0:8}.apk" 2>/dev/null || true
ls -1t "$BACKUPS"/deployed-*.apk 2>/dev/null | tail -n +6 | xargs -r rm -f
echo "$TARGET" > "$STATE"
rm -f "$FAILED"
log "DEPLOYED ${TARGET:0:8} OK (versionCode ${OLDVC:-?} -> ${NEWVC:-?}), verified APK + GuardService + /state"
exit 0
