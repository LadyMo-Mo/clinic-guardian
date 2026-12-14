# Clinic Guardian - demo video script (under 3 minutes)

Target length **2:45**, so there is room to spare: judges are not required
to watch past 3:00. The narration is about 340 words, which reads in about
2:25 at a calm pace. Read it aloud once with a timer before recording.

**Two kinds of scenes:**

- **Laptop** - a terminal on Windows 10 WSL, logged in to QNX 8.0 in QEMU
  (`ssh -p 2222 qnxuser@localhost`, then `cd cg`). Make the font big
  (at least 20 pt) so it reads on a phone.
- **Phone** - the dashboard at https://clinic-guardian.vercel.app, in replay
  mode. Record the phone screen (screen recorder) rather than filming it.

**Before you record:**

- Run the QNX commands once beforehand. QEMU without KVM is slow, so record
  each command's full output and cut the waiting out in editing. Do not
  speed up or change any number on screen.
- Have these phone links ready (from `docs/QNX_CHECKLIST.md`):
  `?view=home`, `?view=power`, `?view=proof&proof=crash`,
  `?view=proof&proof=chain`, `?view=medicine`, `?view=district&day=12`.
- Everything on screen should say SIMULATED where it applies. Keep it in
  frame; don't crop it out.
- Say "emulated" whenever a QNX time is on screen.

---

## Scene 1 - The problem (0:00-0:15) - Phone

**On screen:** the opening plays: Guardian's eyes open, the clinic at
night, "22:41 - Grid power lost", the rooms go dark while oxygen, the
incubator and both fridges stay lit.

**Say:**
"At night a rural clinic has one nurse, and machines that keep people alive.
When the power fails, or a fridge quietly stops cooling, nobody notices
until vaccines are ruined or a baby gets cold. This is Clinic Guardian."

## Scene 2 - It runs on QNX (0:15-0:30) - Laptop

**On screen:** the QEMU window with `Startup complete`, then in the SSH
window type `uname -a` (shows QNX 8.0.0 x86_64).

**Say:**
"It's one real-time safety brain, written in C, running on QNX 8.0. Here
it's in QEMU on my Windows 10 laptop - without hardware acceleration, so
everything is emulated and slower than real hardware."

## Scene 3 - The full night (0:30-0:55) - Laptop

**On screen:** `./clinic-guardian --scenario full-night`. Hold on the
start-up lines (message passing, "real-time FIFO thread", the device key),
then let the alarms scroll: grid lost, power switched off by tier, fridge
warnings.

**Say:**
"Sensor readings reach the brain through QNX message passing, and the brain
runs at real-time FIFO priority. When the grid fails it decides who gets
power: life support first, then the vaccine fridges, then everything else
only while the battery can last the night."

## Scene 4 - Kill it (0:55-1:15) - Laptop

**On screen:** the 01:00 lines: "SIGKILL sent to the alarm service",
"Alarm service ... was stopped by signal 9 - restarting it", then the end
summary line "Alarm service: ... restart(s), last restart ... ms".
Freeze-frame on the restart time.

**Say:**
"Alarms leave through their own process. At one in the morning we kill it,
like a crash. A supervisor starts it again and re-sends every alarm it hadn't
confirmed. On my QNX run it was back in 310 milliseconds, emulated, with no
alarm lost."

## Scene 5 - Proof nobody can fake (1:15-1:30) - Laptop

**On screen:** `./cg-verify guardian-ledger.log` - "INTACT".

**Say:**
"Every alarm and decision goes into a record sealed with the device's own
key. Change one line and this check fails. My QNX run: intact, 127 entries."

## Scene 6 - Why real-time matters (1:30-1:45) - Laptop, then Phone

**On screen:** the end of `cg-latency` output with the two worst-case lines,
then on the phone `?view=proof&proof=crash`, scrolled to the "Seen on QNX
8.0" card.

**Say:**
"With the CPU flooded, the worst alarm time at real-time priority was about
32 times better than at normal priority. The seconds come from the emulator -
the gap is what matters."

## Scene 7 - What the nurse sees (1:45-2:15) - Phone

**On screen:** quick cuts, about 5 seconds each:
1. `?view=home` - the Guardian Eye with the four lifelines.
2. `?view=power` - the clinic during the power cut.
3. Inbox - an alarm as an SMS; tap the language button to show Shona.
4. `?view=medicine` - Pack check, tap the recalled batch sample: set aside.
5. `?view=proof&proof=chain` - the cold chain record and its QR code.

**Say:**
"On her phone the nurse sees what needs her now, in English, Shona or
isiNdebele. The guardian also runs the medicine store - a recalled or copied
pack never reaches the shelf - and it proves the cold chain held, with a QR
code anyone can check."

## Scene 8 - The district (2:15-2:30) - Phone

**On screen:** `?view=district&day=12`, press play for a few days so the
transfers move on the map. The SIMULATED label in view.

**Say:**
"With five clinics on one network, stock moves before anyone runs out. In a
simulated month that meant zero days out of stock, against twenty-two
working alone."

## Scene 9 - Close (2:30-2:45) - Laptop or Phone

**On screen:** the GitHub repo page, then the shield logo with
"Clinic Guardian - a Zeesoo system".

**Say:**
"The code, the QNX evidence and a 30-minute codelab are on GitHub. Clinic
Guardian was designed and directed by me, Moesha Nyoni, and the code was
written with Claude. Clinic data in this video is simulated, and this is not
a certified medical device."

---

## Upload checklist

- [ ] Under 3:00 (aim for 2:45).
- [ ] Public on YouTube, as the rules ask.
- [ ] Shows the project running on QNX (scenes 2-6).
- [ ] Every QNX time said or shown as emulated.
- [ ] Link the video in the Devpost entry, with the repo link.
