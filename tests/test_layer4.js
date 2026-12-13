/*
 * Layer 4 tests (node, no browser): the pure logic behind
 *   step 4 - fridge failure prediction (dashboard/js/predict.js)
 *   step 5 - approvals inbox and SMS alerts (dashboard/js/ops.js)
 * checked on hand-made readings and on every recorded night.
 *
 * Run: node tests/test_layer4.js   (or make test)
 * SPDX-License-Identifier: MIT
 */
"use strict";
const fs = require("fs");
const path = require("path");
const C = require("../dashboard/js/core.js");
const P = require("../dashboard/js/predict.js");

const ROOT = path.join(__dirname, "..", "dashboard");
let checks = 0, fails = 0;
function ok(cond, what) { checks++; if (!cond) { fails++; console.log("FAIL: " + what); } }

/* the recorded nights */
global.window = global.window || {};
fs.readdirSync(path.join(ROOT, "replay")).filter((f) => f.endsWith(".js")).forEach((f) => {
  // eslint-disable-next-line no-eval
  (0, eval)(fs.readFileSync(path.join(ROOT, "replay", f), "utf8"));
});
const NIGHTS = {};
Object.keys(window.CG_REPLAYS).forEach((k) => { NIGHTS[k] = C.expandReplay(window.CG_REPLAYS[k]); });

/* hand-made frames: one vaccine fridge, readings every 5 min */
function fake(temps, opts) {
  opts = opts || {};
  return temps.map((t, i) => ({ sim_minute: i * 5, devices: [{ id: "vaccine_fridge", label: "Vaccine fridge", temp_c: t,
    powered: opts.powered !== false, running: opts.running !== false, door_open: !!opts.door, sensor_ok: t !== null, safe_lo: 2, safe_hi: 8 }] }));
}
const line = (a, step, n) => Array.from({ length: n }, (_, i) => +(a + step * i).toFixed(3));

