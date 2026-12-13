# QNX checklist

What has to happen on a machine with the QNX SDP 8.0 before the demo, and
what to look at each time. The code was written and tested on Linux, where
the QNX toolchain was not available.

## What has been seen on QNX so far

Mo's run, 13 Dec 2026: QNX 8.0 in QEMU with no KVM (software emulation, no
hardware acceleration), on Windows 10 WSL. Her findings, as she reported them:

- `uname` = QNX 8.0.0 x86_64.
- `--scenario full-night` ran OK.
- Alarm service killed (SIGKILL) and back in 310.1 ms, 0 alarms lost.
- Ledger INTACT (127 entries).
- Latency: `SCHED_FIFO` worst 2.98 s against normal 94.4 s, about 32 times
  better. The absolute numbers are dominated by the emulation.

Saved as `results/latency-qnx.json` (with `dashboard/data/latency-qnx.js`)
and `results/qnx-run.json` (with `dashboard/data/qnx-run.js`). The dashboard
shows QNX beside Linux, labelled "Emulated, no hardware acceleration".

Still to do on QNX: 3b (the 50-round kill test), 3c (Night Audit),
`cg-district`, section 4 (status server and live dashboard), and ideally a
run on real hardware or QEMU with KVM, where the clock times mean something.

For setting up the SDP and the QEMU target on Windows, see
[WINDOWS_SETUP.md](WINDOWS_SETUP.md).

## 1. Build

- [ ] `source ~/qnx800/qnxsdp-env.sh`, then `make qnx`.
- [ ] Nine programs appear in `build/qnx-x86_64/`: `clinic-guardian`,
      `cg-verify`, `cg-latency`, `cg-alarmd`, `cg-district`, `cg-restart`,
      `cg-audit`, `cg-scan`, `cg-hw`.
- [ ] No warnings. If there are, note them; the host build has none.
- [ ] If linking fails with "cannot find -lsocket", remove `-lsocket` from the
      `LDLIBS` line in the QNX part of the `Makefile` and run `make qnx` again.
      If it fails with undefined `socket`, `bind`, `accept` etc., keep it.
- [ ] Raspberry Pi 5 later: `make qnx QNX_ARCH=aarch64le`.

Things the QNX compiler sees that the host build does not:

- `src/cg_ipc.c` - native message passing (`ChannelCreate`, `ConnectAttach`,
  `MsgSend`, `MsgReceive`, `MsgReply`). Never compiled with `qcc` yet.
- `src/cg_http.c` - POSIX sockets and `select`; `MSG_NOSIGNAL` falls back to 0
  if missing (SIGPIPE is ignored anyway).
- `src/cg_sup.c` - `posix_spawn`, pipes, `waitpid`, `kill`.
- `tools/cg_latency.c` - `clock_nanosleep(TIMER_ABSTIME)`,
  `pthread_attr_setschedpolicy(SCHED_FIFO)`, `mlockall`.

## 2. Run on the QEMU target

Copy the five programs plus the `dashboard` and `results` folders to the
target, into one folder.

- [ ] `./clinic-guardian` - banner says the IPC is QNX native message passing
      and the brain runs as a real-time FIFO thread (priority 20).
- [ ] First run makes the device key: the banner says "made now, on first
      run" with a key fingerprint, and `ls -l guardian-device.key` shows
      `-rw-------` (mode 0600). The key comes from `/dev/urandom` (QNX has
      it; the guardian refuses to make a key without it).
- [ ] `./cg-verify guardian-ledger.log` - "INTACT AND SIGNED", checked with
      `guardian-device.pub` alone. A second run says "using existing key"
      with the same fingerprint.
- [ ] An old `guardian-ledger.log` from before fix 1 was sealed with the demo
      key: check it with `./cg-verify guardian-ledger.log --demo-key`, or
      delete it and start a new one.
- [ ] `./clinic-guardian --scenario full-night --tick-ms 0 -q` - the story in
      order: grid lost, triage cuts loads, 19:00 four Amoxicillin packs
      received as genuine (`STOCK` lines), 19:10 the trader's pack set aside
      with a critical "Suspect pack" alarm, low oxytocin, vaccine fridge
      freezing, 00:00 the old ORS batch expires, surge isolated, alarm service killed at 01:00 and back
      ("Alarm service is back (new process ...)"), blood fridge alarms after
      it. The summary should say 1 restart and 0 alarms waiting.
- [ ] `alarm-feed.log` shows two different process numbers either side of
      01:00.
- [ ] Note the restart time it prints (Linux: about 1 ms).
- [ ] `grep STOCK_ guardian-ledger.log` shows the stock movements, and
      `./cg-verify guardian-ledger.log` still says the ledger is intact.
- [ ] `./cg-scan --today 2026-12-15 --regulator MCAZ "]d2010290000100059817251130<GS>10AMX2511<GS>21X"`
      (with `dashboard/data/medicine-list.txt` copied over) - reads the scan
      and says `STOP RECALLED`, MCAZ "not reachable". Pure C, same as the PC.
