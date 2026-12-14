# Clinic Guardian - a Zeesoo system

**One real-time safety brain on QNX for a clinic's life-critical equipment.**

## Why this exists

At night a rural clinic has one nurse and machines that keep people alive.
When the power fails or a fridge quietly freezes, nobody notices until
vaccines are ruined or a baby is at risk. Clinic Guardian is the colleague
that never sleeps: it watches every machine, decides in milliseconds what gets
power, warns the nurse in her language, and keeps proof nobody can fake.

Who it is for: the nurse on duty, the district health officer, donors and the
ministry, and the patient who never sees it but lives because of it.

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

It also runs the clinic's **medicine store**: every batch with its expiry
date, every pack checked against the supplier's signed delivery note, and -
with several clinics on one network - transfers between clinics before
anyone runs out, and an early warning when a clinic's use of a medicine
spikes.

Built for the QNX Global Hackathon (Robotics & Medical). Sensors, stock,
suppliers and the district are simulated; the brain, the power triage, the
alarms, the ledger, the alarm service restart, the pack checks and the
latency measurements are real code doing real work.

> Status: layers 1, 2 and 3, and layer 4 (Night Audit, the opening, About, Zee the guide, failure prediction, approvals and SMS, and the Medicine Bridge), plus a ledger signed by each device's own Ed25519 key and real GS1 DataMatrix pack checks. Host build and all tests pass on Linux. On 13 Dec 2026
> Mo ran it on QNX 8.0 in QEMU (software emulation, no KVM): the full night ran,
> the alarm service came back from SIGKILL with no alarm lost, and the ledger
> checked intact - see [Testing status](#testing-status) and
> [docs/QNX_CHECKLIST.md](docs/QNX_CHECKLIST.md).

**Layer 2 adds:**

- a **live latency proof** (`cg-latency`): alarm response time measured with
  `CLOCK_MONOTONIC` while low-priority tasks flood every CPU, at normal
  priority and at real-time priority (`SCHED_FIFO`) - [results](#latency-proof),
- a **tiny status server** in C (POSIX sockets) that serves live JSON and the
  dashboard,
- the **alarm service as a separate process** that the guardian restarts
  within about a millisecond if it is killed, without losing an alarm,
- a **dashboard** (plain HTML/CSS/JS, phone first) with five screens - the
  Guardian Eye, the clinic in 3D during a power cut, the district map, the
  medicine store and the proof page (sealed cold chain record with a working
  QR code, and the alarm-service kill test with the speed race) - and a
  **replay mode** that works with no backend, so it doubles as a public demo
  page: https://clinic-guardian.vercel.app,
- the **full night** scenario that drives all of it start to finish.

**Layer 3 adds:**

- a **Smart Medicine Store** (`cg_meds`): batches with expiry dates,
  earliest-expiry-first dispensing, batches taken out of use at midnight on
  their expiry date, and every stock movement (received, dispensed, expired,
  set aside, handed over) written to the tamper-proof ledger,
- **pack authenticity checks** (`cg_auth`): the GS1 code on each pack (product
  number check digit, expiry, batch, serial) and its serial number against the
  supplier's **signed delivery note** (HMAC-SHA256). A pack that is on no
  note, doesn't match its note, or was already scanned (a copied code) is set
  aside and raises a critical alarm - it never reaches the shelf,
- a **district network** (`cg_district`, `cg-district`): five clinics share
  stock and daily use; each night a planner suggests transfers before a clinic
  runs out, moves stock that would expire unused to a clinic that will use it,
  and warns the district when a clinic's use of a medicine jumps (an early
  sign of an outbreak) - compared over one simulated month against the same
  clinics working alone,
- a **Medicines view** on the dashboard for both.

**Layer 4 adds (in progress):**

- a **Night Audit** (`cg-audit`): every night at 06:00, and on demand, the
  guardian attacks itself with 12 self-tests - it kills the alarm service five
  different ways, freezes and unplugs a thermometer, sends a voltage surge,
  edits, deletes and cuts off records in a scratch copy of the ledger, and
  floods the CPU while timing alarms. It seals the results into the
  tamper-proof record and the dashboard shows them on the home screen and
  under Proof > Night Audit - [details](#night-audit),
- a **stuck thermometer rule**: a probe that shows exactly the same reading
  for 15 minutes is reported as "thermometer not working - check by hand".
- **the opening**: the first 20 seconds of a visit - Guardian's eyes open,
  the clinic at night, "22:41 - Grid power lost", the rooms go dark while
  oxygen, the incubator and both fridges stay lit, and "Guardian is
  protecting 4 life-critical machines". Every time, room and machine comes
  from the recorded full night. It plays once per visit, with a Skip button,
- an **About screen** (the "i" in the header) with why Clinic Guardian exists
  and who it is for, the same words as `CLAUDE.md`,
- **Zee, the guide** (the Zeesoo assistant): a tour of the whole night and
  "Ask Zee", which answers only from what Guardian measures, in English,
  Shona or isiNdebele - [details](#zee-the-guide),
- a **fridge forecast** (layer 4): an estimate of how long each fridge has
  before it leaves its safe range, with a range and a confidence, labelled
  Estimate everywhere and checked against every recorded night -
  [details](#fridge-forecast),
- **Guardian Operations** (the Inbox screen): the guardian suggests the next
  step that needs someone outside the clinic (call the fridge technician,
  order more oxytocin, report a suspect pack) and a person approves or
  dismisses each one; every alarm also goes to the nurse on duty as an SMS in
  her language, with a simulated phone signal and a waiting queue. All
  SIMULATED: no real SMS leaves the page - [details](#guardian-operations),
- the **Medicine Bridge** (a tab on the Medicine screen): when a medicine runs
  short the guardian posts an anonymous need (the medicine and the amount,
  never the patient), a simulated donor funds it, the nurse dispenses and
  scans the pack, and the four steps are sealed; the proof card's QR code
  opens a page that re-checks every seal. SIMULATED: no real money, donors or
  medicine, and no prices - [details](#medicine-bridge).

Everything on the dashboard is labelled SIMULATED. The demo is set in a
**simulated rural health network in Chiweshe, Mazowe District, Zimbabwe**,
with five clearly fictional clinics (Hornbill Health Post, Fish Eagle Clinic,
Kingfisher Maternity Unit, Weaverbird Clinic and Sunbird Health Centre). Their
sites are made up too, and no real clinic or hospital is named or shown.

---

## How this was built

Clinic Guardian was **designed and directed by Moesha Nyoni**. The code was
**written with Claude**, an AI model made by Anthropic, working from her
briefs: she set the goal (the nurse's night), the rules every change follows
(no invented numbers, simulated data said out loud, status that agrees
everywhere, phone first), the order of the work and what counts as done. She
reviewed what came back, ran it on QNX herself, and decided what shipped.
The Shona and isiNdebele screen text are drafts written by Claude and are
marked unchecked until a speaker checks them.

What is real, what is simulated and what is emulated:

| | What | Where to see it |
| --- | --- | --- |
| **Real** | The C code that does the work: the safety brain and its rules, power triage, alarms, the alarm service and its restart, the tamper-proof ledger and its Ed25519 device key, the GS1 DataMatrix reader and the pack verifier, the medicine store logic, the district planner, the status server | `src/`, `tools/`, `make test` |
| **Real** | Measurements on a Linux cloud machine: alarm latency under load, the 50-round kill test | `results/latency.json`, `results/restart.json` |
| **Real** | Cryptography checked against published test vectors (SHA-256, HMAC, SHA-512, Ed25519 RFC 8032) | `tests/test_core.c`, `tests/test_devkey.c` |
| **Emulated** | Mo's QNX 8.0 run in QEMU with no hardware acceleration: the full night, the kill and restart, the ledger check, latency. The ratios mean something; the absolute times are set by the emulator and are not clinic-grade | `results/qnx-run.json`, `results/latency-qnx.json`, [Testing status](#testing-status) |
| **Simulated** | The machines and sensors (fridges, incubator, oxygen, battery, solar, grid), the five clinics in Chiweshe, Mazowe District, their stock, suppliers, delivery notes, products, batches, recalls and registration numbers, the district month, donors, and the SMS messages (none are sent) | marked SIMULATED on every screen and in every data file |
| **Not yet** | Real sensors and relays wired to a board (the driver interfaces are ready, see [docs/HARDWARE.md](docs/HARDWARE.md)), a real SMS gateway, a regulator API (the slot is there, not connected), and any medical device certification (see [docs/SAFETY.md](docs/SAFETY.md)) | |

There are no patients and no patient data anywhere in the project.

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
make            # builds clinic-guardian, cg-verify, cg-latency, cg-alarmd into build/host
make test       # unit tests, ledger tamper test, status server test, dashboard tests
./build/host/clinic-guardian              # the demo day, about 45 seconds
./build/host/clinic-guardian --list       # all scenarios
```

`make test` uses `curl` for the status server test and `node` for the
dashboard tests; each is skipped with a note if it is not installed.

#### The full night with the live dashboard

```sh
./build/host/clinic-guardian --scenario full-night --http 8080
```

Then open http://localhost:8080 in a browser (or `http://<computer's IP>:8080`
on a phone on the same network). The dashboard finds the live server by
itself. The night takes about 36 seconds at the default speed; add
`--tick-ms 200` for a slower run (about 2.5 minutes) for filming. The server
keeps running after the scenario ends until you press Ctrl-C.

#### The dashboard with no backend (replay mode)

Open `dashboard/index.html` straight from the folder (double-click it), or
put the `dashboard` folder on any static web host. With no server behind it,
it plays recorded runs of five fictional clinics. `make replays` records them
again after a change to the simulator.

#### The district month (Layer 3)

```sh
make district        # runs cg-district, writes results/district.json and dashboard/data/district.js
./build/host/cg-district --seed 3 --outbreak-day -1    # another month, no outbreak
```

#### The latency proof

```sh
./build/host/cg-latency --label "Linux laptop" --js dashboard/data/latency.js
```

It writes `results/latency.json` and prints min / average / worst-case times
with a text histogram. Real-time priority needs root (or `CAP_SYS_NICE`) on
Linux; without it the tool still runs and says the real-time run was not
granted.

### On QNX 8.0 (QEMU x86_64 or Raspberry Pi 5)

What we used:

| | |
| --- | --- |
| QNX | QNX Software Development Platform (SDP) 8.0, with the 8.0.6 patch, installed with the QNX Software Center into `~/qnx800` |
| Target | x86_64 virtual machine in QEMU, image made with `mkqnximage` (QNX 8.0.0 x86_64) |
| Toolchain | `qcc -Vgcc_ntox86_64` (`make qnx` does this; `-Vgcc_ntoaarch64le` for a Raspberry Pi 5) |
| Host | Windows 10, WSL2 Ubuntu - no KVM, so QEMU runs in software emulation |

1. Install the SDP 8.0 and load its tools in every new terminal, so `qcc`
   and `mkqnximage` are on your PATH:

   ```sh
   source ~/qnx800/qnxsdp-env.sh
   ```

2. Make the QNX virtual machine in an empty folder:

   ```sh
   mkdir -p ~/qnxvm && cd ~/qnxvm
   mkqnximage --type=qemu --arch=x86_64 --build --run
   ```

   With KVM this builds the image and boots it. **Without KVM** (Windows 10
   WSL, our case) the build works and the start fails, so start QEMU
   yourself from `~/qnxvm`, in software emulation, as one line:

   ```sh
   qemu-system-x86_64 -smp 2 -cpu max -m 1G -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 -netdev user,id=net0,hostfwd=tcp::2222-:22,hostfwd=tcp::8080-:8080 -device virtio-net-pci,netdev=net0 -kernel output/ifs.bin -nographic -serial mon:stdio -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0
   ```

   Boot takes 1-3 minutes, until `Startup complete`. SSH is then on
   `localhost` port 2222 and the dashboard port on 8080. Quit with Ctrl+A,
   then X.

3. In a second terminal, build for the target:

   ```sh
   source ~/qnx800/qnxsdp-env.sh
   make qnx                        # x86_64, for the QEMU machine
   make qnx QNX_ARCH=aarch64le     # Raspberry Pi 5
   ```

   The programs land in `build/qnx-x86_64/` or `build/qnx-aarch64le/`.

4. Copy them over (password `qnxuser`). This is the no-KVM path with port
   2222; with KVM use `qnxuser@<address from mkqnximage --getip>` and no port:

   ```sh
   ssh -p 2222 qnxuser@localhost mkdir -p cg/results
   scp -P 2222 build/qnx-x86_64/* qnxuser@localhost:cg/
   scp -P 2222 -r dashboard qnxuser@localhost:cg/
   scp -P 2222 results/latency.json qnxuser@localhost:cg/results/
   ```

5. Run on QNX:

   ```sh
   ssh -p 2222 qnxuser@localhost
   cd cg
   uname -a                                            # QNX ... 8.0.0 ... x86_64
   ./clinic-guardian                                   # demo day
   ./cg-verify guardian-ledger.log                     # check the record with guardian-device.pub
   ./clinic-guardian --scenario full-night --tick-ms 0 -q   # includes the alarm service kill at 01:00
   ./cg-latency --label "QNX 8.0 on QEMU (no KVM)" --js latency-qnx.js
   ./clinic-guardian --scenario full-night --http 8080 --tick-ms 200   # dashboard at http://localhost:8080
   ```

6. Bring the latency results back (from Ubuntu, in the repo folder):

   ```sh
   scp -P 2222 qnxuser@localhost:cg/latency-qnx.js dashboard/data/latency-qnx.js
   scp -P 2222 qnxuser@localhost:cg/results/latency.json results/latency-qnx.json
   ```

Mo ran steps 1-6 on 13 Dec 2026, except the live dashboard line (not yet
tried on QNX); what she saw is in
[QNX evidence](#qnx-evidence). Every step for Windows, from installing
WSL2: [docs/WINDOWS_SETUP.md](docs/WINDOWS_SETUP.md). New to QNX? The
[codelab](codelab/README.md) builds a small self-healing service in 30
minutes.

On QNX the brain thread asks for a real-time FIFO priority, and the
simulator talks to it with QNX native message passing (`MsgSend` /
`MsgReceive` / `MsgReply`). The start-up banner shows which transport and
priority are in use.

### Options

| Option | What it does |
| --- | --- |
| `-s, --scenario NAME` | `demo` (default), `outage`, `normal`, `fridge-failure`, `full-night` |
| `-t, --tick-ms N` | real milliseconds per simulated minute (default 50; 0 = as fast as possible) |
| `-l, --ledger PATH` | ledger file (default `guardian-ledger.log`) |
| `--device-key PATH` | this guardian's own Ed25519 private key (default `guardian-device.key`; made on first run, mode 0600, never leaves the device; the public half goes in `guardian-device.pub`) |
| `--demo-key` | seal with the published demo key instead - only for the public replay, labelled as such |
| `--medicine-list FILE` | also check every scanned pack against this local list (products, recalled batches) |
| `--regulator NAME` | ask the regulator API slot first (not connected yet: the check says so) |
| `--sensor DEV=SPEC` | read `vaccine_fridge`, `blood_fridge` or `incubator` from a real probe: `file:PATH` (a QNX resource manager), `w1:PATH` (DS18B20), `milli:PATH` (hwmon), `mcp9808:/dev/i2c-1` - see [docs/HARDWARE.md](docs/HARDWARE.md) |
| `--relay SPEC` | switch the loads triage sheds on a real relay: `modbus:HOST[:PORT[:UNIT]]` or `sim`; life support is never switched |
| `-k, --key-file PATH` | seal with a shared HMAC key from a file (or set `$CG_LEDGER_KEY`) instead of the device key |
| `-j, --state-file PATH` | write the live status JSON every tick |
| `--http PORT` | serve live JSON and the dashboard on this port (`--bind ADDR`, default 0.0.0.0) |
| `--www DIR` | dashboard folder to serve (default `dashboard`) |
| `--latency PATH` | latency results served at `/api/latency` (default `results/latency.json`) |
| `--clinic-id ID`, `--clinic-name NAME` | how this clinic is named in the JSON |
| `--alarmd PATH` | the alarm service program (default: `cg-alarmd` next to `clinic-guardian`) |
| `--alarm-feed PATH` | where the alarm service writes the alarms it delivers (default `alarm-feed.log`) |
| `--no-alarm-service` | run without the separate alarm service |
| `--record PATH`, `--record-every N` | record the run for the dashboard's replay mode |
| `--exit-when-done` | with `--http`: stop when the scenario ends |
| `-q, --quiet` | alarms only |
| `--seed N`, `--no-color`, `--list`, `--help` | |

## QNX evidence

Where the QNX parts are in the code, and what happened when Mo ran it on
QNX 8.0. All QNX runs below are **QEMU software emulation, no KVM** (Windows
10 WSL, 13 Dec 2026): correct behaviour, slow clocks.

### Where QNX is used

| What | Files and functions | Run on QNX? |
| --- | --- | --- |
| **Message passing** - the sensor side sends each frame to the safety brain and waits for its reply | `src/cg_ipc.c`, QNX branch (`#if defined(__QNX__)`): `cg_chan_create` (`ChannelCreate`), `cg_conn_open` (`ConnectAttach`), `cg_send` (`MsgSend`), `cg_receive` (`MsgReceive`, pulses skipped), `cg_reply` (`MsgReply`). Used by `brain_main` and the main loop in `src/main.c`, and by `tools/cg_latency.c` | Yes: the start-up banner and `results/latency-qnx.json` say `"ipc": "QNX native message passing"` |
| **Real-time priority** | `src/main.c`: `start_brain_thread` asks for `SCHED_FIFO` priority 20 for the brain thread (falls back if refused). `tools/cg_latency.c`: `SCHED_FIFO` 50 for the alarm path, normal priority for the comparison run | Yes: `SCHED_FIFO` granted (`"rt_granted": true`) |
| **Supervisor restart** - the alarm service is its own process; if it dies it is started again and every unconfirmed alarm is sent again | `src/cg_sup.c`: `cg_sup_start`, `sup_main` (`spawn_service` = `fork`/`exec`, then `waitpid`), `cg_sup_send`, `flush_pending`, `cg_sup_kill`. The service: `tools/cg_alarmd.c`. The kill at 01:00 in the full night: `CG_ACT_KILL_ALARM_SERVICE` in `src/main.c`. 50-round test: `tools/cg_restart.c` | Yes, the full-night kill. The 50-round `cg-restart` not yet |
| **Audit** - tamper-proof record and self-tests | `src/cg_ledger.c`: `cg_ledger_append`, `cg_ledger_verify_pub` (hash chain sealed with the device's Ed25519 key); `tools/cg_verify.c` (`cg-verify`). Night Audit, 12 self-tests: `tools/cg_audit.c` (`run_service_tests`, `run_ledger_tests`, `run_latency_test`) | `cg-verify` yes. Night Audit not yet |
| **Resource manager** | Not built yet. The probe driver reads any text file, which is how a QNX resource manager is read (`cg_sensor_open` / `cg_sensor_read` in `src/cg_hw.c`, `--sensor DEV=file:PATH`). A `/dev/guardian` resource manager is in [What comes next](#what-comes-next). The [codelab](codelab/README.md) uses `name_attach`, a step towards it | - |

### What Mo saw on QNX 8.0 (QEMU software emulation, no KVM)

| Check | Result | Kept in |
| --- | --- | --- |
| `uname -a` | QNX 8.0.0 x86_64 | `results/qnx-run.json` |
| Full night (`--scenario full-night`) | ran OK | `results/qnx-run.json` |
| Alarm service killed with SIGKILL at 01:00 | back in 310.1 ms, 0 alarms lost | `results/qnx-run.json` |
| `cg-verify guardian-ledger.log` | INTACT, 127 entries | `results/qnx-run.json` |
| `cg-latency`, worst case, 3000 alarms per run, 2 noise tasks | `SCHED_FIFO` 2.98 s, normal priority 94.4 s - about 32 times better | `results/latency-qnx.json` |

The latency times are slow because every instruction is emulated in
software; they are not clinic-grade figures. What they show is the gap
between real-time and normal priority on QNX itself. The same results are
on the dashboard's Proof screen, in the "Seen on QNX 8.0" card. Still to
run on QNX: real hardware or QEMU with KVM, `cg-restart`, `cg-audit`,
`cg-district` and the live dashboard - see
[docs/QNX_CHECKLIST.md](docs/QNX_CHECKLIST.md).

## The scenarios

| Scenario | What happens |
| --- | --- |
| `demo` | A day at a rural clinic, 06:00-20:00: a 12-hour grid outage, a fridge door left open, oxygen sieve beds failing, a loose blood-fridge probe, and a vaccine fridge that silently stops cooling. |
| `outage` | An 18-hour outage through the night. Shows the power triage shedding loads as the battery drains, and the fridges coasting on their own cold at the battery reserve. |
| `normal` | Six quiet hours on grid power. Nothing should alarm. |
| `fridge-failure` | The vaccine fridge stops cooling and nobody comes: early warning, then a breach, then critical. |
| `full-night` | One night, 18:00-06:00, made for the video: at 19:00 the district courier delivers four packs of Amoxicillin on a signed note and each scans genuine; at 19:10 a trader's pack is scanned, is on no delivery note and is set aside with a critical alarm; oxytocin runs low; the vaccine fridge's thermostat sticks and it freezes (Penta and HepB flagged until the shake test); at 22:41 load-shedding takes the grid and triage cuts what the battery does not need to carry (the sterilizer and fans in the recorded run); at midnight a batch of ORS reaches its expiry date and leaves usable stock; the grid comes back with a 293 V surge and the guardian isolates the clinic; at 01:00 the alarm service is killed and restarted, and the blood fridge alarms that follow still get through. |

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
| Vaccine fridge (2-8 C) | out of range (critical after 60 min, at 12 C or at freezing), predicted breach within 45 min, door open over 3 min, compressor running but still warming, probe failure, a stuck probe (exactly the same reading for 15 min), lost power |
| Blood fridge (2-6 C) | the same, critical after 30 min |
| Newborn incubator (36-37.5 C) | out of range (critical after 15 min or beyond 35.5 / 38 C), predicted breach, probe failure, a stuck probe, lost power |
| Oxygen concentrator | purity below 87% (warning) and 82% (critical, the WHO alarm point), no flow, lost power |
| Power | grid lost, battery below 30% / 15% |

The early warnings fit a straight line through the last 15 minutes of
readings. They only look at the outer part of the safe band, so the fridge's
own thermostat switching on and off does not cause false alarms.

The guardian is **advisory - it never controls therapy**: it never sets an
oxygen flow, an incubator temperature or a dose, and it only switches power
to loads that are not life support. The hazard analysis and the path to
certification (IEC 62304, ISO 14971) are in [docs/SAFETY.md](docs/SAFETY.md).

### Real probes and relays

The brain does not care where a reading comes from. Two driver interfaces
(`src/cg_hw.*`) sit between it and the equipment: a **sensor driver** (the
simulation, a text file such as a QNX resource manager's
`/dev/guardian/temp0`, a DS18B20 1-wire probe, a hwmon file or an MCP9808 on
I2C) and a **relay driver** (the simulation, or a Modbus TCP smart relay).
`--sensor vaccine_fridge=w1:PATH` and `--relay modbus:HOST` switch them on.

Why it is safe to add: a probe that cannot be read, fails its checksum or
gives an impossible value is a probe failure, never a temperature, so the
brain's own alarm fires. The relay layer refuses to switch life support,
loads sit on normally-closed contacts so a dead guardian leaves them
powered, and every hardware change is a `HARDWARE` line in the signed
ledger. `cg-hw` tests a probe or a relay on the bench first. Wiring and a
parts list with rough costs are in [docs/HARDWARE.md](docs/HARDWARE.md).

QNX files: `src/cg_hw.c` (plain C and POSIX sockets, so it builds with
`make qnx`; on QNX a probe is read through a resource manager file, the QNX
way to give a driver its own process), `src/main.c` (`hw_read_sensors`,
`hw_apply_relays`), `tools/cg_hw.c`. Tests: `tests/test_hw.c`,
`tests/test_hw_run.sh`.

### Tamper-proof ledger

Every alarm, power decision, scenario event and hourly temperature reading is
one line in `guardian-ledger.log`:

```
SEQ|UTC time|sim minute|KIND|SOURCE|MESSAGE|PREVIOUS SEAL|SEAL
```

Each line is sealed with HMAC-SHA256, and each seal covers the seal of the
line before it. On top of that chain, **each guardian signs its ledger with
its own Ed25519 key**:

- On first run the guardian makes its own key pair from `/dev/urandom`. The
  private key goes in `guardian-device.key` (mode 0600). It never leaves the
  device and is wiped from memory when the guardian stops. The public key goes
  in `guardian-device.pub`, which can be copied anywhere.
- Every 32 entries, at every sync and on close, the guardian adds a
  `SIGN|ed25519|entries=N key=<fingerprint> sig=<signature>` line. The
  signature covers the seal of entry N, so it covers every line before it.
- `cg-verify` checks the ledger with **the public key alone**. Anyone can
  check it, and nobody without the private key can make a ledger that passes.

So:

- changing any word in any line breaks its seal,
- deleting, inserting or reordering lines breaks the chain,
- rebuilding the whole chain is caught by the first Ed25519 signature after
  the edit, because only the device can sign,
- another guardian's public key does not verify it,
- the guardian refuses to keep writing into a ledger that does not verify, so
  the evidence stays as it was found.

The Ed25519 code is in `src/cg_ed25519.c` (SHA-512 included, no outside
library). Its tests use the published RFC 8032 test vectors, and on this PC
it matched OpenSSL on 303 sign and verify cases. Measured here (-O2): signing
takes about 1.3 ms and checking about 2.4 ms.

Cutting lines off the **end** can only be caught against an anchor: the
guardian prints the newest seal at the end of each run (`Ledger head`), and
`cg-verify --anchor <seal>` checks it. Later layers will send that anchor off
the device by SMS.

```sh
./build/host/cg-verify guardian-ledger.log
sh scripts/tamper-demo.sh          # run, verify, edit one reading, verify again
```

**The published demo key.** The public replays on the website (the Cold
Chain Proof, the Night Audit, the Medicine Bridge check page) are sealed with
a demo HMAC key that is published in the code, so anyone can re-check them in
the browser. That proves the method, not who made the record. A real guardian
signs with its own Ed25519 key, as above. To make a demo-key ledger on
purpose: `clinic-guardian --demo-key`, then `cg-verify --demo-key`; the
checker labels the result "published demo key". `--key-file` and
`CG_LEDGER_KEY` still work for a shared HMAC key.

### Alarm service that survives being killed

Alarms leave the guardian through a separate process, `cg-alarmd`. In a real
clinic it would sound the siren and send the alarm to the nurse's phone; here
it writes each alarm to `alarm-feed.log` (SIMULATED delivery). The guardian
starts it, numbers every alarm, and keeps each one until the service
confirms it. If the service dies, the guardian starts a new one at once and
re-sends anything not yet confirmed. The full night kills it with `SIGKILL`
at 01:00; on the Linux test machine the new process was ready in about 1 ms,
and no alarm was lost. Every death and restart goes into the ledger.

`make restart` measures it properly (`tools/cg_restart.c`): 50 rounds, each
sending 5 alarms, killing the service with `SIGKILL` part-way, and timing
from the kill to the new process saying it is ready. **Measured on Linux**
(Linux 6.18 cloud virtual machine, x86_64, 4 CPUs): 250 alarms sent, 250
delivered, 0 lost, 0 written twice, 100 re-sent after a restart; restart
average 1.05 ms, worst 1.66 ms. Results: `results/restart.json`, shown on the
dashboard's Never crashes screen. On QNX: `make restart LABEL="QNX 8.0 on QEMU"`
(see the checklist).

### Status server

With `--http PORT` one small thread (POSIX sockets, `select`) serves:

| Address | What |
| --- | --- |
| `GET /api/status` | live JSON: power, loads, sensors, active alarms, the four lifelines, medicines, alarm service, ledger, uptime (schema `clinic-guardian.status.v1`, `"simulated": true`) |
| `GET /api/health` | `{"ok":true}` |
| `GET /api/latency` | the latency results file |
| `POST /api/ack?source=S&code=C` | a nurse acknowledges an active alarm (written to the ledger) |
| `GET /...` | the dashboard's files |

It serves one request at a time, refuses paths outside the dashboard folder,
and answers CORS requests so a dashboard hosted elsewhere can read it. There
is no login: run it only on a trusted clinic network. `--state-file` still
writes the same JSON to a file.

### Smart Medicine Store

`src/cg_meds.*`, `src/cg_auth.*`. The store keeps each medicine batch by
batch (lot number, quantity, expiry date) and answers the nurse's questions:

- **Can I still use it?** Freeze-sensitive vaccines (Penta, HepB) in a fridge
  that reached freezing are flagged until the shake test; heat-sensitive items
  in a fridge that got too warm are flagged until checked.
- **Is it in date?** Medicine goes out earliest expiry first. At midnight a
  batch past its expiry date leaves usable stock and raises a warning until
  it is taken off the shelf.
- **Is it real?** Every pack received is scanned. Its GS1 code is
  `(01)` product number `(17)` expiry `(10)` batch `(21)` serial. The product
  number's last digit is a GS1 check digit. The serial must be on a delivery
  note the supplier sealed with HMAC-SHA256; a note changed after sealing is
  refused. A pack that fails - unreadable, bad check digit, unknown product,
  expired, on no note, batch or expiry differing from its note, or a serial
  already scanned once (a copied code) - is set aside and never counted as
  stock. WHO estimates about 1 in 10 medical products in low- and
  middle-income countries is substandard or falsified (2017).
- **Where did it go?** Every movement is a `STOCK_*` entry in the tamper-proof
  ledger (`STOCK_RECEIVE`, `STOCK_DISPENSE`, `STOCK_EXPIRED`,
  `STOCK_SET_ASIDE`, `STOCK_HANDED_OVER`, `STOCK_REMOVED`, `STOCK_NOTE_OK`,
  `STOCK_NOTE_REJECTED`), so `cg-verify` proves the stock record wasn't edited.

#### Real GS1 DataMatrix, and a pluggable verifier

`src/cg_gs1.*`, `src/cg_verifier.*`, `tools/cg_scan.c`,
`dashboard/js/gs1.js`, `dashboard/data/medicine-list.txt`.

- **The scan is read the way a scanner sends it.** A pharma pack's 2D code
  holds a GS1 element string, not the bracketed text printed under it:
  `]d2` `01`GTIN `17`expiry `10`batch `<GS>` `21`serial, where `<GS>` is the
  byte 0x1D (FNC1) that ends a variable-length field. The reader follows the
  GS1 General Specifications: fixed-length AIs (01, 17, 11, 15) need no
  separator, expiry day `00` means the last day of the month, only the GS1
  character set is allowed, an AI seen twice or an AI it does not know is
  refused (never guessed), and it names the missing field. It also takes
  the bracketed form and `<GS>` typed by hand. The store's own scans now use
  this raw form.
- **Then the pack is checked by a verifier chain.** A verifier is one small
  interface (`check`, `dispensed`), asked in order; the first one that can
  answer decides.
  - The **local list** works offline today: the products the clinic may
    stock, recalled batches with the reason, and optionally the serials
    issued. It catches a recalled batch, an unknown product, a bad check
    digit, a past expiry and a serial already dispensed (a copied code).
  - The **regulator slot** is where the national regulator's API goes later
    (in Zimbabwe, MCAZ, the Medicines Control Authority of Zimbabwe). No
    regulator API is called today: the slot answers "not connected", the
    check says so, and it never reports a pack as OK on its own.
- `clinic-guardian --medicine-list dashboard/data/medicine-list.txt
  [--regulator MCAZ]` checks every received pack against the list after the
  delivery-note check; a recalled batch is set aside (`RECALLED`), and the
  ledger line says which verifier answered. Without the option the store
  behaves as before.
- `cg-scan [--list FILE] [--today YYYY-MM-DD] [--regulator NAME] [SCAN ...]`
  checks scans from the command line or from a USB scanner typing into the
  terminal.
- The dashboard's **Pack check** tab (Medicine screen) runs the same reader
  and checks in the browser, with sample scans: a genuine pack, the same
  code again, a recalled batch, a made-up product number, a product not on
  the list and an impossible date. A test runs the same scans through the C
  reader (`cg-scan`) and the browser one and checks they agree.

All products, batches, recalls, registration numbers, serial numbers and
suppliers are SIMULATED (product numbers use the GS1 restricted-circulation
range so they can't clash with a real product; registration numbers read
`SIM-REG-...`). The shared-key seal stands in for what a real roll-out would
do with public-key signatures, so a clinic could check a note but never
forge one.

### District network

`src/cg_district.*`, `tools/cg_district.c`. Five fictional clinics in
Chiweshe, Mazowe District, each with a made-up site on the map and made-up
road distances between them. Put five guardians on one network
and the district can do what no single clinic can:

- **Move medicine before anyone runs out.** Each night the planner forecasts
  each clinic's use (an exponentially weighted average of recent days, never
  below the clinic's normal level), works out its days of stock left until its
  next delivery, and suggests a transfer from the nearest clinic that can
  spare it - one that keeps enough to reach its own next delivery plus five
  days.
- **Stop stock expiring on a shelf.** Stock that a clinic can't use before
  its expiry date is moved, a week before that date, to a nearby clinic that
  will use it in time.
- **See an outbreak early.** A clinic's use of a medicine at twice its
  normal level (and well outside normal day-to-day variation) two days running
  raises an early warning - ORS for diarrhoea, Amoxicillin for pneumonia - and
  the district sends emergency stock.

The forecast is a simple, explainable rule, not machine learning; it is the
place a learned model would plug in. `cg-district` runs one SIMULATED month
(14 Dec 2026 - 12 Jan 2027, seed 11) twice with the same patients: with the
network, and with each clinic alone (a clinic that runs out phones the
district and waits four days). The month includes a diarrhoea outbreak at
Kingfisher, a flooded road that delays Hornbill's delivery by 11 days, a big
Amoxicillin batch at Fish Eagle that expires before Fish Eagle can use it, and
clinics starting the month low on oxytocin.

**Simulated result** (`make district`, `results/district.json`):

| One month, five clinics | alone | network |
| --- | --- | --- |
| doses, tablets and sachets not given | 210 | 0 |
| clinic-medicine days out of stock | 22 | 0 |
| units expired on a shelf | 237 | 0 |
| outbreak spotted | nobody outside the clinic sees it (Kingfisher ran out on 1 Jan) | day 13 (26 Dec) |
| emergency deliveries | 6 | 5 |
| transfers between clinics | 0 | 16 (283 km) |

These numbers come from a made-up month and only show the mechanism; the
network did better than alone on every one of the eight other seeds tried.

### Dashboard

`dashboard/` - plain HTML, CSS and JavaScript, no build step, phone first.
Two small libraries are kept in `dashboard/vendor/` so nothing loads from a
CDN: MapLibre GL JS 4.7.1 (BSD licence) for the map and qrcode-generator
1.4.4 (MIT) for the QR code. Every header says "Clinic Guardian - a Zeesoo
system", with a shield logo whose left eye is emerald (safe) and right eye
amber (risk); every page ends "Powered by Zeesoo - Land. People. Health."
The screens follow the seven pictures in `design/` (see design/README.md),
but every number on them comes from the simulation or from a measurement,
never from the pictures.

1. **Clinic - the Guardian Eye:** four arcs (power, oxygen, medicine, cold
   chain) around one headline. The headline, the arcs, the tiles and the
   alerts all read from the same lifeline levels, so the page never says
   "All lifelines safe" while something is amber. One tap to acknowledge.
2. **Power - the clinic at night:** Mo's render of the clinic
   (`design/08-clinic-base-render.png`) is the base art; everything on it is
   drawn in code from the simulation (`js/scene.js`). When the grid goes,
   each room whose cuttable loads triage has switched off darkens smoothly
   (the waiting area and the rooms holding only protected machines darken
   too, as their lights are not on the protected list), the oxygen,
   incubator and both fridges keep a soft glow and a shield, and teal lines
   run from the battery to them. The line from the solar panels flows only
   when the simulation says solar is giving power (0 W at night). Each
   machine has a live label (temperature, oxygen %, protected / on / cut /
   resting). The banner gives the simulated time the grid was lost. On a
   phone the scene opens zoomed in and can be pinched, zoomed with + and -
   and dragged; on a desktop it fits the card. Beside it the priority list
   and "X hours protected", from the simulated battery.
3. **District:** five fictional clinics on a free satellite image of
   Chiweshe, ranked by risk, the day's transfers as arrows, the unusual rise
   that warns of an outbreak, network vs alone, and tonight's state of each
   recorded clinic. A day-by-day player runs the simulated month.
4. **Medicine:** a card per medicine with stock, reorder level and a badge
   for the days to its earliest expiry (red 30 days or less, amber 90 or
   less) - badge and sentence come from the same number. Each stock bar is
   drawn against the clinic's full stock level (simulated, `full_at`), so
   4 doses of oxytocin show as 4 of 30, not a full bar. A pack that fails its
   check gets a red "Batch not recognised - do not dispense" card (the full
   night has one: a trader's pack at 19:10). When a fridge is too warm, its
   medicines show "AT RISK - fridge too warm since HH:MM", the time the
   guardian's alarm started, and the Medicine lifeline on Home turns red
   with it ("Medicines at risk - vaccine fridge too warm"). Cold storage and
   the night's pack checks beside it.
5. **Proof - Never crashes:** the kill test (`results/restart.json`): the
   service killed and restarted, clock times to the millisecond, 0 alarms
   lost. Then the speed race: real-time vs normal priority, worst case from
   `results/latency.json`, slowed down so it can be seen, labelled with where
   it was measured. QNX results (`data/restart-qnx.js`,
   `data/latency-qnx.js`) show first when they exist. With both latency
   runs present, QNX and Linux sit side by side, each with its worst-case
   gap (normal / real-time) as the headline. A run made in an emulator
   carries an "Emulated, no hardware acceleration" label, and its clock times
   are marked as emulator times, not clinic-grade figures. Below, a "Seen on
   QNX 8.0" card lists what Mo saw on QNX (`results/qnx-run.json`).
6. **Proof - Cold Chain Proof:** a 30-day record of the simulated vaccine
   fridge at Hornbill Health Post (simulated): 720 hourly readings and every
   fridge event, sealed line by line by the real guardian code (`make
   proof`, `tools/coldchain_proof.py`, `data/proof.js`). The record is the
   30 days before the day it is made (12 Nov - 11 Dec 2026, sealed 12 Dec), so
   it always ends before its sealing date. The page re-checks all 815 seals
   in the browser (`js/seal.js`), charts each day's range and marks the one
   freeze risk it caught (49 minutes below 2 C, simulated 28 Nov 2026). No
   signatures - it is sealed by the guardian, not signed by a person. The QR
   code opens `verify.html?r=<record>`, which re-checks the record on the
   phone that scanned it. HMAC uses a secret key; for this demo the key is
   published, so anyone can re-check it. That proves the method, not who made
   the record. A real guardian signs its ledger with its own Ed25519 key, made
   on the device, and anyone checks it with the public key alone (see
   Tamper-proof ledger).
7. **Wide screens** get the overview layout from the seventh picture:
   sidebar, a stat row, the eye, the clinic in real time, alerts, battery
   trend, levels and an insight line. No patient data and no patient counts
   anywhere.

**Satellite map:** EOxCloudless 2025 by EOX IT Services GmbH (contains
modified Copernicus Sentinel data 2025, CC BY-NC-SA 4.0), credited on the
map. No Mapbox and no API key. The licence allows non-commercial use, which
covers this hackathon demo; a paid product would need a commercial imagery
licence. The tiles need internet; without it, or on a browser without WebGL,
the district falls back to a still picture or a plain drawing. The five
invented clinic sites sit within 14 km of Nzvimbo, the growth point in the
middle of Chiweshe communal land (about 17.08° S, 31.05° E). Each clinic card
shows its coordinates, and the map shows the latitude and longitude of its
centre, of a tapped point or of a tapped clinic.

**English / Shona / isiNdebele.** The EN / SN / ND switch in the header turns the dashboard
into Shona or isiNdebele. All the Shona is in one file, `dashboard/i18n/sn.json`, with the
English next to each line. It is a **draft** until a Shona speaker checks it:
fix a line, set `checked` to `true`, push, and the site picks it up. Text with
no Shona line stays in English. Names (Clinic Guardian, Zeesoo, SIMULATED,
clinic and medicine names) stay in English on purpose. isiNdebele is drafted
the same way in `dashboard/i18n/nd.json`, and the switch reads EN / SN / ND
while that file has `"show": true`. The switch changes the language in place,
without reloading, so a replay keeps playing. The check page
(`verify.html`) and the measurement notes are English only for now.

**Replay mode** plays recorded runs with play / pause, speed and a timeline,
with no backend. URL options: `?mode=replay`, `&view=home|power|district|
medicine|proof`, `&proof=chain|crash`, `&clinic=hornbill`, `&speed=10`,
`&t=200`, `&paused=1`, `&day=12&run=alone`, `&lang=sn|nd`, `&intro=0|1`
(skip or replay the opening), `&about=1`, `&zee=1|tour`.

## Latency proof

`cg-latency` builds the real alarm path - a sensor thread, the safety brain,
the alarm manager - and measures, with `CLOCK_MONOTONIC`, the time from the
moment a sensor reading is due to the moment the alarm is raised. Every
second reading carries a critical oxygen alarm. Meanwhile one low-priority
"noise" task per CPU spins flat out. It runs the path twice: at normal
priority, then at real-time priority (`SCHED_FIFO` 50; on QNX 8.0 priorities
up to 63 need no special privilege).

**Measured on Linux** (Linux 6.18 cloud virtual machine, x86_64, 4 CPUs,
5000 alarms per run, 4 noise tasks, development build with the pthread
stand-in for QNX message passing):

| | min | average | 99% | worst |
| --- | --- | --- | --- | --- |
| normal priority | 37.9 us | 131.4 us | 2976.1 us | 6994.5 us |
| real-time (SCHED_FIFO) | 27.0 us | 28.0 us | 31.1 us | 55.5 us |

Under full CPU load the worst case was about 126 times better at real-time
priority. These are Linux numbers from a virtual machine. The full
results, with histograms, are in `results/latency.json`.

**Measured on QNX 8.0** (Mo's run, 13 Dec 2026: QNX 8.0 in QEMU with no KVM,
so every instruction is emulated in software, on Windows 10 WSL; 3000 alarms
per run, 2 noise tasks, QNX native message passing, 1 ms clock resolution):

| | min | average | 99% | worst |
| --- | --- | --- | --- | --- |
| normal priority | 99.9 ms | 48.4 s | 93.6 s | 94.4 s |
| real-time (SCHED_FIFO) | 0.9 ms | 1.44 s | 2.94 s | 2.98 s |

The real-time run was granted `SCHED_FIFO` and its worst case was about 32
times better than normal priority. The absolute times come from the
emulator, which runs far slower than real hardware: they are not clinic-grade
figures and should not be read as what a clinic device would do. What the run
shows is the gap between the two priorities on QNX itself. Full results:
`results/latency-qnx.json`. QNX file: `tools/cg_latency.c`.

## Night Audit

`cg-audit` is a self-test the guardian runs on itself every night (default
06:00, `--at HH:MM`) and on demand (`make audit`). It needs no person. Each
test attacks one part with the real code and measures what happens:

| Group | Tests | What passes |
| --- | --- | --- |
| The alarm service is attacked | killed (SIGKILL), crashed (SIGSEGV), aborted (SIGABRT), stopped (SIGTERM), killed twice in a row | a new process is ready and every alarm sent before, during and after the kill is delivered - none lost |
| Thermometers fail | stuck at one value, unplugged | the brain raises "thermometer not working - check by hand" (stuck: after 15 simulated minutes) |
| The grid attacks | a 290 V surge, 1000 tries | the brain cuts the grid off on the surge reading every time; decision time measured |
| Someone tampers with the record | edit a line, delete a line, cut off the end | the verifier catches each one (the cut-off end against the saved anchor) on a scratch copy |
| The CPU is flooded | `cg-latency` with every CPU flooded | real-time worst case under the limit (default 1000 us, one sensor reading period) |

It writes `results/audit.json` and `dashboard/data/audit.js`, and seals every
result into the ledger (`AUDIT_START`, one `AUDIT_TEST` line per test,
`AUDIT_DONE`), so the dashboard re-checks the seal in the browser. Exit code 3
means a test failed.

Honest limits:

- Only the alarm service runs as a separate process. The safety brain and the
  status server are threads inside the guardian, so "kill each service" means
  the alarm service is attacked five different ways. Making the brain its own
  QNX process is a later step.
- The surge test times the brain's decision. There is no physical relay, so
  the relay's switching time is not included.
- On the Linux cloud machine used for development, the real-time worst case
  moves between about 0.7 ms and 3 ms from run to run, so the latency test
  sometimes fails the 1 ms limit there. The committed result is the last run,
  unedited. Linux on a shared virtual machine is not a real-time system; the
  QNX run (`make audit LABEL="QNX 8.0 on QEMU"`, saved as
  `dashboard/data/audit-qnx.js`) is the one that counts, and the dashboard
  shows it first once it exists.

QNX files for the Night Audit: `tools/cg_audit.c` (the audit), `src/cg_sup.c`
(`cg_sup_signal`, the kill and restart), `src/cg_brain.c` (the stuck
thermometer rule), `tools/cg_alarmd.c` and `tools/cg_latency.c` (run by the
audit). All plain C99 and POSIX, built by `make qnx` with `qcc`.

## Zee, the guide

Zee is the Zeesoo assistant inside Clinic Guardian: the round "Ask Zee"
button at the bottom right of the dashboard. It has two modes.

**Take the tour.** Zee walks through the recorded full night in seven steps -
the power cut (22:41), triage, the freeze alarm (20:56, the vaccine fridge at
1.9 °C, warned 9 minutes earlier from the trend), the alarm service killed at
01:00 and back in 1.1 ms, the Night Audit, the first district transfer, and
the cold chain proof. Each step moves the replay to that moment, opens the
right screen and lights up the part it is talking about. Back, Next and End
tour. Every time and number in the tour is read from the replay and the
measured results; none is typed in.

**Ask Zee.** Questions like "Why is the vaccine fridge red?" get the reading
now, the safe range, the status, since when, and what to do - Guardian's own
alert text. It also answers about oxygen, the incubator, the blood fridge,
power and the battery, what Guardian is protecting, what needs the nurse
right now, tonight's events, medicine stock, the Night Audit, the alarm
service and the sealed record. It understands a few questions in Shona and
isiNdebele too.

What Zee will not do:

- **No medical advice.** Questions about doses, symptoms, diagnoses,
  treatment or medicines to give get "I can't give medical advice or a
  diagnosis. Please ask a clinician." "Can I still use the vaccines?" gets
  Guardian's own alerts and then "Whether to use a medicine is a clinical
  decision. Please ask a clinician."
- **Nothing outside the system.** Anything else gets "I only answer from what
  Guardian measures right now ... For anything else, please ask a clinician."
- **No AI service, no keys.** Zee is rules-based and runs entirely in the
  browser from the same state the screens show. It sends nothing anywhere.

Languages: Zee's lines are in `sn.json` and `nd.json` like the rest of the
dashboard (drafts until checked), so the EN / SN / ND switch changes Zee too.
Zee speaks with the browser's own voice when the device has one for that
language, and only then: it never reads Shona or isiNdebele with an English
voice. Most phones have no Shona or isiNdebele voice, and then Zee says so
("No Shona voice on this device, so Zee shows text only.") and shows text.
A Voice on / off button turns speech off.

URL options: `?zee=1` opens Zee, `?zee=tour` starts the tour.

Zee runs in the browser (`dashboard/js/zee.js`). On QNX it reads the same
status the guardian serves: `src/cg_status.c` (status JSON, lifelines and
alert text) and `src/cg_http.c` (the `/api/status` server), so in live mode
Zee answers from the running guardian, and in replay mode from the recorded
night.

## Fridge forecast

The alarm tells the nurse a fridge *is* out of range. The forecast tells her,
hours earlier, how long it has *if nothing changes* - so a technician can be
called, or the vaccines moved to the other fridge, before anything is
damaged.

How it works, in plain words (`dashboard/js/predict.js`):

- A fridge whose compressor is **resting** always warms a little. Its own
  thermostat will start cooling again, so that is normal: no estimate.
- A fridge whose compressor is **running and still warming** is not keeping
  up (a gas leak, an open door, a dirty coil). A fridge with **no power**
  warms until the power comes back. A fridge whose compressor **runs and
  runs** while falling towards 2 °C is heading for freezing (a stuck
  thermostat).
- For those cases it fits a straight line to the latest stretch of readings
  (up to two hours) and works out when the line crosses the safe limit. The
  range comes from the fit's own uncertainty, never narrower than -15% / +25%
  of the best guess, because a straight line is a simple model.
- Confidence is high when the readings sit close to the line (R² 0.9 or more,
  8 or more readings over 40 minutes or more), medium or low otherwise.
- It says nothing more than a day ahead, and nothing once the fridge is
  already out of range (the guardian's alarm speaks then).

What the screen shows: Home has a Fridge forecast card (time to the limit,
the range as a bar, the cause, the warming rate, how many readings it used,
the confidence). Medicine > Cold storage shows the estimate under the fridge.
Zee answers "How long has the vaccine fridge got?" in English, Shona and
isiNdebele. Every one of them says **Estimate** and "if nothing changes", and
an estimate **never changes a level**: the eye, the tiles and the alerts still
come only from the guardian's alarms.

How good is it? The dashboard checks it against all five recorded nights on
load and shows the result, measured, not typed in: on the simulated nights
62 of 65 estimates landed inside their range where the fridge really left it,
18 more were overtaken by events (the power came back, the door was closed),
and the earliest warning came 2 h 30 min before the Sunbird vaccine fridge
left its range (2 h 25 min at Kingfisher).
The normal night (Weaverbird) gives no estimate at all.

QNX files: none new. The forecast reads the fridge readings and compressor
state that the guardian already serves - `src/cg_brain.c` (readings, the
short 15-minute TREND alarm), `src/cg_status.c` (status JSON) and
`src/cg_http.c` (`/api/status`) - so in live mode it runs on the guardian's
own readings, and in replay mode on the recorded nights.

Tests: `tests/test_layer4.js` (the line fit, each fridge state,
noisy readings, the five recorded nights and the backtest) and the dashboard
checks for the card, the Medicine line and Zee.

## Guardian Operations

The guardian sees problems first, but some fixes need a person outside the
clinic: the fridge technician, the district medical stores, the district
pharmacist. The Inbox screen (`dashboard/js/ops.js`) does two things, both
**SIMULATED - no real SMS leaves the page**.

**1. Approvals: Guardian suggests; a person approves.** From the alarms (and
the fridge forecast) the guardian writes the message it would send, shows it
in full, and waits. The nurse taps Approve and send or Dismiss. Nothing goes
out without that tap. What it suggests:

| Problem | Suggestion | To (a role, fictional, no numbers) |
| --- | --- | --- |
| fridge running but not cooling (alarm or forecast), broken thermometer | Call the fridge technician | Fridge technician |
| vaccine fridge critically too warm or too cold, vaccines may have frozen | Tell the immunisation officer | District immunisation officer |
| a medicine at or below its reorder level | Order more (back up to its full level) | District medical stores |
| a pack failed the authenticity check, expired stock | Report it / arrange the return | District pharmacist |
| mains power off, battery low | Tell the district health officer | District health officer |
| oxygen purity falling | Call the oxygen technician | Oxygen technician |

Each suggestion has a stable name (where it came from + what), so one
problem gives one suggestion, and a decision sticks while the problem lasts.
The most urgent come first. On the five recorded nights the guardian makes
16 suggestions (none on the normal night).

**2. SMS to the nurse on duty, in her language.** Every alarm, and every
alarm that gets worse, becomes a short text: the clinic, the time, ACT NOW /
CHECK / STILL NOT FIXED, and the alarm's own words, in English, Shona or
isiNdebele (the Shona and isiNdebele lines are drafts until a speaker checks
them). Texts are kept in the plain GSM character set (8 °C is written 8C),
so they fit 160 characters a message; the screen shows how many SMS each one
takes. 32 texts on the five recorded nights, each one SMS.
Switch the **phone signal** off and new texts wait in a queue; switch it on
and they go, each marked how many minutes late it was. Approved messages go
through the same queue.

QNX files: none new yet. The suggestions and texts are built from what the
guardian already serves - the alarms and events from `src/cg_alarm.c` and
`src/cg_brain.c`, the medicine store from `src/cg_meds.c`, all through
`src/cg_status.c` and `/api/status` (`src/cg_http.c`). On a real device the
SMS would be one more output of the alarm manager (`cg_alarm.*` already has
pluggable outputs) behind a GSM modem; that is not built.

Tests: `tests/test_layer4.js` (SMS size rules, the three languages, the
queue, every suggestion on every recorded night, approve and dismiss) and
the dashboard checks for the Inbox screen.

## Medicine Bridge

When a clinic runs short of a medicine, someone has to pay for more and
everyone wants to know it reached the shelf. The Medicine Bridge
(`dashboard/js/bridge.js`, the Bridge tab on the Medicine screen) shows that
journey in four sealed steps. **SIMULATED - no real money, donors or
medicine.**

1. **Need posted.** For every medicine at or below its reorder level the
   guardian posts an anonymous need: the medicine, how many packs, the clinic
   and the date. Never a patient name or any patient detail. On a night with
   no shortage (Weaverbird) a practice need can be posted, clearly marked.
2. **Funded** by "a donor (simulated)". The record keeps only that it was
   funded: no prices, no amounts of money, no subscription or payment terms.
3. **Dispensed.** One pack is taken from the earliest in-date lot and its GS1
   code is scanned: GTIN, expiry, lot and serial, e.g.
   `(01)…(17)YYMMDD(10)lot(21)serial`. The step stops if no in-date pack of
   that product is there.
4. **Sealed.** Each step is a line sealed with HMAC-SHA256 over the line and
   the seal before it, the same method as the cold chain record.

A record only ever holds these fields: id, clinic, date, medicine, GTIN,
packs, units, donor, lot, expiry, serial and the four step times. The proof
card's QR code carries them and the last seal (a link of about 500
characters). `dashboard/bridge.html` rebuilds the four lines on the phone,
re-checks every seal and shows green only if the last one matches. Change
any field, add a field (say, a patient name), or open an unsealed record, and
it shows red. The demo key is published so anyone can re-check it, which also
means anyone could re-seal a changed copy: it proves the method, not who
made the record.

QNX files: none new. The needs come from the medicine store in
`src/cg_meds.c` (stock, reorder level, lots and expiry) served through
`src/cg_status.c` and `/api/status`; the GS1 codes follow `src/cg_auth.c`;
the seal is the HMAC-SHA256 from `src/cg_sha256.c` that seals the ledger
(`src/cg_ledger.c`).

Tests: `tests/test_layer4.js` (needs on every recorded night, the four
steps, the chain, a changed field / step time / extra field / unsealed
record / wrong seal all refused, the link length, no patient fields or
prices) and the dashboard checks (the Bridge tab end to end, the proof card
and QR link, and `bridge.html` passing a good record and failing a changed
one).

## Project layout

```
src/
  main.c         start-up, threads, console and ledger output, hourly record
  cg_brain.*     the safety brain: rules, early warnings, the server loop
  cg_power.*     power triage
  cg_alarm.*     alarm manager with pluggable outputs (console, ledger, later SMS/voice)
  cg_ledger.*    tamper-proof ledger, signed with the device's Ed25519 key
  cg_sha256.*    SHA-256 and HMAC-SHA256
  cg_ed25519.*   SHA-512 and Ed25519 signatures (RFC 8032), no outside library
  cg_devkey.*    the device key pair: made on first run, mode 0600, fingerprint
  cg_ipc.*       message passing: QNX native, or a pthread stand-in on a PC
  cg_sim.*       simulated clinic and scenarios
  cg_types.*     shared types (devices, loads, frames, commands)
  cg_clock.*     monotonic time
  cg_meds.*      medicine store: batches, expiry, pack scans, movement records,
                 vaccines exposed to freezing or heat
  cg_auth.*      GS1 check digits, signed delivery notes, dates, pack verdicts
  cg_gs1.*       GS1 DataMatrix reader (raw scanner data: ]d2, FNC1/GS, AIs)
  cg_verifier.*  pluggable pack verifier: local list now, regulator slot later
  cg_district.*  district network: forecast, transfer planner, outbreak warning
  cg_status.*    status JSON, the four lifelines and their plain-language messages
  cg_http.*      the status server
  cg_sup.*       starts, watches and restarts the alarm service
  cg_stats.*     latency statistics and text histograms
  cg_hw.*        hardware drivers: temperature probes (file, 1-wire, hwmon,
                 I2C) and relays (Modbus TCP); life support never switched
tools/
  cg_verify.c       ledger checker (public key alone, or the demo key)
  cg_scan.c         reads and checks pack scans (cg-scan)
  cg_hw.c           bench test for probes and relays (cg-hw)
  cg_latency.c      live latency proof
  cg_alarmd.c       the alarm service process
  cg_district.c     runs the district month, writes results/district.json
  cg_restart.c      kills the alarm service 50 times, writes results/restart.json
  cg_audit.c        the Night Audit: 12 self-tests, sealed, writes results/audit.json
  coldchain_proof.py seals a 30-day fridge record for the Cold Chain Proof
  compact_replay.py turns a recorded run into a small replay file
dashboard/          the five screens (index.html, js/app.js), the QR check page
                    (verify.html) and the Medicine Bridge check page (bridge.html), js/scene.js the Power scene on img/clinic-night.jpg,
                    js/iso.js the 3D clinic on wide home screens, js/seal.js the seal
                    check, js/satmap.js the satellite map, js/intro.js the opening,
                    js/zee.js Zee the guide, js/predict.js the fridge forecast,
                    js/ops.js the Inbox, js/bridge.js the Medicine Bridge, js/gs1.js the Pack check, js/i18n.js the language switch; replay/ holds recorded
                    runs, data/ the measured results, the district month and the
                    sealed fridge record; vendor/ MapLibre GL JS and qrcode-generator
design/             the seven design pictures the screens follow
results/            measured latency and restart results, the simulated district
                    month, the sealed fridge record
tests/              unit tests (C), device key tests, hardware driver tests, tamper test, status server test, Night Audit test, dashboard tests (node)
docs/               QNX checklist, Windows setup, SAFETY.md (hazards, certification path),
                    HARDWARE.md (drivers, wiring, parts list), DEVPOST.md (the
                    hackathon write-up), VIDEO_SCRIPT.md (the demo video)
codelab/            Build a self-healing sensor service on QNX 8.0 in 30 minutes
scripts/            demo helpers
```

## Testing status

- **Tested here (Linux, GCC 13):** builds with no warnings. `make test` runs
  55 core checks (SHA-256 and HMAC test vectors, ledger edit/delete detection,
  power triage, alarm rules, the stuck thermometer, 1000 message-passing round trips, the demo day),
  37 device key checks (SHA-512 and Ed25519 against the RFC 8032 test
  vectors, every changed byte of a signature refused, the key file made once
  with mode 0600, a ledger checked with the public key alone, a chain rebuilt
  with the public key caught, another device's key refused), 47 GS1 and
  verifier checks (raw DataMatrix with and without `]d2`, FNC1, `<GS>`,
  the bracketed form, day 00, impossible dates, unknown AIs, the character
  set, every verdict of the local list, the regulator slot never saying OK,
  and the store setting aside a recalled batch), 57 hardware driver checks
  (probe text formats, the DS18B20 checksum and 85 °C power-on value refused,
  impossible readings refused, the MCP9808 conversion, life support refused
  by the relay layer even when mapped, normally-closed wiring, Modbus frames,
  and a real Modbus TCP exchange with a fake relay: echo, exception, wrong
  answer, no answer), the cg-scan test, a night with real-hardware options
  (a probe file used, a missing probe alarmed, an unreachable relay
  reported, the ledger intact), the codelab test (its supervisor restarts a
  killed program 3 times; the QNX service and client compile against
  stand-in headers),
  59 layer 2 checks (latency statistics, surge guard, acknowledgement,
  medicine store, status JSON, the full night, and killing and restarting the
  alarm service without losing an alarm), 80 layer 3 checks (dates, GS1
  check digits from published examples, pack codes, sealed and tampered
  delivery notes, every pack verdict, earliest-expiry-first, the midnight
  expiry, movement records, forged notes, the outbreak rule, the planner,
  network vs alone, determinism), the ledger tamper test (now also: key made on first run, mode 0600,
  public key alone, wrong key refused, demo key labelled), a status server test
  over real HTTP, a Night Audit run (all 12 self-tests, results sealed), and
  485 dashboard checks in node (replay files, the full
  night story, the triage cut, headline / eye / tiles always agreeing,
  medicine badges matching their days left on every recorded frame, the
  district month, the kill test, the sealed record and its tamper check, the
  QR link and the check page, the brand and footer, the satellite map's
  fallback, the fictional Chiweshe sites, live mode against a stand-in
  server, the Night Audit screens, the opening and About, and Zee: the tour
  and every answer checked against the replay, every number Zee says found
  in the state, medical questions refused, the voice note, a Shona and
  isiNdebele line for every line Zee says, and the QNX results beside Linux
  with their emulated labels, the fridge forecast card and Zee's forecast
  answers, and the Inbox screen: approve, dismiss, the signal queue; the Medicine
  Bridge and its check page; the Pack check tab and every sample), 100
  layer 4 checks (the fridge forecast on hand-made readings and all five
  recorded nights, with its backtest; the SMS size rules, texts in three
  languages, the queue and every suggestion on every recorded night; the
  Medicine Bridge needs, seals and link checks; the GS1 reader, and the same
  12 scans judged the same by the browser and by `cg-scan`). The layer 3 tests and a full
  night also run clean under AddressSanitizer and UndefinedBehaviorSanitizer.
- **Checked in a browser:** the published site in a cloud browser, at phone
  width (all five screens, both Proof tabs and the check page) and at
  desktop width (the overview layout). The satellite maps were seen as still
  pictures, because that browser has no WebGL. On 12 Dec the zoomable
  MapLibre map was checked on a real phone: it zooms and pans. The QR code
  was decoded with a QR reader and opens the check page.
- **Run on QNX (emulated), by Mo on 13 Dec 2026:** QNX 8.0 in QEMU with no
  KVM (software emulation, no hardware acceleration), on Windows 10 WSL. What
  she saw:
  - `uname`: QNX 8.0.0 x86_64.
  - The full-night scenario ran OK.
  - The alarm service was killed with SIGKILL and was back in 310.1 ms,
    with 0 alarms lost.
  - The ledger checked INTACT, with 127 entries.
  - Latency: `SCHED_FIFO` worst case 2.98 s against 94.4 s at normal
    priority, about 32 times better. The absolute times are dominated by the
    emulation.
  These are her numbers, kept in `results/qnx-run.json` and
  `results/latency-qnx.json`.
- **Not yet tested on QNX:** real hardware (or QEMU with KVM), the 50-round
  kill test (`cg-restart`), the Night Audit (`cg-audit`), `cg-district`, and
  the status server with the live dashboard. See
  [docs/QNX_CHECKLIST.md](docs/QNX_CHECKLIST.md).

## What comes next

The core is built so each of these can be added without changing what is
already there:

- Ed25519 signatures on the delivery notes and on the exported cold chain
  record (the ledger itself is already signed by each device's own key)
- a real barcode scanner on the device
- a QNX resource manager for the Raspberry Pi 5's 1-wire / I2C probes, and a
  battery monitor driver (the probe and relay drivers are built, see
  [docs/HARDWARE.md](docs/HARDWARE.md))
- the district network over real links, with each guardian sending its daily
  stock and use (it is one program simulating five clinics today)
- QNX resource manager (`/dev/guardian`) and `name_attach` so dashboards and other processes connect over message passing
- donor storage proof built on the ledger's hourly readings
- real SMS through a GSM modem on the device (the Inbox simulates it today), spoken alerts in local languages
- Guardian-in-a-box for mobile clinics

## Licence

MIT - see [LICENSE](LICENSE).
