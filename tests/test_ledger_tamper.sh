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
# Fix 1: the device signs with its own Ed25519 key, made on first run.
grep -q "INTACT AND SIGNED" ok.txt || { echo "FAIL: device ledger not reported as signed"; cat ok.txt; exit 1; }
[ -f guardian-device.key ] && [ -f guardian-device.pub ] || { echo "FAIL: device key pair not made"; exit 1; }
mode=$(stat -c %a guardian-device.key 2>/dev/null || stat -f %Lp guardian-device.key)
[ "$mode" = "600" ] || { echo "FAIL: private key mode is $mode, not 600"; exit 1; }
grep -q "$(cat guardian-device.pub)" guardian-device.key && { echo "FAIL: key file holds the public key, not the seed"; exit 1; }
# Checked with the public key alone, in a folder with no private key.
mkdir pubonly && cp guardian-ledger.log guardian-device.pub pubonly/
"$BIN/cg-verify" pubonly/guardian-ledger.log --pub pubonly/guardian-device.pub > pub.txt \
    || { echo "FAIL: public key alone did not verify"; cat pub.txt; exit 1; }
# Another device's public key must fail.
mkdir other && (cd other && "$BIN/clinic-guardian" --scenario normal --tick-ms 0 --no-color --quiet > /dev/null)
if "$BIN/cg-verify" guardian-ledger.log --pub other/guardian-device.pub > wrong.txt; then
    echo "FAIL: another device's key verified this ledger"; exit 1
fi
# The published demo key still works for the public replay, and says what it is.
mkdir demo && (cd demo && "$BIN/clinic-guardian" --demo-key --scenario normal --tick-ms 0 --no-color --quiet > /dev/null)
"$BIN/cg-verify" demo/guardian-ledger.log --demo-key > demo.txt || { echo "FAIL: demo-key ledger did not verify"; cat demo.txt; exit 1; }
grep -q "published demo key" demo.txt || { echo "FAIL: demo key not labelled"; cat demo.txt; exit 1; }
[ ! -f demo/guardian-device.key ] || { echo "FAIL: demo mode made a device key"; exit 1; }
echo "ledger tamper test: OK (edit on line $line detected; Ed25519 device key, public-key check, wrong key refused, demo key labelled)"
