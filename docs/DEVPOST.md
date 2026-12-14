# Clinic Guardian - Devpost submission text

Copy each section into the matching Devpost field. Category: **Robotics &
Medical**. Bonus prize: **Best Codelab / Tutorial** - tutorial URL:
`https://github.com/LadyMo-Mo/clinic-guardian/tree/main/codelab`.

Judging criteria used below, as listed for the QNX Global Hackathon 2026:
technological implementation, design, potential impact, and innovation / AI
creativity. Check them against the official Devpost page before you submit.

Every number here comes from the repo's own results files. Clinic data is
SIMULATED. Lines in [square brackets] are for Mo to fill in or delete.

---

## Tagline

One real-time safety brain on QNX that keeps a rural clinic's vaccines,
newborns and oxygen safe through the night.

## Inspiration

At night a rural clinic often has one nurse and machines that keep people
alive: a vaccine fridge, a blood fridge, a newborn incubator, an oxygen
concentrator. When the power fails, or a fridge quietly stops cooling, nobody
notices until vaccines are ruined or a baby gets cold - and nobody can prove
afterwards what really happened.

We wanted a colleague that never sleeps: something that watches every
machine, decides in milliseconds what gets power, warns the nurse in her own
language, and keeps a record nobody can fake. That is a real-time, safety
problem, which is what QNX is built for.

[Mo: one or two sentences in your own words on why this matters to you.]

## What it does

Clinic Guardian runs on QNX 8.0 and watches a clinic's life-critical
equipment and its battery, solar and grid power.

- **Decides who gets power.** When the grid fails, life support comes first,
  then the cold chain, then everything else only while the battery can still
  last the night.
- **Raises alarms early.** It catches a fridge whose compressor runs but no
  longer cools hours before the vaccines leave 2-8 C, a stuck thermometer,
  an open fridge door and failing oxygen purity.
- **Survives its own failures.** Alarms leave through a separate process. If
  that process is killed, a supervisor starts it again and re-sends every
  alarm it had not confirmed.
- **Keeps proof.** Every alarm, power decision and hourly temperature goes
  into a hash-chained record sealed with the device's own Ed25519 key. Anyone
  can check it with the public key alone, and a QR code opens a page that
  re-checks it.
- **Tests itself every night.** The Night Audit runs 12 self-tests - it
  kills its own alarm service, freezes and unplugs a thermometer, tampers
  with a copy of its record, floods the CPU - and seals the results.
- **Runs the medicine store.** Batches and expiry dates, GS1 DataMatrix pack
  checks against the supplier's signed delivery note (a copied or recalled
  pack is set aside), and a district network that moves stock between
  clinics before anyone runs out.
- **Talks to people.** A phone-first dashboard with five screens, an SMS to
  the nurse in English, Shona or isiNdebele (simulated), and Zee, a guide
  that answers only from what the guardian measured.

Live demo (replay mode, no backend): https://clinic-guardian.vercel.app

## How we built it

Clinic Guardian was **designed and directed by Moesha Nyoni, code written
with Claude** (an AI model by Anthropic). Mo set the goal, the rules every
change follows (no invented numbers, simulated data said out loud, phone
first), the order of the work and what counts as done; she reviewed what came
back, ran it on QNX herself and decided what shipped.

- **C99 / POSIX core**, no outside libraries, including our own SHA-256,
  HMAC, SHA-512 and Ed25519 checked against the published test vectors.
- **QNX native message passing.** Sensor frames go to the safety brain with
  `MsgSend` / `MsgReceive` / `MsgReply` over a `ChannelCreate` /
  `ConnectAttach` channel (`src/cg_ipc.c`).
- **Real-time priority.** The brain thread runs at `SCHED_FIFO`
  (`src/main.c`, `start_brain_thread`).
- **Process supervision.** `src/cg_sup.c` forks the alarm service
  (`cg-alarmd`), waits on it and restarts it, re-sending unconfirmed alarms.
- **Toolchain and target.** QNX SDP 8.0 (8.0.6 patch), `qcc
  -Vgcc_ntox86_64`, an x86_64 QEMU image made with `mkqnximage`, on Windows
  10 WSL2. Without KVM we started QEMU by hand in software emulation; the
  exact command is in the README.
- **Hardware drivers ready.** DS18B20, MCP9808 and file-based (resource
  manager) temperature probes and Modbus TCP relays, with life support never
  switched off by the relay layer.
