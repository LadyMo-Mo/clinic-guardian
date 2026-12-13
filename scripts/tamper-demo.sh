#!/bin/sh
# Show the tamper-proof ledger at work (good for the demo video).
#
#   sh scripts/tamper-demo.sh [BIN_DIR]
#
# 1. runs the fridge-failure scenario, 2. verifies the ledger,
# 3. "fixes" the record so the fridge looks like it stayed cold,
# 4. verifies again and shows the edit being caught.
set -eu
BIN="${1:-build/host}"
LEDGER=tamper-demo-ledger.log
rm -f "$LEDGER" "$LEDGER.edited"

echo "== 1. A vaccine fridge fails and nobody comes =="
"$BIN/clinic-guardian" --scenario fridge-failure --tick-ms 0 --quiet --ledger "$LEDGER" | grep -E "ALARM|ESCALATE" || true

echo
echo "== 2. Check the record =="
"$BIN/cg-verify" "$LEDGER"

echo
echo "== 3. Someone edits the record so the fridge looks fine =="
line=$(grep -n 'TEMP_HIGH' "$LEDGER" | head -1 | cut -d: -f1)
echo "before: $(sed -n "${line}p" "$LEDGER" | cut -d'|' -f6)"
sed "${line}s/Vaccine fridge at [0-9.]* C/Vaccine fridge at 7.9 C/" "$LEDGER" > "$LEDGER.edited"
echo "after:  $(sed -n "${line}p" "$LEDGER.edited" | cut -d'|' -f6)"

echo
echo "== 4. Check the edited record =="
"$BIN/cg-verify" "$LEDGER.edited" || true

# Rebuilding the whole chain with the public key does not help either: the
# Ed25519 signatures can only be made with guardian-device.key, which never
# leaves the guardian (proved in tests/test_devkey.c).