/* ---------- step 4: fridge failure prediction ---------- */
{
  // the maths
  const fit = P.fitLine([{ t: 0, v: 1 }, { t: 1, v: 3 }, { t: 2, v: 5 }]);
  ok(Math.abs(fit.slope - 2) < 1e-9 && Math.abs(fit.intercept - 1) < 1e-9 && fit.r2 === 1, "fitLine: exact line");
  ok(P.fitLine([{ t: 1, v: 1 }, { t: 1, v: 2 }]) === null, "fitLine: no line through one time");
  ok(P.fmtMinutes(45) === "45 min" && P.fmtMinutes(100) === "1 h 40 min" && P.fmtMinutes(118) === "2 h" && P.fmtMinutes(400) === "7 h", "fmtMinutes");

  // compressor running and still warming 0.6 °C an hour from 4 °C: 8 °C in about 6.5 h
  const warm = fake(line(4, 0.05, 25));
  const f = P.forecast(warm, warm.length - 1, "vaccine_fridge");
  ok(f.state === "warming" && f.cause === "not_cooling" && f.limit === 8, "running but warming: not keeping up");
  const exact = (8 - warm[warm.length - 1].devices[0].temp_c) / 0.01;
  ok(Math.abs(f.minutes - exact) < 1, "the time to 8 °C follows the line (" + f.minutes.toFixed(1) + " vs " + exact + ")");
  ok(f.early <= f.minutes && f.late >= f.minutes, "the range holds the best guess");
  ok(f.confidence === "high", "a clean straight line gives high confidence");
  ok(/^Estimate: /.test(f.text) && /if nothing changes/.test(f.text) && /Confidence high/.test(f.text), "the sentence says estimate, if nothing changes, and the confidence");
  ok(Math.abs(f.rate - 0.6) < 1e-6 && f.basis.readings === 25 && f.basis.minutes === 120, "rate and what it was built from");

  // a resting fridge always warms a little: its own thermostat will cool it
  ok(P.forecast(fake(line(3, 0.05, 25), { running: false }), 24, "vaccine_fridge").state === "normal", "resting and warming is normal - no estimate");
  // no power: warming until power comes back
  const np = P.forecast(fake(line(3, 0.05, 25), { running: false, powered: false }), 24, "vaccine_fridge");
  ok(np.state === "warming" && np.cause === "no_power", "no power and warming: estimate, cause no power");
  // door open
  ok(P.forecast(fake(line(4, 0.2, 10), { door: true }), 9, "vaccine_fridge").cause === "door_open", "door open is named");
  // stuck thermostat: running and falling near 2 °C
  const fr = P.forecast(fake(line(4, -0.12, 17)), 16, "vaccine_fridge");
  ok(fr.state === "freezing" && fr.limit === 2 && fr.cause === "thermostat", "running and falling near 2 °C: freezing");
  // cooling down from 5 to 3 is the normal cycle, not freezing
  ok(P.forecast(fake(line(5, -0.1, 20)), 19, "vaccine_fridge").state === "normal", "a normal cooling cycle is not a freeze warning");
  // already outside: the alarm speaks, no estimate
  ok(P.forecast(fake(line(7, 0.1, 25)), 24, "vaccine_fridge").state === "out", "already outside: no estimate");
  // too few readings, flat, broken sensor
  ok(P.forecast(fake([4, 4.1]), 1, "vaccine_fridge").state === "normal", "too few readings: no estimate");
  ok(P.forecast(fake(line(4, 0, 25)), 24, "vaccine_fridge").state === "normal", "flat: no estimate");
  ok(P.forecast(fake([4, 4.1, null]), 2, "vaccine_fridge") === null, "no reading: nothing to say");
  ok(P.forecast(fake([4]), 0, "blood_fridge") === null, "no such fridge: nothing to say");
  // turned round: the last readings fall after a repair
  ok(P.forecast(fake(line(5, 0.1, 20).concat([7.2, 7.0, 6.7])), 22, "vaccine_fridge").state === "normal", "a fridge turning round gets no warming estimate");
  // more than a day away: say nothing
  ok(P.forecast(fake(line(3, 0.004, 25)), 24, "vaccine_fridge").state === "normal", "more than a day away: no estimate");
  // noisy readings: lower confidence and a wider range
  const noisy = fake(line(4, 0.05, 25).map((v, i) => +(v + (i % 2 ? 0.35 : -0.35)).toFixed(2)));
  const fn = P.forecast(noisy, 24, "vaccine_fridge");
  ok(fn.state === "warming" && fn.confidence !== "high" && fn.late - fn.early > f.late - f.early, "noisy readings: lower confidence, wider range");

  // the recorded nights
  const kf = NIGHTS.kingfisher, out = kf.findIndex((x) => x.devices[0].temp_c > 8);
  const first = kf.findIndex((_, i) => (P.forecast(kf, i, "vaccine_fridge") || {}).state === "warming");
  ok(first > 0 && kf[out].sim_minute - kf[first].sim_minute >= 120, "Kingfisher: the first estimate comes at least 2 hours before the fridge leaves its range");
  const fk = P.forecast(kf, first, "vaccine_fridge");
  ok(fk.cause === "not_cooling", "Kingfisher: the cause is a compressor running but not cooling");
  const mid = kf.findIndex((x) => x.sim_minute >= 120);
  const fm = P.forecast(kf, mid, "vaccine_fridge"), real = kf[out].sim_minute - kf[mid].sim_minute;
  ok(fm.confidence === "high" && real >= fm.early - 5 && real <= fm.late + 5, "Kingfisher at minute 120: the real crossing falls in the range given");
  ok(NIGHTS.weaverbird.every((_, i) => P.warnings(NIGHTS.weaverbird, i).length === 0), "Weaverbird (a normal night): no estimate ever, no false alarm");
  const hb = NIGHTS.hornbill;
  ok(hb.some((_, i) => (P.forecast(hb, i, "vaccine_fridge") || {}).state === "freezing"), "Hornbill: the stuck thermostat gets a freezing estimate");
  ok(!hb.some((x, i) => x.sim_minute > 250 && x.sim_minute < 480 && P.warnings(hb, i).length), "Hornbill: warming back up after the freeze (compressor resting) is not a warning");
  const fe = NIGHTS["fish-eagle"];
  ok(fe.some((_, i) => (P.forecast(fe, i, "vaccine_fridge") || {}).cause === "no_power"), "Fish Eagle: the power cut gives a no-power estimate");

  // the backtest, measured on all five nights
  const ck = P.checkAll(Object.keys(NIGHTS).map((k) => ({ name: k, frames: NIGHTS[k] })));
  ok(ck.nights === 5 && ck.made > 0 && ck.crossed > 0, "backtest ran on five nights");
  ok(ck.held / ck.crossed >= 0.85, "backtest: at least 85% of estimates held where the fridge really crossed (" + ck.held + " of " + ck.crossed + ")");
  ok(ck.made === ck.crossed + ck.never, "backtest: every estimate is counted once");
  ok(ck.bestLead && ck.bestLead.minutes >= 120, "backtest: the earliest warning is at least two hours ahead");
}

