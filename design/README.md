# Design images

Mo's design images for the Clinic Guardian dashboard. They show the look and
layout only. Every number on the real dashboard comes from the simulation or
from real measurements in `results/`, never from these pictures. Place names
and figures in the pictures are placeholders.

| File | What it shows |
| --- | --- |
| `01-home-guardian-eye.png` | Phone home screen. Shield logo with "Clinic Guardian, a Zeesoo system" and an EN/SN language switch. A big ring split into four arcs (Power, Oxygen, Cold chain, Medicine) around a centre shield with the clinic's status and name marked "(simulated)". Four glass tiles below: Battery %, Oxygen %, Vaccine Fridge °C, Medicines expiring soon, each with a small trend line. Bottom tab bar: Clinic, District, Medicine, Proof. |
| `02-power-cut-3d-clinic.png` | A 3D cut-away of a small clinic at night. Top banner: time, "Grid power lost", Guardian protecting life-critical equipment. Glowing lines run from the power room to the shielded rooms (oxygen concentrator, vaccine fridge, incubator, blood fridge). A side panel lists priority equipment ON and non-essential loads (lights, fans, office) CUT. Bottom bar: battery hours protected. SIMULATED tag top right. |
| `03-district-map.png` | Wide district command screen. Left: "Clinics by Risk" list with rank, HIGH/MEDIUM/LOW badges, alerts and stock, sparklines. Centre: satellite map with glowing clinic pins and a curved transfer route with a truck and a "send doses" callout. Right: "Unusual rise" outbreak card with a 4-day chart, a district overview (clinics, alerts, uptime) and a system-health card. Bottom strip: medicine in district, pending transfers, cold chain, last update. |
| `04-medicine-store.png` | Tablet "Medicine Store" screen. Grid of medicine cards: name, stock, a progress bar, days left and a days badge (green 90d, amber 30d/7d), with a product picture. One red card: "Batch not recognised. Possible falsified medicine. Do not dispense." with a scan reference. Right panel: storage room temperature and humidity against targets, and cold storage items OK. Footer: tamper-proof record trail with a "View Full Audit Log" button. |
| `05-never-crashes-race.png` | "Technical Showcase". Left: "Never crashes" - alarm-service KILLED, then RESTARTED with the gap in ms, a timeline, and "0 alarms lost". Right: "Alarm Signal Race" line chart, real-time Guardian vs a normal system, worst-case latency callouts and two big numbers at the bottom. |
| `06-cold-chain-proof.png` | "Cold Chain Proof" certificate. Header with a "chain verified" seal. A 30-day temperature chart with the 2-8 °C band shaded and one amber point marked "freeze risk caught and corrected". Cards below: batch details, clinic (simulated), record period, and a QR code to verify the record with a record ID. A signature and a "Verified by" badge at the bottom. |
| `07-overview-layout.png` | Desktop overview layout: left sidebar menu, a row of four stat cards, a large centre panel, three smaller panels below, a risk-alerts column on the right, an insight bar at the bottom and a "Powered by Zeesoo - Land. People. Health." block. Used for layout and footer only. |
| `08-clinic-base-render.png` | Mo's textless render of the clinic at night, every room lit, seen from above with the roof cut away: waiting area, office, incubator room (front middle), oxygen room (back middle), ward (back right), cold room with the vaccine fridge (front right), solar panels on the roof. This one is used as the base art of the Power screen (`dashboard/img/clinic-night.jpg`). Rooms are darkened, machines glow and labels are drawn in code from the simulation. |

## How the dashboard uses them

- No patient data, patient counts or ward photos (from 07) are used.
- No signatures (from 06). The QR code opens the real verification page for
  that record.
- Restart time and the speed race (05) use `results/latency.json` and say
  where they were measured.
- Status is worked out once from the simulation and shown the same way on
  every screen.
