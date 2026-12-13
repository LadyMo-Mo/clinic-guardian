/* Zee - the Zeesoo assistant inside Clinic Guardian.
 *
 * Two things:
 *   Take the tour - Zee walks through the recorded night step by step,
 *     moves the replay to each moment and lights up the part of the screen
 *     it is talking about.
 *   Ask Zee - answers questions ONLY from the live system state: readings,
 *     safe ranges, alarms, power, stock and the measured results. It never
 *     gives a diagnosis or treatment advice; for anything outside the system
 *     it says "please ask a clinician".
 *
 * Fully rules-based: no model, no API key, nothing leaves the browser.
 * Every line Zee says is one line of text, so the language switch can
 * translate it from i18n/sn.json and i18n/nd.json (the lines with {n} or {x}
 * are patterns there). Zee speaks with the browser's own voice when the
 * device has one for the language, and says plainly when it doesn't.
 *
 *   CGZee.answer(question, ctx)  -> { kind, lines: [{t, h?}] }   (tested in node)
 *   CGZee.tour(ctx)              -> [{ id, title, lines, go: {view, t, proofTab, day}, hi }]
 *   CGZee.mount(hooks)           -> wires the panel (hooks from app.js)
 *
 * ctx = { status, events, frames, audit, restart, proof, proofRec, district,
 *         forecasts (CGPredict.forecast for each fridge now), forecastCheck }
 *
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  var NAMES = { oxygen: "Oxygen", incubator: "Incubator", vaccine_fridge: "Vaccine fridge", blood_fridge: "Blood fridge",
    delivery_lights: "Delivery lights", sterilizer: "Sterilizer", office: "Office computer", cooling: "Fans", guardian: "Clinic Guardian" };
  var DEVICES = ["vaccine_fridge", "blood_fridge", "incubator", "oxygen"];
  var CLINICIAN = "Please ask a clinician.";

  var QUICK = ["Why is the vaccine fridge red?", "How long has the vaccine fridge got?", "What is Guardian protecting?", "Is the power on?",
    "What needs me right now?", "What happened tonight?", "Did the Night Audit pass?"];

  // "how long has the fridge got?" - the fridge forecast (an estimate)
  var FORECAST = ["how long", "when will", "will it fail", "going to fail", "fail", "forecast", "predict", "estimate", "time left",
    "kusvika rinhi", "nguva yakasara", "kuze kube nini", "isikhathi esisele"];
  var FRIDGE_WORDS = ["fridge", "firiji", "ifriji", "vaccine", "blood", "cold chain", "jekiseni", "ropa", "igazi"];

  function L(t, h) { return h ? { t: t, h: true } : { t: t }; }
  function I(t) { return { t: t, i: true }; }   // an item in a short list: shown side by side
  function f1(x) { return (Math.round(x * 10) / 10).toFixed(1); }
  function clock(ctx, minute) {
    var sod = ctx.start_of_day || (ctx.status && ctx.status.start_of_day) || 0;
    var m = ((sod + minute) % 1440 + 1440) % 1440;
    var h = Math.floor(m / 60), mm = m % 60;
    return (h < 10 ? "0" : "") + h + ":" + (mm < 10 ? "0" : "") + mm;
  }
  function norm(q) {
    return String(q || "").toLowerCase().replace(/[’']/g, "'").replace(/[^a-z0-9%'\s-]/g, " ").replace(/\s+/g, " ").trim();
  }
  function has(q, words) { return words.some(function (w) { return q.indexOf(w) >= 0; }); }
  function protectedLoad(l) { return l.tier === "life-support" || l.tier === "cold-chain"; }

  /* ---------------- what the question is about ---------------- */

  // anything that asks for a diagnosis, a dose or a treatment
  // (short words carry spaces, so "still" is not "ill" and "crash" is not "rash")
  var MEDICAL = ["diagnos", " dose", "dosage", " mg ", "treat", "symptom", "fever", " rash", "cough", " pain", "sick", " ill ",
    "infection", "prescri", "antibiotic", "what medicine should", "which medicine should", "should i give", "can i give", "how much should",
    "is it safe to give", "side effect", "pregnan", "convuls", "breathing problem", "not breathing", "diarrh", "malaria", " hiv ",
    "mushonga upi", "ndipe", "chirwere", "kurapa", "ufuza", "imithi bani", "ukwelapha", "umkhuhlane"];
  var TOPICS = [
    ["vaccine_fridge", ["vaccine", "jekiseni", "migomo", "mjovo"]],
    ["blood_fridge", ["blood", "ropa", "igazi"]],
    ["incubator", ["incubator", "baby", "newborn", "mwana", "usana"]],
    ["oxygen", ["oxygen", "o2", "okisijeni", "i-oxygen", "purity", "concentrator"]],
    ["fridge", ["fridge", "firiji", "ifriji", "cold chain", "temperature", "thermometer"]],
    ["protect", ["protect", "keeping on", "kept on", "priority", "life-critical", "life critical", "dzivirira", "ivikel"]],
    ["power", ["power", "grid", "mains", "battery", "solar", "electric", "magetsi", "amandla", "ugesi", "bhatiri", "ibhetri", "surge"]],
    ["audit", ["audit", "self-test", "self test", "test pass", "tests pass", "night audit", "ongororo", "ukuhlolwa"]],
    ["crash", ["crash", "killed", "kill", "restart", "alarm service"]],
    ["medicine", ["medicine", "stock", "pack", "expire", "expiry", "oxytocin", "amoxicillin", "mishonga", "imithi", "fake", "falsified"]],
    ["tonight", ["tonight", "happened", "events", "history", "so far", "chaitika", "kwenzakal", "husiku", "ebusuku"]],
    ["needs", ["chinondida", "edinga mina", "needs me", "need me", "what's wrong", "whats wrong", "what is wrong", "problem", "alarm", "alert", " red ", "tsvuku", "ibomvu", "urgent", "risk", "attention", "right now"]],
    ["proof", ["proof", "record", "tamper", "seal", "qr", "humbowo", "ubufakazi"]],
    ["who", ["who are you", "what are you", "what is zee", "who is zee", "what can you do", "help"]]
  ];
  function topicOf(q) {
    for (var i = 0; i < TOPICS.length; i++) if (has(q, TOPICS[i][1])) return TOPICS[i][0];
    return "";
  }

  /* ---------------- answers, built only from the state ---------------- */

  function dev(st, id) { return (st.devices || []).filter(function (d) { return d.id === id; })[0] || null; }
  function alarmsFor(st, src) { return (st.alarms || []).filter(function (a) { return a.source === src; }); }
  function lifeline(st, key) { return (st.lifelines || []).filter(function (l) { return l.key === key; })[0] || null; }
  function worst(alarms) {
    var rank = { CRITICAL: 3, WARNING: 2, INFO: 1 };
    return alarms.slice().sort(function (a, b) { return (rank[b.severity] || 0) - (rank[a.severity] || 0) || a.since_minute - b.since_minute; })[0] || null;
  }
  function levelLine(level) {
    return level === "red" ? "Status: act now" : level === "amber" ? "Status: check" : "Status: safe";
  }

  function deviceAnswer(st, id, ctx, q) {
    var d = dev(st, id), out = [L(NAMES[id], true)];
    if (!d) { out.push(L("Guardian has no reading for this right now.")); return out; }
    var al = alarmsFor(st, id), w = worst(al);
    var lvl = w ? (w.severity === "CRITICAL" ? "red" : "amber") : "green";
    out.push(L(levelLine(lvl)));
    if (d.sensor_ok === false) out.push(L("Thermometer not working - no reading."));
    else if (id === "oxygen") {
      if (d.o2_purity !== null && d.o2_purity !== undefined) out.push(L("Purity now: " + Math.round(d.o2_purity) + "%"));
      if (d.safe_lo !== undefined && d.safe_lo !== null) out.push(L("Safe: " + Math.round(d.safe_lo) + "% or more"));
      if (d.flow_lpm !== undefined && d.flow_lpm !== null) out.push(L("Flow: " + f1(d.flow_lpm) + " L/min"));
    } else if (d.temp_c !== null && d.temp_c !== undefined) {
      out.push(L("Reading now: " + f1(d.temp_c) + " °C"));
      out.push(L("Safe range: " + fmtRange(d.safe_lo) + "-" + fmtRange(d.safe_hi) + " °C"));
    }
    if (!d.powered) out.push(L("It has no power right now."));
    if (d.door_open) out.push(L("The door is open."));
    if (w) {
      var since = st.sim_minute - w.since_minute;
      out.push(L("Since " + clock(ctx, w.since_minute) + " (" + since + " min)"));
      out.push(L("What Guardian says to do:", true));
      out.push(L(w.message));
    } else if (q && /\bred\b|\bwrong\b|\bamber\b/.test(q)) {
      out.push(L("No alarm for it at " + st.clock + "."));
    }
    if (id === "vaccine_fridge" || id === "blood_fridge") {
      var med = alarmsFor(st, "medicine").filter(function (a) { return a.code === "FREEZE_EXPOSED" || a.code === "HEAT_EXPOSED"; })[0];
      if (med) out.push(L(med.message));
    }
    return out;
  }
  function fmtRange(x) { return Math.round(x) === x ? String(x) : f1(x); }

  function powerAnswer(st, ctx) {
    var p = st.power || {}, out = [L("Power", true)];
    var ll = lifeline(st, "power");
    if (ll) out.push(L(levelLine(ll.level)));
    var onGrid = p.source === "grid";
    out.push(L(onGrid ? "Mains power is on." : p.isolated ? "Mains cut off to protect the machines - running on battery." : "Mains power is off - running on battery"));
    out.push(L("Battery: " + Math.round((p.battery_soc || 0) * 100) + "%"));
    if (!onGrid && p.runtime_h) out.push(L("At this load the battery lasts about " + f1(p.runtime_h) + " hours."));
    if (p.solar_w > 1) out.push(L("Solar now: " + Math.round(p.solar_w) + " W"));
    var cut = (st.loads || []).filter(function (l) { return !l.on && NAMES[l.id]; });
    if (cut.length) { out.push(L("Cut by triage:", true)); cut.forEach(function (l) { out.push(I(NAMES[l.id])); }); }
    var g = alarmsFor(st, "power").filter(function (a) { return a.code === "GRID_LOST" || a.code === "SURGE"; })[0];
    if (g) out.push(L("Since " + clock(ctx, g.since_minute) + " (" + (st.sim_minute - g.since_minute) + " min)"));
    return out;
  }

  function protectAnswer(st) {
    var p = st.power || {}, prot = (st.loads || []).filter(function (l) { return l.on && protectedLoad(l) && l.id !== "guardian"; });
    var out = [L("What Guardian protects", true)];
    if (p.source === "grid") out.push(L("Mains power is on. If it fails, Guardian keeps these on first:"));
    else out.push(L("Guardian is protecting " + prot.length + " life-critical machine" + (prot.length === 1 ? "" : "s")));
    var list = p.source === "grid" ? (st.loads || []).filter(function (l) { return protectedLoad(l) && l.id !== "guardian"; }) : prot;
    list.forEach(function (l) { out.push(I(NAMES[l.id] || l.id)); });
    if (p.source !== "grid" && p.runtime_h) out.push(L("At this load the battery lasts about " + f1(p.runtime_h) + " hours."));
    return out;
  }

  function needsAnswer(st) {
    var bad = (st.lifelines || []).filter(function (l) { return l.level !== "green"; });
    var out = [L("Right now", true)];
    if (!bad.length) { out.push(L("All lifelines safe")); out.push(L("Nothing needs you at " + st.clock + ".")); return out; }
    out.push(L(bad.length + " of 4 lifelines need you"));
    bad.sort(function (a, b) { return (b.level === "red") - (a.level === "red"); }).forEach(function (l) {
      out.push(L((l.level === "red" ? "Act now: " : "Check: ") + l.message));
    });
    return out;
  }

  function tonightAnswer(st, ctx) {
    var ev = (ctx.events || st.events || []).filter(function (e) { return e.kind !== "clear"; }).slice(-5).reverse();
    var out = [L("Tonight", true)];
    if (!ev.length) { out.push(L("Nothing has happened yet tonight.")); return out; }
    ev.forEach(function (e) {
      var t = String(e.text || "");
      if (t.indexOf(e.clock + " - ") === 0) t = t.slice(e.clock.length + 3);   // the story lines start with their own time
      out.push({ t: t, c: e.clock });
    });
    return out;
  }

  function auditAnswer(ctx) {
    var A = ctx.audit, out = [L("Night Audit", true)];
    if (!A) { out.push(L("No Night Audit results yet.")); return out; }
    var h = harare(A.timestamp_utc);
    out.push(L(h + " - " + A.passed + " of " + A.total + " self-tests passed, " + A.alarms_lost + " alarm" + (A.alarms_lost === 1 ? "" : "s") + " lost"));
    (A.tests || []).filter(function (t) { return t.status !== "pass"; }).forEach(function (t) {
      out.push(L((t.status === "fail" ? "Failed: " : "Not run: ") + t.name));
      out.push(L(t.result));
    });
    out.push(L("Measured on " + A.measured_on));
    return out;
  }
  function harare(iso) {
    var d = new Date(Date.parse(iso) + 2 * 3600 * 1000);
    if (isNaN(d.getTime())) return "--:--";
    var h = d.getUTCHours(), m = d.getUTCMinutes();
    return (h < 10 ? "0" : "") + h + ":" + (m < 10 ? "0" : "") + m;
  }

  function crashAnswer(st, ctx) {
    var a = st.alarm_service || {}, R = ctx.restart, out = [L("Alarm service", true)];
    out.push(L(a.alive ? "The alarm service is running (process " + a.pid + ")." : "The alarm service is down - Guardian is restarting it."));
    if (a.restarts) out.push(L("Restarted " + a.restarts + " time" + (a.restarts === 1 ? "" : "s") + " tonight, last in " + f1(a.last_restart_ms) + " ms."));
    if (R) out.push(L("Kill test: killed " + R.rounds + " times, " + R.alarms_lost + " alarms lost."));
    return out;
  }

  function medicineAnswer(st) {
    var out = [L("Medicine", true)], ll = lifeline(st, "medicine");
    if (ll) { out.push(L(levelLine(ll.level))); out.push(L(ll.message)); }
    alarmsFor(st, "medicine").forEach(function (a) { if (!ll || a.message !== ll.message) out.push(L(a.message)); });
    var low = (st.medicine || []).filter(function (m) { return m.stock <= m.reorder_at; });
    low.forEach(function (m) { out.push(L(m.name + ": " + m.stock + " " + m.unit + " left")); });
    return out;
  }

  function fmtMin(m) {
    m = Math.max(0, Math.round(m));
    if (m < 60) return m + " min";
    var h = Math.floor(m / 60), r = Math.round((m % 60) / 5) * 5;
    if (r === 60) { h++; r = 0; }
    return h + " h" + (r ? " " + r + " min" : "");
  }
  function forecastAnswer(ctx) {
    var out = [L("Fridge forecast", true)], fs = ctx.forecasts || [];
    if (!fs.length) { out.push(L("I have no fridge readings to estimate from right now.")); return out; }
    fs.forEach(function (f) {
      if (f.state === "warming" || f.state === "freezing") {
        out.push(L(f.label + (f.state === "warming" ? ": may pass " : ": may fall below ") + f.limit + " °C in about " + fmtMin(f.minutes)));
        if (isFinite(f.late) && fmtMin(f.early) !== fmtMin(f.late)) out.push(L("Range: " + fmtMin(f.early) + " to " + fmtMin(f.late)));
        out.push(L("Why it is changing:", true));
        out.push(L(({ no_power: "no power to the fridge", not_cooling: "compressor running but not cooling",
          door_open: "door open", thermostat: "compressor will not stop" })[f.cause]));
        out.push(L("Confidence " + f.confidence));
      } else if (f.state === "out") out.push(L(f.label + ": already outside its safe range - see the alarm"));
      else out.push(L(f.label + ": holding steady, no estimate needed"));
    });
    out.push(L("This is an estimate from a straight line, if nothing changes - not a promise."));
    var ck = ctx.forecastCheck;
    if (ck && ck.crossed) out.push(L("On the recorded nights " + ck.held + " of " + ck.crossed + " estimates held."));
    return out;
  }

  function proofAnswer(ctx) {
    var P = ctx.proof, r = ctx.proofRec, out = [L("Cold Chain Proof", true)];
    if (!P || !r) { out.push(L("No sealed record loaded.")); return out; }
    out.push(L(P.days + " days of " + P.fridge.label.toLowerCase() + " readings, sealed"));
    out.push(L("In range " + r.hoursInRange + " of " + r.hours + " hours"));
    out.push(L("Anyone can re-check it: scan the QR code on the Proof screen."));
    return out;
  }

  function useAnswer(st) {
    var out = [L("Can I still use it?", true)];
    var msgs = (st.alarms || []).filter(function (a) { return a.source === "medicine" || /fridge/.test(a.source); });
    if (msgs.length) { out.push(L("What Guardian says:", true)); msgs.forEach(function (a) { out.push(L(a.message)); }); }
    else out.push(L("Guardian has no alarm about the fridges or the medicine right now."));
    out.push(L("Whether to use a medicine is a clinical decision."));
    out.push(L(CLINICIAN));
    return out;
  }

  /* the main entry: a question and the state -> lines */
  function answer(question, ctx) {
    var q = " " + norm(question) + " ";
    var st = ctx && ctx.status;
    if (!q.trim()) return { kind: "empty", lines: [L("Ask me about the fridges, oxygen, the incubator, power, medicine or tonight's events.")] };
    if (has(q, MEDICAL)) {
      return { kind: "medical", lines: [L("I can't give medical advice or a diagnosis."), L(CLINICIAN),
        L("I can tell you what Guardian measures: the fridges, oxygen, the incubator, power and medicine stock.")] };
    }
    if (!st) return { kind: "nostate", lines: [L("I can't see the clinic right now, so I can't answer."), L("For anything else, please ask a clinician.")] };
    if (has(q, FORECAST) && (has(q, FRIDGE_WORDS) || has(q, ["forecast", "predict", "estimate", "will it fail", "going to fail"])))
      return { kind: "forecast", lines: forecastAnswer(ctx) };
    if (has(q, ["still use", "safe to use", "can i use", "ok to use", "okay to use", "throw away", "discard"])) return { kind: "use", lines: useAnswer(st) };
    var t = topicOf(q);
    if (t === "fridge") {
      // the fridge in trouble, or both
      var vf = alarmsFor(st, "vaccine_fridge").length, bf = alarmsFor(st, "blood_fridge").length;
      t = bf && !vf ? "blood_fridge" : vf && !bf ? "vaccine_fridge" : "fridges";
    }
    if (DEVICES.indexOf(t) >= 0) return { kind: t, lines: deviceAnswer(st, t, ctx, q) };
    if (t === "fridges") return { kind: t, lines: deviceAnswer(st, "vaccine_fridge", ctx, q).concat(deviceAnswer(st, "blood_fridge", ctx, q)) };
    if (t === "protect") return { kind: t, lines: protectAnswer(st) };
    if (t === "power") return { kind: t, lines: powerAnswer(st, ctx) };
    if (t === "audit") return { kind: t, lines: auditAnswer(ctx) };
    if (t === "crash") return { kind: t, lines: crashAnswer(st, ctx) };
    if (t === "medicine") return { kind: t, lines: medicineAnswer(st) };
    if (t === "tonight") return { kind: t, lines: tonightAnswer(st, ctx) };
    if (t === "needs") return { kind: t, lines: needsAnswer(st) };
    if (t === "proof") return { kind: t, lines: proofAnswer(ctx) };
    if (t === "who") return { kind: t, lines: [L("I'm Zee, the Zeesoo guide inside Clinic Guardian."),
      L("I answer only from what Guardian measures right now, and I can walk you through the night."), L("I don't give medical advice.")] };
    return { kind: "unknown", lines: [L("I only answer from what Guardian measures right now."),
      L("Try one of the questions below."), L("For anything else, please ask a clinician.")] };
  }

  /* ---------------- the tour, built from the recorded night ---------------- */

  function firstIndex(frames, fn) { for (var i = 0; i < frames.length; i++) if (fn(frames[i], i)) return i; return -1; }

  function tour(ctx) {
    var F = ctx.frames || [], steps = [];
    if (!F.length) return steps;
    var sod = F[0].start_of_day;
    var c = { start_of_day: sod };
    var gi = firstIndex(F, function (f, i) { return i && !f.power.grid_ok && F[i - 1].power.grid_ok; });
    if (gi > 0) {
      var g = F[gi], gp = g.power;
      steps.push({ id: "powercut", title: "The power cut", go: { view: "power", t: g.sim_minute }, hi: "p-banner",
        lines: [L("At " + g.clock + " the grid fails."), L("Guardian switches the clinic to the battery, " + Math.round(gp.battery_soc * 100) + "% full."),
          L("Nobody had to touch anything.")] });
      var cut = g.loads.filter(function (l, k) { return !l.on && F[gi - 1].loads[k] && F[gi - 1].loads[k].on; });
      var keep = g.loads.filter(function (l) { return l.on && protectedLoad(l) && l.id !== "guardian"; });
      var tl = [L("Triage cuts what can wait:", true)];
      cut.forEach(function (l) { tl.push(I(NAMES[l.id] || l.id)); });
      tl.push(L("It keeps these on:", true));
      keep.forEach(function (l) { tl.push(I(NAMES[l.id] || l.id)); });
      if (gp.runtime_h) tl.push(L("At this load the battery lasts about " + f1(gp.runtime_h) + " hours."));
      steps.push({ id: "triage", title: "Triage", go: { view: "power", t: g.sim_minute }, hi: "p-scene", lines: tl });
    }
    var fi = firstIndex(F, function (f) { return (f.alarms || []).some(function (a) { return a.source === "vaccine_fridge" && a.code === "TEMP_LOW"; }); });
    if (fi >= 0) {
      var ff = F[fi], fa = ff.alarms.filter(function (a) { return a.source === "vaccine_fridge" && a.code === "TEMP_LOW"; })[0];
      var vd = dev(ff, "vaccine_fridge");
      var ti = firstIndex(F, function (f) { return (f.alarms || []).some(function (a) { return a.source === "vaccine_fridge" && a.code === "TREND"; }); });
      var fl = [L("Earlier, at " + ff.clock + ", the vaccine fridge gets too cold.")];
      if (vd) fl.push(L(f1(vd.temp_c) + " °C now, safe " + fmtRange(vd.safe_lo) + "-" + fmtRange(vd.safe_hi) + " °C"));
      if (ti >= 0 && ti < fi) fl.push(L("Guardian warned " + (ff.sim_minute - F[ti].sim_minute) + " min before, from the trend."));
      fl.push(L(fa.message));
      steps.push({ id: "freeze", title: "The freeze alarm", go: { view: "home", t: ff.sim_minute }, hi: "n-lifelines", lines: fl });
    }
    var ki = firstIndex(F, function (f) { return f.alarm_service && f.alarm_service.restarts >= 1; });
    if (ki >= 0) {
      var kf = F[ki], as = kf.alarm_service, sig = /signal (\d+)/.exec(as.note || "");
      var kl = [L("At " + kf.clock + " the alarm service is killed" + (sig ? " (signal " + sig[1] + ")." : "."))];
      if (as.last_restart_ms !== null && as.last_restart_ms !== undefined) kl.push(L("Guardian starts a new one in " + f1(as.last_restart_ms) + " ms."));
      if (ctx.restart) kl.push(L("Kill test: killed " + ctx.restart.rounds + " times, " + ctx.restart.alarms_lost + " alarms lost."));
      steps.push({ id: "kill", title: "Kill the service", go: { view: "proof", proofTab: "crash", t: kf.sim_minute }, hi: "r-kill", lines: kl });
    }
    if (ctx.audit) {
      var A = ctx.audit;
      var al = [L("Every night at " + A.schedule + " Guardian attacks itself."),
        L(harare(A.timestamp_utc) + " - " + A.passed + " of " + A.total + " self-tests passed, " + A.alarms_lost + " alarm" + (A.alarms_lost === 1 ? "" : "s") + " lost")];
      (A.tests || []).filter(function (t) { return t.status === "fail"; }).forEach(function (t) { al.push(L("Failed: " + t.name)); });
      al.push(L("The results are sealed, so nobody can change them later."));
      steps.push({ id: "audit", title: "Night Audit", go: { view: "proof", proofTab: "audit" }, hi: "a-sum", lines: al });
    }
    var D = ctx.district;
    if (D && D.with_network && D.with_network.transfers && D.with_network.transfers.length) {
      var tr = D.with_network.transfers[0], sm = D.with_network.summary || {};
      var cl = D.clinics || [], it = (D.items || [])[tr.item] || {};
      var from = cl[tr.from] ? cl[tr.from].short || cl[tr.from].name : "?", to = cl[tr.to] ? cl[tr.to].short || cl[tr.to].name : "?";
      var dl = [L("Day " + (tr.day + 1) + ": " + from + " sends " + to + " medicine (" + tr.km + " km)."),
        L("Medicine sent: " + (it.name || "?") + ", " + tr.qty + " " + (it.unit || "")),
        L("It goes before " + to + " runs out, not after.")];
      if (sm.transfers !== undefined) dl.push(L("In " + D.days + " simulated days: " + sm.transfers + " transfers, " + sm.stockout_days + " days without medicine."));
      steps.push({ id: "district", title: "District transfer", go: { view: "district", day: tr.day }, hi: "d3-moves", lines: dl });
    }
    if (ctx.proof && ctx.proofRec) {
      var P = ctx.proof, r = ctx.proofRec;
      steps.push({ id: "proof", title: "Cold chain proof", go: { view: "proof", proofTab: "chain" }, hi: "c-verified",
        lines: [L(P.days + " days of " + P.fridge.label.toLowerCase() + " readings, sealed"), L("In range " + r.hoursInRange + " of " + r.hours + " hours"),
          L("Anyone can re-check it: scan the QR code on the Proof screen."), L("That's the night. Ask me anything about what Guardian measures.")] });
    }
    return steps;
  }

  /* ---------------- voice: the browser's own, only where it has one ---------------- */

  var VOICE_NAME = { en: "English", sn: "Shona", nd: "isiNdebele" };
  function voiceFor(lang) {
    var ss = root.speechSynthesis;
    if (!ss || !ss.getVoices || !root.SpeechSynthesisUtterance) return null;
    var vs = ss.getVoices() || [];
    var want = lang === "nd" ? ["nd", "nr"] : [lang];   // North or South Ndebele, never a stand-in language
    for (var i = 0; i < vs.length; i++) {
      var l = String(vs[i].lang || "").toLowerCase();
      if (want.some(function (w) { return l === w || l.indexOf(w + "-") === 0 || l.indexOf(w + "_") === 0; })) return vs[i];
    }
    return null;
  }
  function voiceNote(lang) {
    if (!root.speechSynthesis || !root.SpeechSynthesisUtterance) return "This browser can't speak, so Zee shows text only.";
    if (!voiceFor(lang)) return "No " + VOICE_NAME[lang] + " voice on this device, so Zee shows text only.";
    return "";
  }

  /* ---------------- the panel ---------------- */

  var H = null;     // hooks from app.js
  var U = { open: false, mode: "ask", step: 0, steps: [], voice: true, chat: [] };

  function $(id) { return root.document.getElementById(id); }
  function esc(s) { return String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;"); }
  function lang() { return (root.CGI18n && root.CGI18n.lang) || "en"; }
  function trText(t) {
    var I = root.CGI18n;
    if (!I || !I.dict || !I.tr) return t;
    return I.tr(I.dict, t) || t;
  }
  function linesHtml(lines) {
    var out = "", row = "";
    lines.forEach(function (l) {
      if (l.i) { row += '<span class="zi">' + esc(l.t) + "</span>"; return; }
      if (row) { out += '<div class="zrow">' + row + "</div>"; row = ""; }
      if (l.c) out += '<p class="zl ev"><time>' + esc(l.c) + "</time> <span>" + esc(l.t) + "</span></p>";
      else out += '<p class="zl' + (l.h ? " zh" : "") + '">' + esc(l.t) + "</p>";
    });
    return out + (row ? '<div class="zrow">' + row + "</div>" : "");
  }
  function speak(lines) {
    var ss = root.speechSynthesis;
    if (!U.voice || !ss) return;
    var v = voiceFor(lang());
    if (!v) return;
    try {
      ss.cancel();
      var u = new root.SpeechSynthesisUtterance(lines.map(function (l) { return trText(l.t); }).join(". ").replace(/\.\./g, "."));
      u.voice = v; u.lang = v.lang; u.rate = 1;
      ss.speak(u);
    } catch (e) { /* speaking is a bonus; the text is always there */ }
  }
  function hush() { try { if (root.speechSynthesis) root.speechSynthesis.cancel(); } catch (e) { /* none */ } }

  function setVoiceUi() {
    var note = voiceNote(lang());
    var b = $("zee-voice");
    if (b) {
      b.disabled = !!note;
      b.setAttribute("aria-pressed", U.voice && !note ? "true" : "false");
      b.textContent = note ? "Voice off" : U.voice ? "Voice on" : "Voice off";
    }
    var n = $("zee-vnote");
    if (n) { n.textContent = note; n.hidden = !note; }
  }

  function clearHi() {
    var old = root.document.querySelectorAll ? root.document.querySelectorAll(".zee-hi") : [];
    for (var i = 0; i < old.length; i++) old[i].classList.remove("zee-hi");
    if (U.hiEl) { U.hiEl.classList.remove("zee-hi"); U.hiEl = null; }
  }
  function highlight(id) {
    clearHi();
    var e = id && $(id);
    if (!e) return;
    e.classList.add("zee-hi");
    U.hiEl = e;
    try { if (e.scrollIntoView) e.scrollIntoView({ block: "start", behavior: "smooth" }); } catch (x) { /* old browsers */ }
  }

  function renderTour() {
    var s = U.steps[U.step];
    if (!s) return;
    var dots = U.steps.map(function (x, i) { return '<span class="' + (i === U.step ? "on" : i < U.step ? "done" : "") + '"></span>'; }).join("");
    $("zee-body").innerHTML = '<div class="zt-top"><span class="zt-n">Step ' + (U.step + 1) + " of " + U.steps.length + '</span><span class="zt-dots">' + dots + "</span></div>" +
      '<h3 class="zt-title">' + esc(s.title) + "</h3>" + linesHtml(s.lines) +
      '<div class="zt-nav"><button type="button" class="zb ghost" data-zt="back"' + (U.step ? "" : " disabled") + ">Back</button>" +
      '<button type="button" class="zb ghost" data-zt="stop">End tour</button>' +
      '<button type="button" class="zb main" data-zt="next">' + (U.step === U.steps.length - 1 ? "Finish" : "Next") + "</button></div>";
  }
  function goStep(i) {
    U.step = Math.max(0, Math.min(U.steps.length - 1, i));
    var s = U.steps[U.step];
    if (H && H.go) H.go(s.go);
    renderTour();
    highlight(s.hi);
    speak([{ t: s.title }].concat(s.lines));
  }
  function startTour() {
    U.mode = "tour";
    U.steps = H && H.ctx ? tour(H.ctx()) : [];
    setMode();
    if (!U.steps.length) { $("zee-body").innerHTML = linesHtml([L("The tour needs the recorded night, and it isn't loaded.")]); return; }
    goStep(0);
  }
  function endTour() {
    clearHi();
    hush();
    if (H && H.resume) H.resume();
    U.mode = "ask";
    setMode();
    renderChat();
  }

  function renderChat() {
    var body = $("zee-body");
    if (!body) return;
    var html = U.chat.map(function (m) {
      return m.q !== undefined ? '<div class="zq">' + esc(m.q) + "</div>" : '<div class="za k-' + esc(m.kind) + '">' + linesHtml(m.lines) + "</div>";
    }).join("");
    if (!U.chat.length) html = '<div class="za">' + linesHtml([L("Hello, I'm Zee."), L("I answer only from what Guardian measures right now. No medical advice.")]) + "</div>";
    html += '<div class="zchips">' + QUICK.map(function (q) { return '<button type="button" class="zchip" data-q="' + esc(q) + '">' + esc(q) + "</button>"; }).join("") + "</div>";
    body.innerHTML = html;
    var qi = $("zee-q");
    if (qi && qi.setAttribute) qi.setAttribute("placeholder", trText("Ask about the fridges, oxygen, power..."));
    // show the newest question at the top, with its answer under it
    var qs = body.querySelectorAll ? body.querySelectorAll(".zq") : [];
    var last = qs.length ? qs[qs.length - 1] : null;
    if (last && typeof last.offsetTop === "number") body.scrollTop = Math.max(0, last.offsetTop - body.offsetTop - 4);
  }
  function ask(q) {
    q = String(q || "").trim();
    if (!q) return;
    var a = answer(q, H && H.ctx ? H.ctx() : {});
    U.chat.push({ q: q }, { kind: a.kind, lines: a.lines });
    if (U.chat.length > 12) U.chat = U.chat.slice(-12);
    renderChat();
    speak(a.lines);
    return a;
  }

  function setMode() {
    var bs = root.document.querySelectorAll ? root.document.querySelectorAll(".zee-modes button") : [];
    for (var i = 0; i < bs.length; i++) bs[i].setAttribute("aria-pressed", bs[i].dataset.zee === U.mode ? "true" : "false");
    var f = $("zee-ask");
    if (f) f.hidden = U.mode !== "ask";
    var p = $("zee");
    if (p) p.classList.toggle("touring", U.mode === "tour");
    root.document.body.classList.toggle("zee-touring", U.mode === "tour" && U.open);
  }

  function open(on) {
    U.open = on;
    $("zee").hidden = !on;
    $("zee-open").hidden = on;
    if (!on) { if (U.mode === "tour") endTour(); hush(); clearHi(); }
    else { setVoiceUi(); setMode(); if (U.mode === "ask") renderChat(); }
    root.document.body.classList.toggle("zee-open", on);
  }

  function mount(hooks) {
    H = hooks;
    if (!$("zee") || !$("zee-open")) return false;
    if (!hooks.canTour || !hooks.canTour()) { var tb = $("zee-tour"); if (tb) tb.hidden = true; }
    $("zee-open").addEventListener("click", function () { open(true); });
    $("zee-close").addEventListener("click", function () { open(false); });
    $("zee-voice").addEventListener("click", function () { U.voice = !U.voice; if (!U.voice) hush(); setVoiceUi(); });
    $("zee-tour").addEventListener("click", function () { startTour(); });
    $("zee-askmode").addEventListener("click", function () { if (U.mode === "tour") endTour(); else { U.mode = "ask"; setMode(); renderChat(); } });
    $("zee-send").addEventListener("click", function () { var q = $("zee-q").value; $("zee-q").value = ""; ask(q); });
    $("zee-q").addEventListener("keydown", function (e) { if (e.key === "Enter") { e.preventDefault(); var q = $("zee-q").value; $("zee-q").value = ""; ask(q); } });
    $("zee-body").addEventListener("click", function (e) {
      var t = e.target;
      var b = t && t.closest ? t.closest("button") : t;
      if (!b || !b.dataset) return;
      if (b.dataset.q) ask(b.dataset.q);
      else if (b.dataset.zt === "next") { if (U.step >= U.steps.length - 1) endTour(); else goStep(U.step + 1); }
      else if (b.dataset.zt === "back") goStep(U.step - 1);
      else if (b.dataset.zt === "stop") endTour();
    });
    if (root.speechSynthesis && root.speechSynthesis.addEventListener) root.speechSynthesis.addEventListener("voiceschanged", setVoiceUi);
    root.document.addEventListener("keydown", function (e) { if (e.key === "Escape" && U.open) open(false); });
    if (/[?&]zee=tour\b/.test(root.location.search || "")) { open(true); startTour(); }
    else if (/[?&]zee=1\b/.test(root.location.search || "")) open(true);
    return true;
  }

  var api = { answer: answer, tour: tour, mount: mount, voiceNote: voiceNote, QUICK: QUICK, NAMES: NAMES,
    ui: { open: open, ask: ask, startTour: startTour, next: function () { goStep(U.step + 1); }, endTour: endTour, state: U } };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGZee = api;
})(this);
