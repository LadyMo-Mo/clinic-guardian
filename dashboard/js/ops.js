/*
 * Clinic Guardian - Guardian Operations (layer 4, step 5).
 *
 * Two things, both SIMULATED (no real SMS ever leaves the page):
 *
 *   1. SMS alerts to the nurse on duty, in the nurse's language. Every alarm
 *      the guardian raises (and every alarm that gets worse) becomes a short
 *      text message. With no phone signal, messages wait in a queue and go
 *      out when the signal comes back - the log shows how late.
 *
 *   2. The approvals inbox. From the alarms (and the fridge forecast) the
 *      guardian suggests the next step that needs someone outside the clinic:
 *      call the fridge technician, order more oxytocin, report a suspect pack.
 *      Nothing goes out until a person approves it. Guardian suggests; a
 *      person decides.
 *
 * Pure functions, no DOM: the dashboard (app.js) draws them and
 * tests/test_layer4.js checks them.
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  /* who the messages go to - roles only, all fictional, no numbers */
  var ROLES = {
    nurse: "Nurse on duty",
    tech: "Fridge technician",
    stores: "District medical stores",
    pharm: "District pharmacist",
    dho: "District health officer",
    epi: "District immunisation officer",
    o2: "Oxygen technician"
  };

  var TAGS = { alarm_CRITICAL: "ACT NOW", alarm_WARNING: "CHECK", escalate: "STILL NOT FIXED" };
  var SIM_NOTE = "Simulated alert";

  /* ---------- SMS size: GSM-7 (160 a message) or UCS-2 (70) ---------- */

  var GSM = "@£$¥èéùìòÇ\nØø\rÅåΔ_ΦΓΛΩΠΨΣΘΞÆæßÉ !\"#¤%&'()*+,-./0123456789:;<=>?" +
            "¡ABCDEFGHIJKLMNOPQRSTUVWXYZÄÖÑÜ§¿abcdefghijklmnopqrstuvwxyzäöñüà";
  var GSM_EXT = "^{}\\[~]|€\f";

  /* phones count a text in units: 1 per character in the GSM set (2 for the
     few extension characters), otherwise the whole text goes as UCS-2 */
  function segments(text) {
    var units = 0, gsm = true;
    for (var i = 0; i < text.length; i++) {
      var ch = text.charAt(i);
      if (GSM.indexOf(ch) >= 0) units += 1;
      else if (GSM_EXT.indexOf(ch) >= 0) units += 2;
      else { gsm = false; break; }
    }
    if (!gsm) {
      var n = text.length;
      return { encoding: "UCS-2", chars: n, segments: n <= 70 ? 1 : Math.ceil(n / 67) };
    }
    return { encoding: "GSM-7", chars: units, segments: units <= 160 ? 1 : Math.ceil(units / 153) };
  }

  /* keep texts in the cheap GSM set: "8 °C" -> "8C", fancy dashes -> "-" */
  function plain(text) {
    return String(text)
      .replace(/\s*°\s*C/g, "C").replace(/°/g, "")
      .replace(/[–—−]/g, "-").replace(/[‘’]/g, "'").replace(/[“”]/g, '"')
      .replace(/…/g, "...").replace(/·/g, "-");
  }

  /* ---------- 1. SMS to the nurse on duty ---------- */

  /* trf(english) -> the line in the nurse's language, or null to keep it */
  function nurseBody(ev, clinic, trf) {
    var t = function (s) { var o = trf ? trf(s) : null; return o === null || o === undefined ? s : String(o).trim(); };
    var tag = ev.kind === "escalate" ? TAGS.escalate : TAGS["alarm_" + (ev.severity === "CRITICAL" ? "CRITICAL" : "WARNING")];
    return plain("Clinic Guardian - " + clinic + " " + ev.clock + "\n" + t(tag) + ": " + t(ev.text) + "\n(" + t(SIM_NOTE) + ")");
  }

  /* the texts the nurse gets: one for each alarm and each "got worse" */
  function nurseTexts(events, clinic, lang, trf) {
    return (events || []).filter(function (e) { return e.kind === "alarm" || e.kind === "escalate"; }).map(function (e) {
      var body = nurseBody(e, clinic, trf);
      var sz = segments(body);
      return { id: "n" + e.id, minute: e.minute, clock: e.clock, to: "nurse", role: ROLES.nurse, lang: lang || "en",
               severity: e.severity, kind: e.kind, body: body, encoding: sz.encoding, chars: sz.chars, segments: sz.segments };
    });
  }

  /* ---------- the phone signal and the waiting queue ----------
     gaps: [{from, to}] in simulated minutes, to = null while there is still
     no signal. A message made inside a gap waits and goes when it ends. */
  function gapAt(gaps, minute) {
    for (var i = 0; i < (gaps || []).length; i++) {
      var g = gaps[i];
      if (minute >= g.from && (g.to === null || g.to === undefined || minute < g.to)) return g;
    }
    return null;
  }

  function deliver(msgs, gaps, now) {
    return (msgs || []).filter(function (m) { return m.minute <= now; }).map(function (m) {
      var out = {};
      Object.keys(m).forEach(function (k) { out[k] = m[k]; });
      var g = gapAt(gaps, m.minute);
      if (!g) { out.status = "sent"; out.sentAt = m.minute; out.late = 0; }
      else if (g.to === null || g.to === undefined || g.to > now) { out.status = "waiting"; out.sentAt = null; out.late = null; }
      else { out.status = "sent_late"; out.sentAt = g.to; out.late = g.to - m.minute; }
      return out;
    });
  }

  /* switch the simulated signal off or on at a minute; returns new gaps */
  function setSignal(gaps, on, minute) {
    var g = (gaps || []).map(function (x) { return { from: x.from, to: x.to }; });
    var open = g.length && (g[g.length - 1].to === null || g[g.length - 1].to === undefined) ? g[g.length - 1] : null;
    if (!on && !open) g.push({ from: minute, to: null });
    if (on && open) {
      if (minute <= open.from) g.pop();
      else open.to = minute;
    }
    return g;
  }
  function signalOn(gaps) {
    var last = (gaps || [])[(gaps || []).length - 1];
    return !(last && (last.to === null || last.to === undefined));
  }

  function summary(log) {
    var s = { sent: 0, waiting: 0, late: 0, segments: 0, worstLate: 0 };
    (log || []).forEach(function (m) {
      if (m.status === "waiting") s.waiting++;
      else { s.sent++; s.segments += m.segments; if (m.status === "sent_late") { s.late++; s.worstLate = Math.max(s.worstLate, m.late); } }
    });
    return s;
  }

  /* ---------- 2. the approvals inbox ---------- */

  function devOf(st, id) { return (st.devices || []).filter(function (d) { return d.id === id; })[0] || null; }
  function f1(x) { return typeof x === "number" ? x.toFixed(1) : "-"; }
  var SIGN = " Approved by the nurse on duty. (SIMULATED)";

  function prop(id, to, title, why, body, sev, since) {
    var b = plain(body + SIGN);
    var sz = segments(b);
    return { id: id, to: to, role: ROLES[to], title: title, why: why, body: b, severity: sev || "WARNING",
             since: since, segments: sz.segments, encoding: sz.encoding };
  }

  /* what the guardian suggests right now, worst first. Each has a stable id
     (where it came from + what), so a decision sticks while the problem lasts. */
  function proposals(st, forecasts) {
    if (!st) return [];
    var clinic = st.clinic ? st.clinic.name : "the clinic";
    var head = "Clinic Guardian - " + clinic + ": ";
    var out = [], seen = {};
    function add(p) { if (!seen[p.id]) { seen[p.id] = true; out.push(p); } }
    var meds = st.medicine || [];

    (st.alarms || []).forEach(function (a) {
      var d = devOf(st, a.source), lbl = d ? d.label.toLowerCase() : a.source;
      var reading = d && d.temp_c !== null && d.temp_c !== undefined ? " (" + f1(d.temp_c) + " °C now, safe " + d.safe_lo + "-" + d.safe_hi + " °C)" : "";
      var c = a.code;
      if (c === "COOLING_FAULT") {
        add(prop(a.source + ":fix", "tech", "Call the fridge technician", a.message || a.text,
          head + "the " + lbl + " is running but not cooling" + reading + ". Please come and repair it today.", a.severity, a.since_minute));
      } else if (c === "SENSOR_FAULT") {
        add(prop(a.source + ":fix", "tech", "Call the fridge technician", a.message || a.text,
          head + "the " + lbl + " thermometer has stopped working. We are checking it by hand. Please replace the sensor.", a.severity, a.since_minute));
      } else if ((c === "TEMP_LOW" || c === "TEMP_HIGH") && a.severity === "CRITICAL") {
        if (a.source === "vaccine_fridge")
          add(prop(a.source + ":epi", "epi", "Tell the immunisation officer", a.message || a.text,
            head + "the vaccine fridge is " + (c === "TEMP_LOW" ? "too cold" : "too warm") + reading + ". Vaccines are being checked. Please advise.", a.severity, a.since_minute));
        else
          add(prop(a.source + ":fix", "tech", "Call the fridge technician", a.message || a.text,
            head + "the " + lbl + " is " + (c === "TEMP_LOW" ? "too cold" : "too warm") + reading + ". Please come and check it today.", a.severity, a.since_minute));
      } else if (c === "FREEZE_EXPOSED") {
        var frozen = meds.filter(function (m) { return m.freeze_exposed; }).map(function (m) { return m.name; });
        add(prop("medicine:freeze", "epi", "Tell the immunisation officer", a.message || a.text,
          head + (frozen.length ? frozen.join(", ") : "vaccines") + " may have frozen in the vaccine fridge. Shake test before use. Please advise on replacements.", a.severity, a.since_minute));
      } else if (c === "SUSPECT_PACK") {
        var bad = ((st.store && st.store.recent_scans) || []).filter(function (x) { return x.result !== "GENUINE"; });
        var x = bad[bad.length - 1];
        add(prop("medicine:suspect", "pharm", "Report a suspect pack", a.message || a.text,
          head + "a pack " + (x ? "of " + (x.item || "medicine") + (x.lot ? " lot " + x.lot : "") + " (pack code " + (x.serial || "-") + ")" : "") +
          " failed the authenticity check. It is set aside, not used. Please advise.", a.severity, a.since_minute));
      } else if (c === "EXPIRED") {
        var old = meds.filter(function (m) { return m.expired_units > 0; });
        add(prop("medicine:expired", "pharm", "Arrange the return of expired stock", a.message || a.text,
          head + (old.length ? old.map(function (m) { return m.expired_units + " " + (m.unit || "units") + " of " + m.name; }).join(", ") : "some medicine") +
          " expired and came off the shelf. Please arrange the return.", a.severity, a.since_minute));
      } else if (c === "GRID_LOST" || c === "SURGE" || c === "BATTERY_LOW") {
        var p = st.power || {};
        var soc = typeof p.battery_soc === "number" ? Math.round(p.battery_soc * 100) + "%" : "-";
        add(prop("power:dho", "dho", "Tell the district health officer", a.message || a.text,
          head + "mains power is off, running on battery (" + soc + (typeof p.runtime_h === "number" ? ", about " + p.runtime_h.toFixed(1) + " h left" : "") +
          "). Oxygen, incubator and fridges stay on. Please report the outage to the power company.", a.severity, a.since_minute));
      } else if (c === "PURITY") {
        var o = devOf(st, "oxygen");
        add(prop("oxygen:fix", "o2", "Call the oxygen technician", a.message || a.text,
          head + "oxygen purity is " + (o && typeof o.o2_purity === "number" ? Math.round(o.o2_purity) + "%" : "falling") +
          " (minimum 82%). Patients are on cylinder oxygen if needed. Please service the concentrator today.", a.severity, a.since_minute));
      }
    });

    // stock: one order for each medicine at or below its reorder level
    meds.forEach(function (m) {
      if (!(m.stock <= m.reorder_at) || !(m.full_at > m.stock)) return;
      var qty = m.full_at - m.stock;
      add(prop("order:" + m.name, "stores", "Order more " + m.name, "Running low: " + m.name + " (" + m.stock + " left)",
        head + "please send " + qty + " " + (m.unit || "units") + " of " + m.name + ". " + m.stock + " left, reorder level " + m.reorder_at + ".",
        m.stock === 0 ? "CRITICAL" : "WARNING", null));
    });

    // the forecast can see a failing fridge before any alarm
    (forecasts || []).forEach(function (f) {
      if (!f || f.state !== "warming" || f.cause !== "not_cooling" || !(f.minutes < 360)) return;
      var d = devOf(st, f.id);
      add(prop(f.id + ":fix", "tech", "Call the fridge technician", "Fridge forecast: may pass " + f.limit + " °C in about " + fmt(f.minutes),
        head + "the " + (d ? d.label.toLowerCase() : "fridge") + " is running but slowly warming (" + (d ? f1(d.temp_c) : "-") +
        " °C now). Our estimate: it may pass " + f.limit + " °C in about " + fmt(f.minutes) + ". Please come today.", "WARNING", null));
    });

    out.sort(function (a, b) { return (b.severity === "CRITICAL") - (a.severity === "CRITICAL"); });
    return out;
  }
  function fmt(m) {
    if (root.CGPredict && root.CGPredict.fmtMinutes) return root.CGPredict.fmtMinutes(m);
    return m < 60 ? Math.round(m) + " min" : Math.floor(m / 60) + " h " + Math.round(m % 60) + " min";
  }

  /* decisions: {id: {state: "approved"|"dismissed", minute, clock, p}} */
  function decide(decisions, p, state, minute, clock) {
    var d = {};
    Object.keys(decisions || {}).forEach(function (k) { d[k] = decisions[k]; });
    d[p.id] = { state: state, minute: minute, clock: clock, p: p };
    return d;
  }

  /* the inbox: waiting (no decision yet) and done (newest first) */
  function inbox(props, decisions) {
    decisions = decisions || {};
    var waiting = (props || []).filter(function (p) { return !decisions[p.id]; });
    var done = Object.keys(decisions).map(function (k) { return decisions[k]; }).sort(function (a, b) { return b.minute - a.minute; });
    return { waiting: waiting, done: done };
  }

  /* an approved suggestion becomes a text to that person, sent at once
     (or queued with no signal) */
  function approvedTexts(decisions) {
    return Object.keys(decisions || {}).map(function (k) { return decisions[k]; })
      .filter(function (d) { return d.state === "approved"; })
      .map(function (d) {
        return { id: "a" + d.p.id, minute: d.minute, clock: d.clock, to: d.p.to, role: d.p.role, lang: "en",
                 severity: d.p.severity, kind: "approved", body: d.p.body, encoding: d.p.encoding,
                 chars: segments(d.p.body).chars, segments: d.p.segments };
      });
  }

  var api = { ROLES: ROLES, TAGS: TAGS, SIM_NOTE: SIM_NOTE, segments: segments, plain: plain, nurseBody: nurseBody, nurseTexts: nurseTexts,
              deliver: deliver, setSignal: setSignal, signalOn: signalOn, summary: summary,
              proposals: proposals, decide: decide, inbox: inbox, approvedTexts: approvedTexts };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  root.CGOps = api;
})(typeof window !== "undefined" ? window : this);
