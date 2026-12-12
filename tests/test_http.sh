#!/bin/sh
# End-to-end test of the status server: start the guardian with --http on a
# free port, read /api/status, /api/health and /api/latency, acknowledge an
# alarm, check that unsafe paths are refused, then stop it with Ctrl-C (SIGINT)
# and check that the alarm service went away too.
# Usage: sh tests/test_http.sh BUILD_DIR
# Needs curl; skips (passes) without it.
set -eu
BIN="${1:-build/host}"
BIN="$(cd "$BIN" && pwd)"
ROOT="$(pwd)"
if ! command -v curl >/dev/null 2>&1; then
    echo "status server test skipped: curl not installed"; exit 0
fi
WORK="$(mktemp -d)"
PID=""
cleanup() {
    [ -n "$PID" ] && kill "$PID" 2>/dev/null || true
    rm -rf "$WORK"
}
trap cleanup EXIT
fail() { echo "FAIL: $*"; [ -f "$WORK/run.txt" ] && tail -20 "$WORK/run.txt"; exit 1; }

# fridge-failure raises a vaccine fridge alarm early; 30 ms per simulated minute.
"$BIN/clinic-guardian" --scenario fridge-failure --tick-ms 30 --no-color --quiet \
    --http 0 --bind 127.0.0.1 --www "$ROOT/dashboard" --latency "$ROOT/results/latency.json" \
    --alarmd "$BIN/cg-alarmd" --alarm-feed "$WORK/feed.log" \
    -l "$WORK/ledger.log" > "$WORK/run.txt" 2>&1 &
PID=$!

PORT=""
i=0
while [ $i -lt 50 ]; do
    PORT=$(sed -n 's|.*http://<this machine>:\([0-9]*\)/.*|\1|p' "$WORK/run.txt" | head -1)
    [ -n "$PORT" ] && break
    sleep 0.1; i=$((i + 1))
done
[ -n "$PORT" ] || fail "server did not report its port"
URL="http://127.0.0.1:$PORT"

curl -fsS "$URL/api/health" > "$WORK/health.json" || fail "/api/health"
grep -q '"ok"' "$WORK/health.json" || fail "/api/health body"

# wait for an active alarm (the fridge warms up within a few seconds)
i=0; KEY=""
while [ $i -lt 100 ]; do
    curl -fsS "$URL/api/status" > "$WORK/status.json" || fail "/api/status"
    KEY=$(sed -n 's|.*"alarms":\[{[^}]*"source":"\([a-z_]*\)","code":"\([A-Z_]*\)".*|\1 \2|p' "$WORK/status.json")
    [ -n "$KEY" ] && break
    sleep 0.1; i=$((i + 1))
done
grep -q '"schema":"clinic-guardian.status.v1"' "$WORK/status.json" || fail "status schema"
grep -q '"simulated":true' "$WORK/status.json" || fail "status not marked simulated"
if command -v python3 >/dev/null 2>&1; then
    python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert len(d["lifelines"])==4' \
        "$WORK/status.json" || fail "status is not valid JSON with four lifelines"
fi
[ -n "$KEY" ] || fail "no alarm became active"
SRC=${KEY% *}; CODE=${KEY#* }

code=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$URL/api/ack?source=$SRC&code=$CODE")
[ "$code" = 200 ] || fail "ack of $SRC/$CODE returned $code"
code=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$URL/api/ack?source=nothing&code=NONE")
[ "$code" = 404 ] || fail "ack of an unknown alarm returned $code"
i=0
while [ $i -lt 30 ]; do
    curl -fsS "$URL/api/status" > "$WORK/status.json"
    grep -q '"kind":"ack"' "$WORK/status.json" && break
    sleep 0.1; i=$((i + 1))
done
grep -q '"kind":"ack"' "$WORK/status.json" || fail "acknowledgement not shown in events"

curl -fsS "$URL/api/latency" | grep -q 'clinic-guardian.latency.v1' || fail "/api/latency"
code=$(curl -s -o /dev/null -w '%{http_code}' "$URL/index.html")
[ "$code" = 200 ] || fail "dashboard index.html returned $code"
code=$(curl -s -o /dev/null -w '%{http_code}' --path-as-is "$URL/../etc/passwd")
[ "$code" = 404 ] || fail "path outside the dashboard returned $code"
code=$(curl -s -o /dev/null -w '%{http_code}' "$URL/api/nothing")
[ "$code" = 404 ] || fail "unknown api returned $code"
code=$(curl -s -o /dev/null -w '%{http_code}' -X OPTIONS "$URL/api/status")
[ "$code" = 204 ] || fail "OPTIONS returned $code"

# Ctrl-C: clean stop, alarm service gone
kill -INT "$PID"
i=0
while kill -0 "$PID" 2>/dev/null && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
kill -0 "$PID" 2>/dev/null && fail "guardian did not stop on SIGINT"
wait "$PID" 2>/dev/null || true
PID=""
grep -q "delivered by process" "$WORK/feed.log" || fail "alarm service delivered nothing"
if command -v pgrep >/dev/null 2>&1 && pgrep -f "$WORK/feed.log" >/dev/null 2>&1; then
    fail "alarm service still running after the guardian stopped"
fi
echo "status server test: OK (port $PORT, acknowledged $SRC/$CODE)"
