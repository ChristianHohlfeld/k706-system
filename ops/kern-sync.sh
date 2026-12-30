#!/bin/bash
# Offline, deterministische Übernahme. Keine Karten, Hostprogramme oder privaten Lizenzadressen.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
exec nice -n 19 python3 -I "$ROOT/ops/kern-sync.py" "$@"
