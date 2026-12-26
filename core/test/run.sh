#!/bin/bash
# Lokale Tests der Tempowarnung (ohne Android-Geraet): bash core/test/run.sh
set -euo pipefail
cd "$(dirname "$0")"
J=${JAVA_HOME:-}; [ -n "$J" ] && PATH=$J/bin:$PATH
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
S=../src/local/k706/guard
javac -encoding UTF-8 -d "$O" stubs/android/*/*.java $S/LimitGate.java $S/SpeedLimit.java LimitGateTest.java SpeedLimitTest.java
java -cp "$O" local.k706.guard.LimitGateTest
java -cp "$O" local.k706.guard.SpeedLimitTest
