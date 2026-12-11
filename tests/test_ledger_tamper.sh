#!/bin/sh
# End-to-end: run a scenario, verify the ledger, tamper with it, verify again.
# Usage: sh tests/test_ledger_tamper.sh BUILD_DIR
set -eu
BIN="${1:-build/host}"
BIN="$(cd "$BIN" && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"

"$BIN/clinic-guardian" --scenario fridge-failure --tick-ms 0 --no-color --quiet > run.txt
"$BIN/cg-verify" guardian-ledger.log > ok.txt || { echo "FAIL: fresh ledger did not verify"; cat ok.txt; exit 1; }

# Make the vaccine fridge look as if it stayed cold: rewrite one temperature.
line=$(grep -n 'TEMP_HIGH' guardian-ledger.log | head -1 | cut -d: -f1)
[ -n "$line" ] || { echo "FAIL: scenario logged no TEMP_HIGH"; exit 1; }
sed "${line}s/Vaccine fridge at [0-9.]* C/Vaccine fridge at 7.9 C/" guardian-ledger.log > edited.log

if "$BIN/cg-verify" edited.log > bad.txt; then
    echo "FAIL: tampered ledger passed verification"; exit 1
fi
grep -q "line $line" bad.txt || { echo "FAIL: wrong line reported"; cat bad.txt; exit 1; }

# The guardian must refuse to keep writing into a tampered ledger.
if "$BIN/clinic-guardian" --ledger edited.log --tick-ms 0 --scenario normal > /dev/null 2>&1; then
    echo "FAIL: guardian accepted a tampered ledger"; exit 1
fi
echo "ledger tamper test: OK (edit on line $line detected)"
