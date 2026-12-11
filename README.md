# Clinic Guardian

**One real-time safety brain on QNX for a clinic's life-critical equipment.**

In many clinics the power goes off for hours at a time. When it does, vaccines
spoil in warm fridges, newborns in incubators get cold, and oxygen
concentrators stop. Often nobody notices until it is too late, and nobody can
prove afterwards what really happened.

Clinic Guardian watches the vaccine fridge, the blood fridge, the newborn
incubator, the oxygen concentrator and the clinic's battery, solar and grid
supply. It:

- **decides who gets power** when the grid fails - life support first, then
  the cold chain, then everything else only while the battery can still last
  the night,
- **raises alarms in microseconds** - and warns *before* things go wrong (a
  fridge whose compressor runs but no longer cools is caught hours before the
  vaccines leave 2-8 C),
- **keeps a tamper-proof record** of every alarm, power decision and hourly
  temperature, so a clinic can prove its cold chain held (or show exactly when
  it broke).

This repository is the **core layer** of the project, built for the
QNX Global Hackathon (Robotics & Medical).
Sensors are simulated for now; the brain, the power triage, the alarms and the
ledger are real.

> Status: core layer. Host build and tests pass. The QNX 8.0 build uses the
> SDP's `qcc` and has not yet been compiled or run on QNX - see
> [Testing status](#testing-status).

---

## What it looks like

```
[07:00] SCENARIO  The grid goes down (load-shedding). Clinic switches to battery + solar.
[07:00] ALARM    WARNING  Grid power lost - running on battery (100%) and solar (287 W)  (13 us)
[07:00] POWER    Sterilizer switched off (support tier): inverter would overload
[08:34] ALARM    WARNING  Vaccine fridge door open for 4 min - please close it  (12 us)
[08:36] ALARM    WARNING  Vaccine fridge warming 0.09 C/min, will pass 8 C in about 28 min  (15 us)
[10:21] ESCALATE CRITICAL Oxygen purity 82% (minimum 82%) - switch patients to cylinder oxygen  (13 us)
[11:30] ALARM    CRITICAL Blood fridge temperature probe not responding - check it by hand now  (15 us)
[13:43] ALARM    WARNING  Vaccine fridge compressor running 15 min but still warming - call the fridge technician  (12 us)
[16:16] POWER    Fans/cooling switched off (comfort tier): battery would not last the night
[17:16] ESCALATE CRITICAL Vaccine fridge at 9.0 C, outside safe 2-8 C for 60 min - contents may be damaged  (12 us)
```

The number in brackets is how long it took from the sensor reading to the
alarm being raised.

## Build and run

### On a PC (Linux or macOS) - for development and testing

Needs a C compiler and `make`.

```sh
make            # builds build/host/clinic-guardian and build/host/cg-verify
make test       # unit tests + end-to-end ledger tamper test
./build/host/clinic-guardian              # the demo day, about 45 seconds
./build/host/clinic-guardian --list       # all scenarios
```

### On QNX 8.0 (QEMU x86_64 or Raspberry Pi 5)

1. Install the QNX Software Development Platform 8.0 and load its environment
   so `qcc` is on your PATH:

   ```sh
   source ~/qnx800/qnxsdp-env.sh     # adjust to where you installed the SDP
   ```

2. Build for your target:

   ```sh
   make qnx                        # x86_64, for a QEMU virtual machine
   make qnx QNX_ARCH=aarch64le     # Raspberry Pi 5
   ```

   The binaries land in `build/qnx-x86_64/` or `build/qnx-aarch64le/`.

3. Copy `clinic-guardian` and `cg-verify` to the target (for example with
   `scp` if your image runs an SSH server) and run them from a writable
   directory:

   ```sh
   cd /tmp
   ./clinic-guardian                  # demo day
   ./cg-verify guardian-ledger.log    # check the record
   ```

On QNX the brain thread asks for a real-time FIFO priority, and the
simulator talks to it with QNX native message passing (`MsgSend` /
`MsgReceive` / `MsgReply`). The start-up banner shows which transport and
priority are in use.

### Options

| Option | What it does |
| --- | --- |
| `-s, --scenario NAME` | `demo` (default), `outage`, `normal`, `fridge-failure` |
| `-t, --tick-ms N` | real milliseconds per simulated minute (default 50; 0 = as fast as possible) |
| `-l, --ledger PATH` | ledger file (default `guardian-ledger.log`) |
| `-k, --key-file PATH` | key that seals the ledger (else `$CG_LEDGER_KEY`, else a demo key) |
| `-j, --state-file PATH` | write the live state as JSON every tick (for dashboards) |
| `-q, --quiet` | alarms only |
| `--seed N`, `--no-color`, `--list`, `--help` | |

## The scenarios

| Scenario | What happens |
| --- | --- |
| `demo` | A day at a rural clinic, 06:00-20:00: a 12-hour grid outage, a fridge door left open, oxygen sieve beds failing, a loose blood-fridge probe, and a vaccine fridge that silently stops cooling. |
| `outage` | An 18-hour outage through the night. Shows the power triage shedding loads as the battery drains, and the fridges coasting on their own cold at the battery reserve. |
| `normal` | Six quiet hours on grid power. Nothing should alarm. |
| `fridge-failure` | The vaccine fridge stops cooling and nobody comes: early warning, then a breach, then critical. |

## How it works

```
  simulated clinic                         safety brain (real-time thread)
 +------------------+   MsgSend(frame)    +----------------------------------+
 | fridges, incubator| -----------------> | 1. power triage                  |
 | oxygen, battery,  |                    | 2. safety rules per device       |
 | solar, grid       | <----------------- | 3. alarms -> console + ledger    |
 +------------------+  MsgReply(command)  +----------------------------------+
```

Every simulated minute the clinic sends one sensor frame to the brain and
waits. The brain checks everything, decides which loads get power, raises or
clears alarms, and replies with the power command. Because QNX message
passing is synchronous and the receiving thread inherits the sender's
priority, a sensor frame is never stuck behind less important work.

### Power triage

| Tier | Loads | Rule when the grid is down |
| --- | --- | --- |
| 0 life support | oxygen concentrator, newborn incubator, the guardian itself | always powered |
| 1 cold chain | vaccine fridge, blood fridge | powered; only at the battery reserve (20%) may a cold fridge coast on its own cold, and it is powered again well before its limit |
| 2 clinical | delivery room lights | only if the battery still lasts 12 h |
| 3 support | sterilizer, office computer | only if the inverter can carry it and the battery still lasts 12 h |
| 4 comfort | fans / cooling | same |

The projected runtime takes the solar input into account, so loads come back
during a sunny afternoon and go again as the sun sets. A small margin stops
loads from switching on and off repeatedly.

### Safety rules

| Equipment | Watches for |
| --- | --- |
| Vaccine fridge (2-8 C) | out of range (critical after 60 min, at 12 C or at freezing), predicted breach within 45 min, door open over 3 min, compressor running but still warming, probe failure, lost power |
| Blood fridge (2-6 C) | the same, critical after 30 min |
| Newborn incubator (36-37.5 C) | out of range (critical after 15 min or beyond 35.5 / 38 C), predicted breach, probe failure, lost power |
| Oxygen concentrator | purity below 87% (warning) and 82% (critical, the WHO alarm point), no flow, lost power |
| Power | grid lost, battery below 30% / 15% |

The early warnings fit a straight line through the last 15 minutes of
readings. They only look at the outer part of the safe band, so the fridge's
own thermostat switching on and off does not cause false alarms.

### Tamper-proof ledger

Every alarm, power decision, scenario event and hourly temperature reading is
one line in `guardian-ledger.log`:

```
SEQ|UTC time|sim minute|KIND|SOURCE|MESSAGE|PREVIOUS SEAL|SEAL
```

Each line is sealed with HMAC-SHA256 using a secret key, and each seal covers
the seal of the line before it. So:

- changing any word in any line breaks its seal,
- deleting, inserting or reordering lines breaks the chain,
- without the key nobody can rebuild a fake chain,
- the guardian refuses to keep writing into a ledger that does not verify, so
  the evidence stays as it was found.

Cutting lines off the **end** can only be caught against an anchor: the
guardian prints the newest seal at the end of each run (`Ledger head`), and
`cg-verify --anchor <seal>` checks it. Later layers will send that anchor off
the device by SMS.

```sh
./build/host/cg-verify guardian-ledger.log
sh scripts/tamper-demo.sh          # run, verify, edit one reading, verify again
```

For a real deployment, set your own key with `--key-file` or `CG_LEDGER_KEY`
and keep it off the clinic computer. The demo key is only for trying it out.

### Live state for dashboards

With `--state-file guardian-state.json` the guardian rewrites a small JSON
file every tick: power status, which loads are on, each device's reading, and
the active alarms. The nurse view, district view and animated clinic map will
read from this.

## Project layout

```
src/
  main.c         start-up, threads, console and ledger output, hourly record
  cg_brain.*     the safety brain: rules, early warnings, the server loop
  cg_power.*     power triage
  cg_alarm.*     alarm manager with pluggable outputs (console, ledger, later SMS/voice)
  cg_ledger.*    tamper-proof ledger
  cg_sha256.*    SHA-256 and HMAC-SHA256
  cg_ipc.*       message passing: QNX native, or a pthread stand-in on a PC
  cg_sim.*       simulated clinic and scenarios
  cg_types.*     shared types (devices, loads, frames, commands)
  cg_clock.*     monotonic time
tools/cg_verify.c   ledger checker
tests/              unit tests and the tamper test
scripts/            demo helpers
```

## Testing status

- **Tested here (Linux, GCC 13 and Clang):** builds with no warnings; 51 unit
  checks pass (SHA-256 and HMAC test vectors, ledger edit/delete detection,
  power triage decisions, alarm rules, 1000 message-passing round trips, and
  the full demo day); the end-to-end tamper test passes; the demo runs clean
  under AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer.
- **Not yet tested:** the QNX build. The QNX toolchain was not available where
  this layer was written, so the QNX-only code (`ChannelCreate`,
  `ConnectAttach`, `MsgSend`, `MsgReceive`, `MsgReply` in `src/cg_ipc.c`) has
  not been compiled with `qcc` or run on QNX yet. The rest is plain C99 and
  POSIX. The next step is `make qnx` and a run in QEMU.

## What comes next

The core is built so each of these can be added without changing what is
already there:

- Smart Medicine Store (stock, expiry, authenticity, movement records)
- district network for sharing surplus stock between clinics
- "never crashes" demo: separate processes under a QNX supervisor that restarts a killed process
- QNX resource manager (`/dev/guardian`) and `name_attach` so dashboards and other processes connect over message passing
- live latency proof under CPU load
- failure prediction, outbreak early warning
- donor storage proof built on the ledger's hourly readings
- offline SMS alerts and sync, spoken alerts in local languages
- nurse view, district view and an animated clinic map
- Guardian-in-a-box for mobile clinics

## Licence

MIT - see [LICENSE](LICENSE).
