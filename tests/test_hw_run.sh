#!/bin/sh
# A whole night with real-hardware options: a probe file replaces the
# simulated vaccine fridge, a missing probe raises the probe alarm, and an
# unreachable relay is reported (and the ledger still verifies).
# SPDX-License-Identifier: MIT
set -e
OUT=${1:-build/host}
BIN=$(cd "$OUT" && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cd "$T"
echo 4.20 > probe
"$BIN/clinic-guardian" -s demo -t 0 --demo-key --no-alarm-service --no-color \
    --sensor vaccine_fridge=file:"$T/probe" --sensor blood_fridge=w1:"$T/missing" \
    --relay modbus:127.0.0.1:1 -l run.log > out.txt 2>&1
fail() { echo "hardware run test: FAIL - $1"; cat out.txt | head -20; exit 1; }
grep -q "real probe file:" out.txt || fail "probe not announced"
grep -q "vaccine 4.2C" out.txt || fail "probe value not used"
grep -q "Blood fridge temperature probe not responding" out.txt || fail "missing probe not alarmed"
grep -q "not switched: cannot reach the relay" out.txt || fail "relay failure not reported"
grep -q "life support has no relay" out.txt || fail "life support line missing"
"$BIN/cg-verify" --demo-key run.log > v.txt || fail "ledger does not verify"
grep -q "|HARDWARE|" run.log || fail "no HARDWARE ledger lines"
"$BIN/clinic-guardian" --sensor oxygen=file:x -s demo -t 0 > bad.txt 2>&1 && fail "oxygen sensor accepted"
"$BIN/clinic-guardian" --relay gpio:4 -s demo -t 0 > bad.txt 2>&1 && fail "bad relay accepted"
"$BIN/cg-hw" relay sim oxygen off > hw.txt && fail "cg-hw switched oxygen"
grep -q "REFUSED oxygen is life support" hw.txt || fail "cg-hw refusal text"
"$BIN/cg-hw" read file:"$T/probe" | grep -q "^4.200 C$" || fail "cg-hw read"
echo "hardware run test: OK (probe file used, missing probe alarmed, relay failure reported, ledger intact)"
