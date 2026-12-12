# QNX checklist

What has to happen on a machine with the QNX SDP 8.0 before the demo, and
what to look at each time. Nothing below has been run on QNX yet: the code was
written and tested on Linux, where the QNX toolchain was not available.

For setting up the SDP and the QEMU target on Windows, see
[WINDOWS_SETUP.md](WINDOWS_SETUP.md).

## 1. Build

- [ ] `source ~/qnx800/qnxsdp-env.sh`, then `make qnx`.
- [ ] Four programs appear in `build/qnx-x86_64/`: `clinic-guardian`,
      `cg-verify`, `cg-latency`, `cg-alarmd`.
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

Copy the four programs plus the `dashboard` and `results` folders to the
target, into one folder.

- [ ] `./clinic-guardian` - banner says the IPC is QNX native message passing
      and the brain runs as a real-time FIFO thread (priority 20).
- [ ] `./cg-verify guardian-ledger.log` - "OK".
- [ ] `./clinic-guardian --scenario full-night --tick-ms 0 -q` - the story in
      order: grid lost, triage cuts loads, low oxytocin, vaccine fridge
      freezing, surge isolated, alarm service killed at 01:00 and back
      ("Alarm service is back (new process ...)"), blood fridge alarms after
      it. The summary should say 1 restart and 0 alarms waiting.
- [ ] `alarm-feed.log` shows two different process numbers either side of
      01:00.
- [ ] Note the restart time it prints (Linux: about 1 ms).

## 3. Latency on QNX (the "why QNX" numbers)

- [ ] `./cg-latency --label "QNX 8.0 on QEMU" --js latency-qnx.js`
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

## 4. Status server and dashboard

- [ ] `./clinic-guardian --scenario full-night --http 8080 --tick-ms 200`
- [ ] From the PC, open the dashboard (see WINDOWS_SETUP.md step 9). The badge
      at the top should say LIVE, not REPLAY.
- [ ] Nurse view: cards change colour through the night; acknowledging an
      alarm works and shows in the events list.
- [ ] Map: lines to the sterilizer, office computer and fans go dark at the
      power cut; the grid line turns red during the surge.
- [ ] Ctrl-C stops it; `pidin | grep cg-alarmd` shows no service left behind.

## 5. Before filming

- [ ] Pick the run speed: `--tick-ms 200` gives a 2.4-minute night.
- [ ] Dashboard links for set views: `?view=map`, `?view=nurse`,
      `?view=district`, `?view=latency`; `&speed=10` in replay mode.
- [ ] Everything on screen says SIMULATED.
- [ ] Update the README's testing status with what was actually seen on QNX.