- [ ] `echo 4.5 > /tmp/probe; ./cg-hw read file:/tmp/probe` says `4.500 C`, and
      `./cg-hw relay sim oxygen off` says `REFUSED ... life support`. Then
      `./clinic-guardian -s demo -t 0 --sensor vaccine_fridge=file:/tmp/probe --relay sim`
      shows `[hardware]` lines and, after 15 minutes, the stuck-thermometer
      alarm (a real probe's reading moves; a file that never changes does not).
- [ ] `./cg-district` - prints the same table as on the PC (alone 210 / network 0
      not given, 237 / 0 expired for seed 11). It is pure C with no QNX calls, so
      the numbers must match the host build exactly; if they don't, note it.

## 3. Latency on QNX (the "why QNX" numbers)

- [x] `./cg-latency --label "QNX 8.0 on QEMU" --js latency-qnx.js` - done
      13 Dec 2026 (label "QNX 8.0 on QEMU (no KVM)"): `SCHED_FIFO` granted,
      worst 2.98 s vs 94.4 s, about 32x. Emulated, so only the gap counts.
- [ ] It prints two runs. The real-time run must say it was granted
      (`SCHED_FIFO`). Priority 50 is inside the range an ordinary user may use
      on QNX 8.0 (up to 63). If memory locking is refused as a normal user,
      the tool says so and still runs; run as root to lock memory.
- [ ] Keep the output. Copy `results/latency.json` and `latency-qnx.js` back
      to the PC:
  - [ ] `latency-qnx.js` goes to `dashboard/data/latency-qnx.js` - the latency
        panel then shows QNX beside Linux.
  - [ ] Save the JSON as `results/latency-qnx.json` (do not overwrite the
        Linux `results/latency.json`).
- [ ] The numbers are QEMU numbers: they say so in the label. Do not compare
      them as if they were from real hardware, and never edit them by hand.
- [ ] Optional: run it a second time with `-n 20000` for a steadier worst case.

## 3b. Alarm-service kill test on QNX (the "Never crashes" numbers)

- [ ] `./cg-restart --rounds 50 --alarmd ./cg-alarmd --feed restart-feed.log --label "QNX 8.0 on QEMU" --json restart-qnx.json --js restart-qnx.js`
      (on the PC the same run is `make restart`; with a QNX shell that has
      make, `make restart LABEL="QNX 8.0 on QEMU"`).
- [ ] It must say 0 alarms lost and 0 written twice. Note the average and
      worst restart time.
- [ ] Copy `restart-qnx.js` to `dashboard/data/restart-qnx.js` - the Never
      crashes screen then shows QNX first, labelled. Save the JSON as
      `results/restart-qnx.json` (do not overwrite the Linux
      `results/restart.json`). Never edit the numbers by hand.

## 3c. Night Audit on QNX

- [ ] Copy `cg-audit`, `cg-alarmd` and `cg-latency` into one folder on QNX
      (the audit finds the other two next to itself).
- [ ] `./cg-audit --label "QNX 8.0 on QEMU" --ledger audit-ledger.log --json audit-qnx.json --js audit-qnx.js`
      (with make on the QNX shell: `make audit LABEL="QNX 8.0 on QEMU"`, then
      rename the outputs as below).
- [ ] It prints 12 tests. Note any FAIL and its numbers; do not rerun just to
      get a pass.
- [ ] Copy `audit-qnx.js` to `dashboard/data/audit-qnx.js` - the home card
      and Proof > Night Audit then show the QNX run first. Save the JSON as
      `results/audit-qnx.json` (do not overwrite the Linux
      `results/audit.json`). Never edit the numbers by hand.
- [ ] Optional: `./cg-audit --at 06:00 ...` leaves it running every night.

## 4. Status server and dashboard

- [ ] `./clinic-guardian --scenario full-night --http 8080 --tick-ms 200`
- [ ] From the PC, open the dashboard (see WINDOWS_SETUP.md step 9). The badge
      at the top should say LIVE, not REPLAY.
- [ ] Clinic (Guardian Eye): arcs change colour through the night and the
      headline always matches them; acknowledging an alarm works and shows
      in the events list.
- [ ] Power: in the 3D clinic the lines to the sterilizer, office computer
      and fans go dark at the power cut; the grid line turns red during the
      surge.
- [ ] Medicine: after 19:10 the trader's pack shows a red "Do not dispense"
      card; after midnight the ORS batch ORS2612 is gone.
- [ ] District: the satellite map of Chiweshe shows the five fictional
      clinics (needs internet for the imagery; offline it falls back to the
      plain drawing, which is fine).
- [ ] Proof: the cold chain record says "chain verified", and the QR code
      opens verify.html on a phone.
- [ ] Ctrl-C stops it; `pidin | grep cg-alarmd` shows no service left behind.

## 5. Before filming

- [ ] Pick the run speed: `--tick-ms 200` gives a 2.4-minute night.
- [ ] Dashboard links for set views: `?view=home`, `?view=power`,
      `?view=district`, `?view=medicine`, `?view=proof&proof=chain` or
      `&proof=crash`; `&speed=10` in replay mode; `?view=district&day=12`
      opens the district month on the outbreak day.
- [ ] Everything on screen says SIMULATED, and the header reads
      "Clinic Guardian - a Zeesoo system".
- [x] Update the README's testing status with what was actually seen on QNX
      (done for the 13 Dec run; do it again after each new QNX run).
