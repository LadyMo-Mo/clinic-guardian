#!/bin/sh
# The codelab's programs: the supervisor really restarts a killed program
# (it is plain POSIX, so it runs here), and the two QNX programs compile
# cleanly against stand-in QNX headers (a syntax and type check only - they
# run on QNX). SPDX-License-Identifier: MIT
set -e
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
CC=${CC:-cc}
fail() { echo "codelab test: FAIL - $1"; exit 1; }
$CC -std=gnu99 -Wall -Wextra -Werror -o "$T/supervisor" codelab/supervisor.c || fail "supervisor does not build"
"$T/supervisor" -n 3 sh -c 'kill -9 $$' > "$T/out.txt"
[ "$(grep -c 'was killed by signal 9' "$T/out.txt")" = 4 ] || fail "kills not seen"
[ "$(grep -c 'restarted as pid' "$T/out.txt")" = 3 ] || fail "not restarted 3 times"
grep -q "3 restarts done" "$T/out.txt" || fail "did not stop at -n 3"
"$T/supervisor" > /dev/null 2>&1 && fail "no program accepted"
for f in sensor_service client; do
    $CC -std=gnu99 -Wall -Wextra -Werror -fsyntax-only -Itests/qnx_stubs -Icodelab codelab/$f.c \
        || fail "$f.c does not compile against the stand-in headers"
done
echo "codelab test: OK (supervisor restarted a killed program 3 times; sensor_service.c and client.c compile)"
