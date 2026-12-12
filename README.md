# Clinic Guardian - a Zeesoo system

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

It also runs the clinic's **medicine store**: every batch with its expiry
date, every pack checked against the supplier's signed delivery note, and -
with several clinics on one network - transfers between clinics before
anyone runs out, and an early warning when a clinic's use of a medicine
spikes.

Built for the QNX Global Hackathon (Robotics & Medical). Sensors, stock,
suppliers and the district are simulated; the brain, the power triage, the
alarms, the ledger, the alarm service restart, the pack checks and the
latency measurements are real code doing real work.

> Status: layers 1, 2 and 3. Host build and all tests pass on Linux. The QNX 8.0
> build uses the SDP's `qcc` and has not yet been compiled or run on QNX - see
> [Testing status](#testing-status) and [docs/QNX_CHECKLIST.md](docs/QNX_CHECKLIST.md).

**Layer 2 adds:**

- a **live latency proof** (`cg-latency`): alarm response time measured with
  `CLOCK_MONOTONIC` while low-priority tasks flood every CPU, at normal
  priority and at real-time priority (`SCHED_FIFO`) - [results](#latency-proof),
- a **tiny status server** in C (POSIX sockets) that serves live JSON and the
  dashboard,
- the **alarm service as a separate process** that the guardian restarts
  within about a millisecond if it is killed, without losing an alarm,
- a **dashboard** (plain HTML/CSS/JS, works on a phone): nurse view, district
  view, living clinic map and latency panel, with a **replay mode** that works
  with no backend, so it doubles as a public demo page,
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

Everything on the dashboard is labelled SIMULATED. The demo is set in a
**simulated rural health network in Chiweshe, Mazowe District, Zimbabwe**,
with five clearly fictional clinics (Hornbill Health Post, Fish Eagle Clinic,
Kingfisher Maternity Unit, Weaverbird Clinic and Sunbird Health Centre). Their
sites are made up too, and no real clinic or hospital is named or shown.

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

3. Copy the four programs and the `dashboard` folder to the target (for
   example with `scp` if your image runs an SSH server) and run them from a
   writable directory:

   ```sh
   cd /tmp/cg
   ./clinic-guardian                                   # demo day
   ./cg-verify guardian-ledger.log                     # check the record
   ./cg-latency --label "QNX 8.0 on QEMU" --js latency-qnx.js
   ./clinic-guardian --scenario full-night --http 8080 --latency results/latency.json
   ```

Step-by-step for Windows (WSL2, QNX Software Center, QEMU):
[docs/WINDOWS_SETUP.md](docs/WINDOWS_SETUP.md).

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
| `-k, --key-file PATH` | key that seals the ledger (else `$CG_LEDGER_KEY`, else a demo key) |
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

## The scenarios

| Scenario | What happens |
| --- | --- |
| `demo` | A day at a rural clinic, 06:00-20:00: a 12-hour grid outage, a fridge door left open, oxygen sieve beds failing, a loose blood-fridge probe, and a vaccine fridge that silently stops cooling. |
| `outage` | An 18-hour outage through the night. Shows the power triage shedding loads as the battery drains, and the fridges coasting on their own cold at the battery reserve. |
| `normal` | Six quiet hours on grid power. Nothing should alarm. |
| `fridge-failure` | The vaccine fridge stops cooling and nobody comes: early warning, then a breach, then critical. |
| `full-night` | One night, 18:00-06:00, made for the video: the grid fails and triage cuts the sterilizer, office computer and fans; at 19:00 the district courier delivers four packs of Amoxicillin on a signed note and each scans genuine; at 19:10 a trader's pack is scanned, is on no delivery note and is set aside with a critical alarm; oxytocin runs low; the vaccine fridge's thermostat sticks and it freezes (Penta and HepB flagged until the shake test); at midnight a batch of ORS reaches its expiry date and leaves usable stock; the grid comes back with a 293 V surge and the guardian isolates the clinic; at 01:00 the alarm service is killed and restarted, and the blood fridge alarms that follow still get through. |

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

### Alarm service that survives being killed

Alarms leave the guardian through a separate process, `cg-alarmd`. In a real
clinic it would sound the siren and send the alarm to the nurse's phone; here
it writes each alarm to `alarm-feed.log` (SIMULATED delivery). The guardian
starts it, numbers every alarm, and keeps each one until the service
confirms it. If the service dies, the guardian starts a new one at once and
re-sends anything not yet confirmed. The full night kills it with `SIGKILL`
at 01:00; on the Linux test machine the new process was ready in about 1 ms,
and no alarm was lost. Every death and restart goes into the ledger.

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

All products, batches, serial numbers and suppliers are SIMULATED (product
numbers use the GS1 restricted-circulation range so they can't clash with a
real product). The shared-key seal stands in for what a real roll-out would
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

`dashboard/` - plain HTML, CSS and JavaScript, no build step. The one
library is MapLibre GL JS 4.7.1 (free, BSD licence), kept in
`dashboard/vendor/` so nothing loads from a CDN. Branded "Clinic Guardian -
a Zeesoo system", with a shield logo whose left eye is emerald (safe) and
right eye amber (risk).

**Satellite map:** the District and Medicines views draw the five fictional
clinics on a free satellite image of Chiweshe - EOxCloudless 2025 by EOX IT
Services GmbH (contains modified Copernicus Sentinel data 2025, CC BY-NC-SA
4.0), credited on the map. No Mapbox and no API key. The licence allows
non-commercial use, which covers this hackathon demo; a paid product would
need a commercial imagery licence. The tiles need internet; without it, or
on a browser without WebGL, the views fall back to a plain drawing.

- **Nurse view:** the four lifelines (power, oxygen & newborn, cold chain,
  medicine) as green / amber / red cards with one plain sentence each
  ("Vaccine fridge too cold - check the thermostat now"), one tap to
  acknowledge, and the night's events.
- **District view:** the five clinics on the satellite map, each pin
  coloured by its worst problem, then a card per clinic, worst first. Tap a
  pin or a card to open that clinic.
- **Medicines:** the clinic's store - what needs attention, every batch with
  its expiry, the night's pack checks (genuine or why not) - and the district
  month: a day-by-day player with the night's transfers drawn as arrows on the
  satellite map, days of
  stock left per clinic and medicine, the warnings so far, and network vs
  alone. `?view=meds&day=12&run=alone` opens a set day and run.
- **Clinic map:** a floor plan with power flowing from the grid, solar panel
  and battery through the guardian to each machine. When triage cuts a load
  its line goes dark; the lines to oxygen, the incubator and the fridges stay
  lit. A surge shows the grid line red and isolated.
- **Latency panel:** the normal vs real-time comparison from the latency
  results, with histograms. A QNX result (`dashboard/data/latency-qnx.js`)
  shows beside the Linux one when it exists.
- **Replay mode:** plays recorded runs with play / pause, speed and a
  timeline, with no backend. Add `?mode=replay` to force it, or
  `?view=map&speed=10` and similar to open a set view for filming.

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
priority. These are Linux numbers from a virtual machine; the QNX numbers
will be measured on QEMU and labelled as such (see the checklist). The full
results, with histograms, are in `results/latency.json`.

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
  cg_meds.*      medicine store: batches, expiry, pack scans, movement records,
                 vaccines exposed to freezing or heat
  cg_auth.*      GS1 pack codes, check digits, signed delivery notes, dates
  cg_district.*  district network: forecast, transfer planner, outbreak warning
  cg_status.*    status JSON, the four lifelines and their plain-language messages
  cg_http.*      the status server
  cg_sup.*       starts, watches and restarts the alarm service
  cg_stats.*     latency statistics and text histograms
tools/
  cg_verify.c       ledger checker
  cg_latency.c      live latency proof
  cg_alarmd.c       the alarm service process
  cg_district.c     runs the district month, writes results/district.json
  compact_replay.py turns a recorded run into a small replay file
dashboard/          nurse, district, medicines, map and latency views; replay/ holds
                    recorded runs, data/ the latency results and the district month,
                    js/satmap.js the satellite map, vendor/ MapLibre GL JS
results/            measured latency results, the simulated district month
tests/              unit tests (C), tamper test, status server test, dashboard tests (node)
docs/               QNX checklist, Windows setup guide
scripts/            demo helpers
```

## Testing status

- **Tested here (Linux, GCC 13):** builds with no warnings. `make test` runs
  51 core checks (SHA-256 and HMAC test vectors, ledger edit/delete detection,
  power triage, alarm rules, 1000 message-passing round trips, the demo day),
  59 layer 2 checks (latency statistics, surge guard, acknowledgement,
  medicine store, status JSON, the full night, and killing and restarting the
  alarm service without losing an alarm), 80 layer 3 checks (dates, GS1
  check digits from published examples, pack codes, sealed and tampered
  delivery notes, every pack verdict, earliest-expiry-first, the midnight
  expiry, movement records, forged notes, the outbreak rule, the planner,
  network vs alone, determinism), the ledger tamper test, a status server test
  over real HTTP, and 117 dashboard checks in node (replay files, the full
  night story, the map's triage cut, the medicines view and the district
  month, the brand, the satellite map's fallback, the fictional Chiweshe
  sites, live mode against a stand-in server). The layer 3 tests and a full
  night also run clean under AddressSanitizer and UndefinedBehaviorSanitizer.
- **Checked in a browser:** the published site at phone width (cloud
  browser), including the satellite maps as still pictures. That browser has
  no WebGL, so the zoomable MapLibre map has not been seen working yet. Not
  yet checked on a real phone.
- **Not yet tested:** the QNX build. The QNX-only code (`ChannelCreate`,
  `ConnectAttach`, `MsgSend`, `MsgReceive`, `MsgReply` in `src/cg_ipc.c`) and
  the socket library linking (`-lsocket`) have not been compiled with `qcc`
  or run on QNX yet. The rest is plain C99 and POSIX. See
  [docs/QNX_CHECKLIST.md](docs/QNX_CHECKLIST.md).

## What comes next

The core is built so each of these can be added without changing what is
already there:

- public-key signed delivery notes, and a real barcode scanner on the device
- the district network over real links, with each guardian sending its daily
  stock and use (it is one program simulating five clinics today)
- QNX resource manager (`/dev/guardian`) and `name_attach` so dashboards and other processes connect over message passing
- failure prediction
- donor storage proof built on the ledger's hourly readings
- offline SMS alerts and sync, spoken alerts in local languages
- Guardian-in-a-box for mobile clinics

## Licence

MIT - see [LICENSE](LICENSE).
