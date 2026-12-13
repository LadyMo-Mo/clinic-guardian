# Clinic Guardian - safety

Clinic Guardian is a hackathon prototype. **It is not a certified medical
device**, and nothing here claims it is ready for a real clinic. This page
says what could go wrong, what the code already does about it, what is left,
and what a real product would have to go through.

All clinic data in the project is SIMULATED. There are no patients and no
patient data anywhere.

## Advisory - never controls therapy

The guardian watches equipment and power. It **never controls therapy**:

- It never sets or changes an oxygen flow, an incubator temperature, a
  dose, or anything a health worker sets for a patient.
- It never diagnoses and never gives treatment advice. Zee, the guide,
  answers only from the guardian's own state, by fixed rules.
- Its alarms, the fridge forecast and the failure estimates are **advice to
  a person**. An estimate never changes an alarm level.
- Nothing leaves the clinic without a person: every suggested message waits
  in the Inbox for the nurse to tap Approve and send (and today the SMS is
  simulated).

The one thing it does switch is **power to loads that are not life
support**, during an outage, so the battery lasts the night:

| Tier | Loads | What the guardian may do |
| --- | --- | --- |
| 0 life support | oxygen concentrator, incubator, the guardian | nothing - always powered (`src/cg_power.c`) |
| 1 cold chain | vaccine and blood fridges | at the battery reserve only, let a cold fridge coast on its own cold, and power it again well before its limit |
| 2-4 | delivery lights, sterilizer, office, fans | switch off when the battery would not last |

On a real install, life support goes on a circuit with **no relay at all**,
so no software fault can switch it off. The relay drivers also refuse to
switch a tier 0 load (see [HARDWARE.md](HARDWARE.md)).

## Hazard analysis

A first pass in the style of ISO 14971. "In the code" means it is built and
tested here; "residual" is what is still open.

| # | Hazard | Possible cause | In the code | Residual |
| --- | --- | --- | --- | --- |
| H1 | Life support loses power | a bug in triage switches tier 0 off | tier 0 is always on in `cg_power.c`; tested in `tests/test_core.c`; relay drivers refuse tier 0 | a real install must wire tier 0 with no relay; an empty battery still means no power |
| H2 | Vaccines spoil unseen | fridge warms or freezes, alarm missed | range, trend, door, stuck-probe and probe-failure rules (`cg_brain.c`); critical alarms escalate | a person has to act on the alarm |
| H3 | A wrong reading looks normal | a probe sticks or drifts | stuck-probe rule (same value for 15 min), probe-failure alarm | slow drift inside the band is not caught; probes need regular calibration |
| H4 | An alarm is lost | the alarm service crashes | the supervisor restarts the alarm service at once and re-sends every alarm it had not confirmed (`cg_sup.c`); measured: restart in 310.1 ms with 0 lost on QNX (emulated) | a power loss to the guardian itself; needs its own battery and a watchdog |
| H5 | An alarm comes too late | other work delays the safety thread | the brain runs as a SCHED_FIFO real-time thread on QNX; message passing passes the sender's priority on | timing was measured on an emulator, not on clinic hardware |
| H6 | The cold chain record is changed | someone edits the log to hide a breach | hash-chained ledger signed by the device's own Ed25519 key; `cg-verify` checks it with the public key alone | the device must be kept physically safe; a stolen device can sign new lines |
| H7 | A fake or recalled medicine reaches a patient | a trader's pack, a copied code, a recalled batch | delivery-note check, GS1 parsing with check digit, expiry, recall list and copied-serial check; a failed pack is set aside, never stocked | the local list must be kept up to date; the regulator link is not built |
| H8 | Staff trust the dashboard too much | a forecast or estimate is wrong | every estimate says "Estimate" and "if nothing changes", shows its range and confidence, and never changes a level | training; the backtest is on simulated nights only |
| H9 | Surge isolation leaves the clinic on a weak battery | grid surges while the battery is low | the clinic stays isolated only until the grid is calm for 5 min; triage keeps running on battery | if the battery is empty during a long surge, loads lose power; a real install needs a protected changeover |
| H10 | A message goes to the wrong person, or says too much | an automatic send | nothing is sent without a person's tap; messages go to roles and carry no patient details | the real SMS path is not built |
| H11 | Wrong language misleads staff | a translation error | English is the reference; Shona and isiNdebele lines are marked as unchecked drafts | a speaker must check every line before use |

## Path to certification

What a real product would need, in order. None of this has been done.

1. **Decide the intended use and the class.** A remote temperature monitor
   for vaccine fridges and a power manager for a clinic may each be
   regulated differently. Ask the national regulator (in Zimbabwe, MCAZ)
   how it classes the device. For cold chain monitoring, WHO's PQS scheme
   (category E006, temperature monitoring devices) is the usual route for
   health programmes.
2. **Risk management - ISO 14971.** Turn the table above into a full risk
   management file: every hazard, its severity and likelihood, the controls,
   proof that each control works, and a review after release.
3. **Software lifecycle - IEC 62304.** Give each part a software safety
   class (A, B or C). The parts that switch power or raise alarms are likely
   class B or C, which means written requirements, an architecture, unit and
   integration tests traced to the requirements, a list of third-party code
   (SOUP), problem tracking and controlled releases.
4. **The platform.** QNX offers a version certified for medical use (QNX OS
   for Medical) with its own safety case, which helps class B or C software.
   The emulator runs in this project are not that.
5. **Electrical and alarm standards.** If the guardian sits near patients
   or drives alarms for medical equipment, IEC 60601-1 (electrical safety)
   and IEC 60601-1-8 (alarm systems) apply. The relay and sensor wiring
   must be done by a qualified electrician.
6. **Cyber security.** IEC 81001-5-1 for health software security, and
   keys kept in secure hardware on the device.
7. **Clinical and field testing**, with health workers, in a real clinic,
   before anyone relies on it.

## Where this is in the code

- Power triage and the tier rules: `src/cg_power.c`, `src/cg_power.h`
- Safety rules and alarms: `src/cg_brain.c`, `src/cg_alarm.c`
- Restart without losing alarms: `src/cg_sup.c`
- Signed ledger: `src/cg_ledger.c`, `src/cg_devkey.c`, `src/cg_ed25519.c`
- Medicine checks: `src/cg_auth.c`, `src/cg_gs1.c`, `src/cg_verifier.c`
- Hardware drivers and wiring: [HARDWARE.md](HARDWARE.md)