- **Dashboard** in plain HTML, CSS and JavaScript, served live by a small C
  status server, or as recorded replays on Vercel.
- **Tests.** `make test` runs more than 900 checks across the C code and the dashboard.

## Challenges we ran into

- **No KVM on Windows 10.** `mkqnximage` built the image but could not start
  it. We started QEMU ourselves in software emulation and forwarded SSH to
  port 2222. Everything ran, slowly - so our QNX timings are emulator
  timings, and we label them that way.
- **Not losing an alarm when its process dies.** Restarting is easy; making
  sure no alarm is lost or sent twice took numbered alarms, confirmations and
  a re-send queue.
- **Honest numbers.** Every figure had to come from a run we could point
  to, and every simulated thing had to say so on screen.
- **A record nobody can fake** without a server: each device makes its own
  key pair on first run and the private key never leaves it.

## Accomplishments that we're proud of

- **It ran on QNX 8.0** (QEMU software emulation, no KVM): the full night
  ran; the alarm service was killed with SIGKILL and was back in 310.1 ms
  with 0 alarms lost; the record checked INTACT with 127 entries.
- **Real-time priority made a measurable difference on QNX:** under CPU
  load the worst-case alarm time was 2.98 s at `SCHED_FIFO` against 94.4 s
  at normal priority, about 32 times better. (Absolute times are set by the
  emulator, not clinic-grade.)
- **On a Linux test machine:** 50 kill rounds, 250 alarms sent, 250
  delivered, 0 lost, restart average 1.05 ms; worst-case alarm latency
  under load 55.5 us at real-time priority against 6994.5 us at normal.
- **In a simulated district month,** the network of five clinics had 0
  days out of stock against 22 working alone, and spotted the outbreak on
  day 13.
- **A codelab** that teaches QNX message passing and self-healing services
  to a beginner in about 30 minutes.

## What we learned

- QNX message passing makes a crash stay small: the alarm service could die
  and the safety brain never noticed beyond a re-send.
- `SCHED_FIFO` matters most exactly when the machine is busiest.
- Emulation proves behaviour, not timing. Real timing needs real hardware
  or KVM.
- Directing an AI to write safety-related code works when the rules are
  written down first and every claim has to be backed by a test or a
  measurement.

## What's next for Clinic Guardian

- Run it on a Raspberry Pi 5 with real probes and a relay board (the drivers
  and wiring guide are ready).
- A QNX resource manager (`/dev/guardian`) with `name_attach`, so other
  processes connect over message passing.
- A real SMS gateway through a GSM modem, and spoken alerts in local
  languages.
- Shona and isiNdebele text checked by native speakers.
- The path to certification: intended use with the regulator, ISO 14971
  risk management, IEC 62304, QNX OS for Medical (see `docs/SAFETY.md`).
- Field testing with a real clinic.

Clinic Guardian is not a certified medical device and gives no diagnosis
or treatment advice.

## Built with

C, POSIX, QNX 8.0, QNX SDP 8.0, qcc, QEMU, mkqnximage, WSL2, HTML, CSS,
JavaScript, MapLibre GL JS, Vercel, Claude

---

## How this maps to the judging criteria

| Criterion | Where the judges can see it |
| --- | --- |
| **Technological implementation** | QNX message passing (`src/cg_ipc.c`), `SCHED_FIFO` (`src/main.c`), supervisor restart (`src/cg_sup.c`), Ed25519-sealed ledger (`src/cg_ledger.c`), Night Audit (`tools/cg_audit.c`), more than 900 test checks. Real QNX run results in `results/qnx-run.json` and `results/latency-qnx.json`. README section "QNX evidence" |
| **Design** | Phone-first dashboard built from seven design pictures (`design/`), the nurse's night as the story, three languages, SIMULATED labels everywhere, safety tiers so life support is never switched off (`docs/SAFETY.md`) |
| **Potential impact** | Vaccines, newborns and oxygen in clinics with unreliable power; proof of the cold chain for donors and ministries; a district network that prevents stock-outs. Hardware cost about $230-450 (`docs/HARDWARE.md`) |
| **Innovation / AI creativity** | A guardian that attacks itself every night and seals the results; a fridge forecast checked against every recorded night; Zee, a guide that answers only from measurements; built by a director working with an AI under written rules (README "How this was built") |
