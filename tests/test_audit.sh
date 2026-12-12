#!/bin/sh
# Night Audit end to end: run every self-test, check none failed, no alarm was
# lost, the results are sealed and the seal catches an edit.
# The latency limit is set very high here: this checks that the latency test
# runs and reports, not how fast this machine is (make audit uses the real limit).
# Usage: sh tests/test_audit.sh BUILD_DIR
set -eu
BIN="${1:-build/host}"
BIN="$(cd "$BIN" && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"

if ! "$BIN/cg-audit" --quick --limit-us 1000000 --work "$WORK/scratch" \
      --ledger audit.log --json audit.json --js audit.js --label "test" > out.txt 2>&1; then
    echo "FAIL: cg-audit reported a failed self-test"; cat out.txt; exit 1
fi
grep -q '"schema": *"clinic-guardian.audit.v1"' audit.json || { echo "FAIL: no schema in audit.json"; exit 1; }
grep -q '"failed": *0' audit.json || { echo "FAIL: audit.json shows failures"; exit 1; }
grep -q '"alarms_lost": *0' audit.json || { echo "FAIL: alarms were lost"; exit 1; }
n=$(grep -c '"status": *"pass"\|"status": *"not run"' audit.json)
[ "$n" -ge 12 ] || { echo "FAIL: only $n tests reported"; exit 1; }
grep -q '^window.CG_AUDIT = ' audit.js || { echo "FAIL: audit.js is not for the dashboard"; exit 1; }

"$BIN/cg-verify" audit.log > ok.txt || { echo "FAIL: audit results not sealed"; cat ok.txt; exit 1; }
grep -q AUDIT_DONE audit.log || { echo "FAIL: no AUDIT_DONE line"; exit 1; }
sed '3s/PASS/FAIL/' audit.log > edited.log
if "$BIN/cg-verify" edited.log > /dev/null 2>&1; then
    echo "FAIL: an edited audit result passed the seal"; exit 1
fi
echo "night audit test: OK ($n self-tests, 0 alarms lost, results sealed)"
