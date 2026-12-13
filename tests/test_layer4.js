/*
 * Layer 4 tests (node, no browser): the pure logic behind
 *   step 4 - fridge failure prediction (dashboard/js/predict.js)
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

console.log("Layer 4 tests\n" + checks + " checks, " + fails + " failures");
process.exit(fails ? 1 : 0);
