#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Runs the service-handle prototype scenarios. Usage: ./run-scenarios.sh <build dir>
B=${1:?build dir}
P10=$B/spike-provider; P11=$B/v11/spike-provider-11; H=$B/spike-host
export QT_LOGGING_RULES="qt.remoteobjects*=false"
export QT_FORCE_STDERR_LOGGING=1   # else Qt may log to journald
stop() { kill "$1" 2>/dev/null; wait "$1" 2>/dev/null; }

echo "=== A: static replica, provider 1.0 killed at 3 s, restarted at 5 s"
$P10 & p=$!; sleep 0.5
$H static 9 & h=$!
sleep 3; stop $p; echo "--- provider killed"
sleep 2; $P10 & p=$!; echo "--- provider restarted"
wait $h; stop $p

echo; echo "=== B: static 1.0 replica, provider 1.1 (one property more)"
$P11 & p=$!; sleep 0.5
$H static 4; stop $p

echo; echo "=== B2: static 1.0 replica (MediaV10), provider 1.1 that also publishes the 1.0 API"
$P11 & p=$!; sleep 0.5
$H static10 4; stop $p

echo; echo "=== C: dynamic replica, host first, provider 1.1 starts at 1 s"
$H dynamic 5 & h=$!; sleep 1
$P11 & p=$!
wait $h; stop $p

echo; echo "=== D: dynamic replica, provider killed at 3 s, restarted at 5 s"
$P10 & p=$!; sleep 0.5
$H dynamic 9 & h=$!
sleep 3; stop $p; echo "--- provider killed"
sleep 2; $P10 & p=$!; echo "--- provider restarted"
wait $h; stop $p
