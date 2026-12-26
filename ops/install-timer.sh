#!/bin/bash
# Installs/updates the systemd user units of the auto-updater on mag and (re)starts the timer.
set -euo pipefail
cd "$(dirname "$0")/systemd"
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}
D=$HOME/.config/systemd/user
mkdir -p "$D"
install -m 644 k706-auto-update.service k706-auto-update.timer "$D/"
systemctl --user daemon-reload
systemctl --user enable --now k706-auto-update.timer
systemctl --user list-timers k706-auto-update.timer --no-pager
