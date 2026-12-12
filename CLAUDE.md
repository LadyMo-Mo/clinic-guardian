# Clinic Guardian - notes for Claude

## Why this exists

At night a rural clinic has one nurse and machines that keep people alive.
When the power fails or a fridge quietly freezes, nobody notices until
vaccines are ruined or a baby is at risk. Clinic Guardian is the colleague
that never sleeps: it watches every machine, decides in milliseconds what
gets power, warns the nurse in her language, and keeps proof nobody can fake.

Who it is for: the nurse on duty, the district health officer, donors and the
ministry, and the patient who never sees it but lives because of it.

Every change should make that nurse's night safer or that proof stronger.

## Rules for every change

- Every number on a screen comes from the simulation or from a real
  measurement (with where it was measured). Never invent one, never copy one
  from a design picture.
- All clinic data is SIMULATED and says so. Clinics, sites and patients are
  fictional (Chiweshe, Mazowe District). No patient details anywhere.
- Not a certified medical device. Never give diagnoses or treatment advice;
  for anything outside the system, say "please ask a clinician".
- Status must agree everywhere: headline, eye, tiles, alerts, cards all read
  from the same levels.
- Phone first, premium look matching the pictures in `design/`.
- No API keys or secrets in the browser. A server-side key goes only in
  Vercel environment variables.
- C code stays C99/POSIX and builds for QNX 8.0 (`make qnx`); QNX-only code
  sits behind `#ifdef __QNX__`. Name the QNX files for each feature in the
  README.
- Every new part gets tests, wired into `make test`. Update the README
  (features, QNX files, the why). Deploy: push to `main`, Vercel builds the
  `dashboard` folder (project `clinic-guardian`, https://clinic-guardian.vercel.app).
- Shona (`dashboard/i18n/sn.json`) and isiNdebele (`dashboard/i18n/nd.json`)
  are drafts until Mo checks them. Add new screen text to both files with
  `checked: false`, keeping the line order the same in both.

## Layout in one breath

`dashboard/js/zee.js` is Zee, the Zeesoo guide: rules-based, answers only
from the status the screens show, never medical advice. Keep it that way.

`src/` the guardian (brain, power triage, alarms, ledger, medicine store,
district, status server, supervisor). `tools/` the command-line tools
(verify, latency, restart test, district month, night audit). `dashboard/`
the static site (no build step). `results/` measured and simulated results.
`tests/` C tests, shell tests, `tests/test_dashboard.js` (node).
`make test` runs everything.
