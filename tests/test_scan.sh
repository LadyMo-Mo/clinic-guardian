#!/bin/sh
# cg-scan end to end: a scanner's raw DataMatrix data in, a verdict out.
# Usage: sh tests/test_scan.sh BUILD_DIR   (run from the repository root)
set -eu
BIN="${1:-build/host}"
GS=$(printf '\035')
out=$("$BIN/cg-scan" --today 2026-12-15 --regulator MCAZ "]d2010290000100059817270430${GS}10AMX2704${GS}21SN1") \
    || { echo "FAIL: a good pack did not pass"; echo "$out"; exit 1; }
echo "$out" | grep -q "PASS OK" || { echo "FAIL: no PASS line"; echo "$out"; exit 1; }
echo "$out" | grep -q "MCAZ not reachable" || { echo "FAIL: regulator slot not named as not reachable"; exit 1; }
if out=$(printf '%s\n' "]d2010290000100059817251130${GS}10AMX2511${GS}21SN2" | "$BIN/cg-scan" --today 2026-12-15); then
    echo "FAIL: a recalled batch passed"; exit 1
fi
echo "$out" | grep -q "STOP RECALLED" || { echo "FAIL: recall not reported"; echo "$out"; exit 1; }
if "$BIN/cg-scan" --today 2026-12-15 "]d2010290000100059817270430${GS}10A${GS}21Z" "(01)02900001000598(17)270430(10)A(21)Z" > dup.txt 2>&1; then
    rm -f dup.txt; echo "FAIL: the same serial twice passed"; exit 1
fi
grep -q "SERIAL_USED" dup.txt || { cat dup.txt; rm -f dup.txt; echo "FAIL: copied code not caught"; exit 1; }
rm -f dup.txt
echo "scan test: OK (raw DataMatrix read, recall stopped, copied code caught, regulator slot honest)"
