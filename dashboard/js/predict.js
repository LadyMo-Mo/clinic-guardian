/*
 * Clinic Guardian dashboard - fridge failure prediction (pure logic, no DOM).
 *
 * Reads the fridge temperatures the guardian already reports and estimates
 * how long a fridge has before it leaves its safe range. It is an ESTIMATE
 * from a straight-line fit, not a promise, and it says so everywhere.
 *
 * The idea in one breath: a fridge that is resting (compressor off, power on)
 * always warms a little; its own thermostat will start cooling again, so that
 * is normal. A fridge whose compressor is RUNNING and is still warming is not
 * keeping up (gas leak, open door, dirty coil). A fridge with NO POWER warms
 * until power comes back. A fridge whose compressor runs non-stop and keeps
 * falling towards 2 °C is heading for freezing (stuck thermostat).
 * For those three cases we fit a line to the latest stretch of readings and
 * work out when it crosses the safe limit, with a range from the fit's own
 * uncertainty.
 *
 * Shared by the browser (window.CGPredict) and the tests (node: require()).
 * All clinic data is SIMULATED.
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  var WINDOW_MIN = 120;      /* look back at most two hours */
  var MIN_POINTS = 4;        /* need at least this many readings */
  var MIN_SPAN = 15;         /* covering at least this many minutes */
  var MIN_SLOPE = 0.003;     /* °C per minute (0.18 °C an hour) */
  var HORIZON = 24 * 60;     /* say nothing past a day ahead */
  var FREEZE_BAND = 0.6;     /* only warn of freezing within 0.6 °C of the low limit
                              * (a normal cycle bottoms out about 1 °C above it) */
  var MODEL_EARLY = 0.85;    /* a straight line is a simple model: keep the range */
  var MODEL_LATE = 1.25;     /* at least this wide around the best guess */

  function devOf(st, id) {
    var d = (st && st.devices) || [];
    for (var k = 0; k < d.length; k++) if (d[k].id === id) return d[k];
    return null;
  }

  /* What the fridge is doing at one reading. */
  function modeOf(d) {
    if (!d || !d.sensor_ok || d.temp_c === null || d.temp_c === undefined) return null;
    if (!d.powered) return "nopower";
    return d.running ? "cooling" : "resting";
  }

  /* Least squares line through points [{t, v}]: slope, intercept, r2 and the
   * standard error of the slope. */
  function fitLine(pts) {
    var n = pts.length, sx = 0, sy = 0;
    pts.forEach(function (p) { sx += p.t; sy += p.v; });
    var mx = sx / n, my = sy / n, sxx = 0, sxy = 0, syy = 0;
    pts.forEach(function (p) { var dx = p.t - mx, dy = p.v - my; sxx += dx * dx; sxy += dx * dy; syy += dy * dy; });
    if (sxx === 0) return null;
    var b = sxy / sxx, a = my - b * mx, sse = 0;
    pts.forEach(function (p) { var e = p.v - (a + b * p.t); sse += e * e; });
    var r2 = syy > 0 ? Math.max(0, 1 - sse / syy) : 1;
    var se = n > 2 ? Math.sqrt(sse / (n - 2) / sxx) : Infinity;
    return { slope: b, intercept: a, r2: r2, se: se, n: n };
  }

  function confidenceOf(fit, span) {
    if (fit.r2 >= 0.9 && fit.n >= 8 && span >= 40) return "high";
    if (fit.r2 >= 0.7 && fit.n >= 5 && span >= 20) return "medium";
    return "low";
  }

  /* Minutes as words: "about 2 h 40 min". */
  function fmtMinutes(m) {
    m = Math.max(0, Math.round(m));
    if (m < 60) return m + " min";
    var h = Math.floor(m / 60), r = m % 60;
    if (h >= 6) return (r >= 30 ? h + 1 : h) + " h";
    r = Math.round(r / 5) * 5;
    if (r === 60) { h++; r = 0; }
    return h + " h" + (r ? " " + r + " min" : "");
  }

  /*
   * Forecast for one fridge at frame index i.
   * Returns null when there is nothing to estimate (no such fridge, no
   * reading), or an object:
   *   state: "normal"   resting or cooling as it should - no estimate
   *          "out"      already outside the safe range (the alarm speaks)
   *          "warming"  will pass the high limit if nothing changes
   *          "freezing" will pass the low limit if nothing changes
   *   limit, minutes (best estimate), early/late (range), confidence
   *   (high|medium|low), cause (no_power|not_cooling|door_open|thermostat),
   *   rate (°C per hour), basis (readings and minutes used), text.
   */
  function forecast(frames, i, id) {
    if (!frames || i < 0 || i >= frames.length) return null;
    var cur = devOf(frames[i], id);
    if (!cur || cur.temp_c === null || cur.temp_c === undefined || !cur.sensor_ok) return null;
    var base = { id: id, label: cur.label, temp: cur.temp_c, lo: cur.safe_lo, hi: cur.safe_hi, at: frames[i].sim_minute };
    if (cur.temp_c > cur.safe_hi || cur.temp_c < cur.safe_lo) return extend(base, { state: "out" });

    var mode = modeOf(cur), t0 = frames[i].sim_minute, pts = [], door = !!cur.door_open;
    for (var k = i; k >= 0; k--) {
      var d = devOf(frames[k], id), t = frames[k].sim_minute;
      if (t0 - t > WINDOW_MIN) break;
      if (modeOf(d) !== mode) break;
      pts.unshift({ t: t - t0, v: d.temp_c });
    }
    var span = pts.length ? -pts[0].t : 0;
    if (mode === "resting" || pts.length < MIN_POINTS || span < MIN_SPAN) return extend(base, { state: "normal" });
    var fit = fitLine(pts);
    if (!fit) return extend(base, { state: "normal" });
    var now = fit.intercept;   /* the line's value at t = 0 */
    /* the last few readings must still go the same way (a repair or a closed
     * door turns a fridge round faster than a two-hour line notices) */
    var recent = pts.length >= 3 ? pts[pts.length - 1].v - pts[pts.length - 3].v : 0;
    var warming = fit.slope > MIN_SLOPE && recent > 0, falling = fit.slope < -MIN_SLOPE && recent < 0;
    var limit, state, cause;
    if (warming) {
      state = "warming"; limit = cur.safe_hi;
      cause = mode === "nopower" ? "no_power" : door ? "door_open" : "not_cooling";
    } else if (falling && mode === "cooling" && cur.temp_c < cur.safe_lo + FREEZE_BAND) {
      state = "freezing"; limit = cur.safe_lo; cause = "thermostat";
    } else {
      return extend(base, { state: "normal" });
    }
    var minutes = (limit - Math.max(Math.min(now, cur.safe_hi), cur.safe_lo)) / fit.slope;
    if (minutes < 0) minutes = 0;
    if (minutes > HORIZON) return extend(base, { state: "normal" });
    /* range from the slope's own uncertainty (about 95%) */
    var sFast = Math.abs(fit.slope) + 2 * fit.se, sSlow = Math.abs(fit.slope) - 2 * fit.se;
    var dist = Math.abs(limit - now);
    var early = Math.min(dist / sFast, minutes * MODEL_EARLY), late = sSlow > 0 ? Math.max(dist / sSlow, minutes * MODEL_LATE) : Infinity;
    if (late > HORIZON) late = Infinity;
    var conf = confidenceOf(fit, span);
    if (late === Infinity && conf === "high") conf = "medium";
    var out = extend(base, {
      state: state, limit: limit, cause: cause, confidence: conf,
      minutes: minutes, early: Math.min(early, minutes), late: Math.max(late, minutes),
      rate: fit.slope * 60, r2: fit.r2, basis: { readings: fit.n, minutes: Math.round(span) }
    });
    out.text = sentence(out);
    return out;
  }

  function extend(a, b) { var o = {}; Object.keys(a).forEach(function (k) { o[k] = a[k]; }); Object.keys(b).forEach(function (k) { o[k] = b[k]; }); return o; }

  var CAUSE_WORDS = {
    no_power: "no power to the fridge",
    not_cooling: "compressor running but not cooling",
    door_open: "door open",
    thermostat: "compressor will not stop"
  };

  function rangeText(f) {
    if (f.late === Infinity) return "at least " + fmtMinutes(f.early);
    if (fmtMinutes(f.early) === fmtMinutes(f.late)) return "";
    return fmtMinutes(f.early) + " to " + fmtMinutes(f.late);
  }

  /* The one sentence the screens and Zee use. */
  function sentence(f) {
    if (!f || (f.state !== "warming" && f.state !== "freezing")) return "";
    var what = f.state === "warming" ? "pass " + f.limit + " °C" : "fall below " + f.limit + " °C";
    var r = rangeText(f);
    return "Estimate: the " + String(f.label).toLowerCase() + " may " + what + " in about " + fmtMinutes(f.minutes) +
      (r ? " (" + r + ")" : "") + " if nothing changes - " + CAUSE_WORDS[f.cause] + ". Confidence " + f.confidence + ".";
  }

  /* All fridges in a status. */
  function fridgeIds(st) {
    return ((st && st.devices) || []).filter(function (d) { return /fridge/.test(d.id); }).map(function (d) { return d.id; });
  }

  /* The fridge forecasts that need the nurse (warming or freezing), soonest first. */
  function warnings(frames, i) {
    if (!frames || !frames[i]) return [];
    return fridgeIds(frames[i]).map(function (id) { return forecast(frames, i, id); })
      .filter(function (f) { return f && (f.state === "warming" || f.state === "freezing"); })
      .sort(function (a, b) { return a.minutes - b.minutes; });
  }

  /*
   * Check the estimates against what really happened next in a recorded
   * night: for every reading where we gave an estimate, did the fridge
   * really leave its range, and inside the range we gave? This is the
   * number the screen shows ("x of y estimates held"), measured on the
   * simulated nights, never typed in.
   */
  function backtest(frames, id) {
    var made = 0, held = 0, early = 0, late = 0, never = 0, firstWarn = null, lead = null, episode = null;
    for (var i = 0; i < frames.length; i++) {
      var f = forecast(frames, i, id);
      if (!f || (f.state !== "warming" && f.state !== "freezing")) { episode = null; continue; }
      if (episode === null) episode = frames[i].sim_minute;
      /* when did it really cross? */
      var real = null, prev = { t: frames[i].sim_minute, v: f.temp };
      for (var k = i + 1; k < frames.length; k++) {
        var d = devOf(frames[k], id);
        if (!d || d.temp_c === null || !d.sensor_ok) continue;
        var t = frames[k].sim_minute;
        /* turned round (door closed, power back, repaired): things changed */
        if ((f.state === "warming" && d.temp_c < f.temp - 0.5) || (f.state === "freezing" && d.temp_c > f.temp + 0.5)) break;
        if ((f.state === "warming" && d.temp_c > f.limit) || (f.state === "freezing" && d.temp_c < f.limit)) {
          /* between two readings: take the straight line between them */
          var share = (f.limit - prev.v) / (d.temp_c - prev.v);
          real = prev.t + Math.max(0, Math.min(1, share)) * (t - prev.t) - frames[i].sim_minute;
          break;
        }
        prev = { t: t, v: d.temp_c };
      }
      made++;
      if (firstWarn === null) firstWarn = frames[i].sim_minute;
      if (real === null) { never++; continue; }
      var l = frames[i].sim_minute + real - episode;   /* warned this long before it left its range */
      if (lead === null || l > lead) lead = l;
      if (real < f.early) early++;
      else if (real > f.late) late++;
      else held++;
    }
    return { made: made, held: held, tooEarly: early, tooLate: late, never: never, firstWarn: firstWarn, lead: lead };
  }

  /* The backtest over many recorded nights, added up. runs = [{name, frames}] */
  function checkAll(runs) {
    var t = { nights: 0, made: 0, held: 0, crossed: 0, never: 0, bestLead: null };
    (runs || []).forEach(function (r) {
      if (!r.frames || !r.frames.length) return;
      t.nights++;
      fridgeIds(r.frames[0]).forEach(function (id) {
        var b = backtest(r.frames, id);
        t.made += b.made; t.held += b.held; t.never += b.never;
        t.crossed += b.held + b.tooEarly + b.tooLate;
        if (b.lead !== null && (!t.bestLead || b.lead > t.bestLead.minutes))
          t.bestLead = { minutes: b.lead, night: r.name, fridge: r.frames[0].devices.filter(function (d) { return d.id === id; })[0].label };
      });
    });
    return t;
  }

  var api = { checkAll: checkAll, forecast: forecast, warnings: warnings, backtest: backtest, fitLine: fitLine,
              fmtMinutes: fmtMinutes, sentence: sentence, rangeText: rangeText, CAUSE_WORDS: CAUSE_WORDS };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGPredict = api;
})(this);