/* ---------- step 5: approvals inbox + SMS (dashboard/js/ops.js) ---------- */
{
  global.window.CGPredict = P;
  const O = require("../dashboard/js/ops.js");
  const I = require("../dashboard/js/i18n.js");
  const dicts = {};
  ["sn", "nd"].forEach((l) => { dicts[l] = I.compile(JSON.parse(fs.readFileSync(path.join(ROOT, "i18n", l + ".json"), "utf8")), l); });
  const trf = (l) => (s) => I.tr(dicts[l], s);

  // SMS size
  ok(O.segments("a".repeat(160)).segments === 1 && O.segments("a".repeat(161)).segments === 2 && O.segments("a".repeat(306)).segments === 2 && O.segments("a".repeat(307)).segments === 3, "SMS: 160 characters in one, then 153 a part");
  ok(O.segments("€".repeat(80)).chars === 160 && O.segments("€".repeat(81)).segments === 2, "SMS: the GSM extension characters count twice");
  const u = O.segments("ŋ" + "a".repeat(70));
  ok(u.encoding === "UCS-2" && u.segments === 2 && O.segments("ŋ".repeat(70)).segments === 1, "SMS: a character outside GSM makes it UCS-2 (70 a message, 67 a part)");
  ok(O.plain("6.2 °C now, safe 2-8 °C") === "6.2C now, safe 2-8C" && O.segments(O.plain("8 °C – ok")).encoding === "GSM-7", "SMS: °C and fancy dashes become plain GSM text");

  // the nurse's texts on the full night, in all three languages
  const hb = NIGHTS.hornbill, evs = C.eventsUpTo(hb, hb.length - 1), name = hb[0].clinic.name;
  const want = evs.filter((e) => e.kind === "alarm" || e.kind === "escalate").length;
  const en = O.nurseTexts(evs, name, "en", null), sn = O.nurseTexts(evs, name, "sn", trf("sn")), nd = O.nurseTexts(evs, name, "nd", trf("nd"));
  ok(want > 5 && en.length === want && sn.length === want && nd.length === want, "one text for each alarm and each time one got worse (" + want + ")");
  ok(en.every((m) => /^Clinic Guardian - Hornbill Health Post \d\d:\d\d\n(ACT NOW|CHECK|STILL NOT FIXED): .+\n\(Simulated alert\)$/.test(m.body)), "English texts: clinic, time, what to do, and marked simulated");
  ok(en.filter((m) => m.severity === "CRITICAL" && m.kind === "alarm").every((m) => /\nACT NOW: /.test(m.body)), "a critical alarm says ACT NOW");
  ok(en.filter((m) => m.kind === "escalate").every((m) => /\nSTILL NOT FIXED: /.test(m.body)), "an alarm that got worse says STILL NOT FIXED");
  ok(sn.every((m) => /\n\(Yambiro yekuedza\)$/.test(m.body) && !/\n(ACT NOW|CHECK|STILL NOT FIXED):/.test(m.body)), "Shona texts: every line in Shona, still marked simulated");
  ok(sn.every((m, i) => m.body !== en[i].body) && nd.every((m, i) => m.body !== en[i].body && m.body !== sn[i].body), "each language gives its own text");
  ok(nd.every((m) => /\n\(Isexwayiso sokulingisa\)$/.test(m.body)), "isiNdebele texts marked simulated");
  ok([en, sn, nd].every((l) => l.every((m) => m.encoding === "GSM-7" && m.segments <= 2)), "every text stays in plain GSM and at most two SMS");
  ok(en.every((m) => m.to === "nurse" && m.role === "Nurse on duty"), "texts go to the nurse on duty (a role, no number)");

  // the phone signal and the queue
  const msgs = [{ id: "a", minute: 10, segments: 1 }, { id: "b", minute: 50, segments: 2 }, { id: "c", minute: 90, segments: 1 }];
  let gaps = O.setSignal([], false, 40);
  ok(!O.signalOn(gaps) && gaps.length === 1 && gaps[0].to === null, "signal off opens a gap");
  let d = O.deliver(msgs, gaps, 95);
  ok(d[0].status === "sent" && d[1].status === "waiting" && d[2].status === "waiting", "with no signal, new texts wait in the queue");
  gaps = O.setSignal(gaps, true, 100);
  d = O.deliver(msgs, gaps, 120);
  ok(O.signalOn(gaps) && d[1].status === "sent_late" && d[1].late === 50 && d[2].late === 10 && d[2].sentAt === 100, "signal back: the queue goes out, each text says how late");
  ok(O.deliver(msgs, gaps, 60).length === 2 && O.deliver(msgs, gaps, 60)[1].status === "waiting", "rewound to before the signal came back: still waiting");
  const sm = O.summary(d);
  ok(sm.sent === 3 && sm.waiting === 0 && sm.late === 2 && sm.worstLate === 50 && sm.segments === 4, "the summary counts texts, SMS parts and the worst delay");
  ok(O.setSignal(O.setSignal([], false, 30), true, 30).length === 0, "off and on in the same minute leaves no gap");

  // the approvals inbox, on every recorded night
  const props = {};
  Object.keys(NIGHTS).forEach((k) => {
    const fr = NIGHTS[k];
    props[k] = {};
    fr.forEach((st, i) => {
      const fc = ["vaccine_fridge", "blood_fridge"].map((id) => P.forecast(fr, i, id)).filter(Boolean);
      O.proposals(st, fc).forEach((p) => { if (!props[k][p.id]) props[k][p.id] = { p, at: st.sim_minute }; });
    });
  });
  const all = [].concat(...Object.keys(props).map((k) => Object.values(props[k]).map((x) => x.p)));
  ok(Object.keys(props.weaverbird).length === 0, "a normal night: the guardian asks no one for anything");
  ok(all.length > 10 && all.every((p) => O.ROLES[p.to] === p.role && / Approved by the nurse on duty\. \(SIMULATED\)$/.test(p.body)), "every suggestion names a role and says it is simulated and approved by a person");
  ok(all.every((p) => !/\+?\d{3}[\s-]?\d{3}[\s-]?\d{3,}/.test(p.body)), "no phone numbers anywhere (all roles are fictional)");
  ok(all.every((p) => p.encoding === "GSM-7" && p.segments <= 3), "suggested messages stay in plain GSM, three SMS at most");
  ok(props.kingfisher["vaccine_fridge:fix"] && props.kingfisher["vaccine_fridge:fix"].p.to === "tech", "Kingfisher: call the fridge technician for the fridge that won't cool");
  const kf = NIGHTS.kingfisher, cf = kf.find((x) => (x.alarms || []).some((a) => a.code === "COOLING_FAULT"));
  ok(props.kingfisher["vaccine_fridge:fix"].at <= cf.sim_minute, "the suggestion comes no later than the alarm (at minute " + props.kingfisher["vaccine_fridge:fix"].at + ", alarm at " + cf.sim_minute + ")");
  const ox = props.hornbill["order:Oxytocin"];
  const oxSt = NIGHTS.hornbill.find((x) => x.sim_minute === ox.at), oxM = oxSt.medicine.find((m) => m.name === "Oxytocin");
  ok(ox && ox.p.to === "stores" && ox.p.body.includes("please send " + (oxM.full_at - oxM.stock) + " doses of Oxytocin"), "Hornbill: order oxytocin back up to its full level (" + (oxM.full_at - oxM.stock) + " doses)");
  ok(props.hornbill["medicine:suspect"] && /lot AMX27X1 \(pack code 9731970\)/.test(props.hornbill["medicine:suspect"].p.body), "Hornbill: the suspect pack report names the lot and pack code from the scan");
  ok(props.hornbill["medicine:freeze"] && /Penta vaccine, HepB vaccine may have frozen/.test(props.hornbill["medicine:freeze"].p.body), "Hornbill: the immunisation officer hears which vaccines may have frozen");
  ok(props.sunbird["oxygen:fix"] && props.sunbird["oxygen:fix"].p.to === "o2" && props.sunbird["blood_fridge:fix"], "Sunbird: oxygen technician and the broken thermometer");
  ok(props["fish-eagle"]["power:dho"] && /running on battery \(\d+%/.test(props["fish-eagle"]["power:dho"].p.body), "Fish Eagle: the district hears about the power cut, with the battery level");
  ok(Object.keys(NIGHTS).every((k) => NIGHTS[k].every((st) => { const ids = O.proposals(st, []).map((p) => p.id); return ids.length === new Set(ids).size; })), "one suggestion per problem at any moment");
  const ps = O.proposals(NIGHTS.hornbill.find((x) => x.sim_minute === props.hornbill["medicine:freeze"].at), []);
  ok(ps.findIndex((p) => p.severity !== "CRITICAL") < 0 || ps.slice(0, ps.findIndex((p) => p.severity !== "CRITICAL")).every((p) => p.severity === "CRITICAL") && ps.slice(ps.findIndex((p) => p.severity !== "CRITICAL")).every((p) => p.severity !== "CRITICAL"), "the most urgent come first");

  // deciding
  const st = NIGHTS.kingfisher[C.frameIndexAt(NIGHTS.kingfisher, 150)];
  const p0 = O.proposals(st, []);
  let dec = O.decide({}, p0[0], "approved", 150, st.clock);
  let box = O.inbox(p0, dec);
  ok(box.waiting.length === p0.length - 1 && box.done.length === 1 && box.done[0].state === "approved", "approve: it leaves the waiting list and shows as decided");
  const out = O.approvedTexts(dec);
  ok(out.length === 1 && out[0].to === p0[0].to && out[0].body === p0[0].body && out[0].minute === 150, "an approved suggestion becomes one text to that person, at that minute");
  dec = O.decide(dec, p0[0], "dismissed", 160, "x");
  ok(O.approvedTexts(dec).length === 0 && O.inbox(p0, dec).done[0].state === "dismissed", "dismiss: nothing is sent");
}

console.log("Layer 4 tests\n" + checks + " checks, " + fails + " failures");
process.exit(fails ? 1 : 0);
