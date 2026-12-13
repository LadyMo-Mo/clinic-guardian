/*
 * Clinic Guardian dashboard - the seven screens.
 *
 *   Clinic   - the Guardian Eye: four lifelines, one headline (overview
 *              layout on wide screens)
 *   Power    - the clinic in 3D at night, what the guardian keeps on
 *   District - five fictional clinics in Chiweshe over a simulated month
 *   Medicine - the store: expiry, stock, pack checks, cold storage
 *              and the Medicine Bridge (js/bridge.js): an anonymous need,
 *              a simulated donor, the pack dispensed and scanned, the steps
 *              sealed, and a proof card whose QR opens bridge.html. SIMULATED.
 *   Inbox    - Guardian Operations: what the guardian suggests (a person
 *              approves each one) and the SMS log to the nurse, with a
 *              simulated phone signal and queue (js/ops.js). SIMULATED.
 *   (Clinic and Medicine also show the fridge forecast: an ESTIMATE of how
 *   long each fridge has before it leaves its safe range, from js/predict.js)
 *   Proof    - the sealed 30-day cold chain record (with a QR code that opens
 *              verify.html) and the alarm-service kill test + speed race
 *
 * LIVE mode polls the guardian's status server (/api/status). REPLAY mode
 * plays recorded runs (replay/*.js) with no backend, so the page also works
 * as a public demo.
 *
 * URL options: ?mode=live|replay &view=home|power|district|medicine|inbox|proof
 *              &proof=chain|crash|audit &med=store|scan|bridge &clinic=hornbill &speed=4 &t=0 &paused=1
 *              &day=N &run=alone
 *
 * Every clinic number comes from the simulation; every timing number from a
 * real measurement, labelled with where it ran. Nothing is copied from the
 * design pictures.
 * SPDX-License-Identifier: MIT
 */
(function () {
  "use strict";
  var C = window.CGCore, SEAL = window.CGSeal, PR = window.CGPredict;
  var $ = function (id) { return document.getElementById(id); };
  var params = new URLSearchParams(location.search);
  var VIEWS = ["home", "power", "district", "medicine", "inbox", "proof"];
  var OLD = { nurse: "home", map: "power", meds: "medicine", latency: "proof" };

  var S = {
    mode: null,
    view: params.get("view") || "home",
    proofTab: params.get("proof") === "crash" || params.get("view") === "latency" ? "crash" : params.get("proof") === "audit" ? "audit" : "chain",
    clinics: {}, order: [],
    selected: params.get("clinic") || "hornbill",
    t: parseFloat(params.get("t") || "0") || 0,
    playing: params.get("paused") !== "1",
    speed: parseFloat(params.get("speed") || "4") || 4,
    acked: {},
    live: null, liveEvents: [], liveFails: 0, liveHist: [], liveGridLost: null,
    prevPower: null, cutUntil: {}, lastCaption: "", captionAt: 0,
    latencySets: [], latencyKey: null,
    restartSets: [], restartKey: null,
    auditSets: [], auditKey: null,
    dDay: parseFloat(params.get("day") || "0") || 0,
    dRun: params.get("run") === "alone" ? "without_network" : "with_network",
    dPlaying: false,
    decisions: {}, gaps: [], nurseLang: null,
    medTab: ["bridge", "scan"].indexOf(params.get("med")) >= 0 ? params.get("med") : "store", scanLast: null, bridge: {}, bridgeSel: null, bridgePractice: false,
    proof: null
  };
  if (OLD[S.view]) S.view = OLD[S.view];

  /* ---------------- data ---------------- */

  function loadReplays() {
    var reps = window.CG_REPLAYS || {};
    Object.keys(reps).forEach(function (id) {
      var frames = C.expandReplay(reps[id]);
      if (!frames.length) return;
      S.clinics[id] = { meta: reps[id].meta, frames: frames, len: frames[frames.length - 1].sim_minute };
    });
    S.order = Object.keys(S.clinics);
    if (!S.clinics[S.selected]) S.selected = S.order[0];
  }

  function replayStatus(id, t, loop) {
    var c = S.clinics[id];
    if (!c) return null;
    var tt = loop ? t % (c.len + 30) : Math.min(t, c.len);
    var i = C.frameIndexAt(c.frames, tt);
    return { status: c.frames[i], index: i, clinic: c };
  }

  function currentStatus() {
    if (S.mode === "live") return S.live;
    var r = replayStatus(S.selected, S.t, false);
    return r ? r.status : null;
  }

  /* frames up to now, for sparklines and the battery chart */
  function history() {
    if (S.mode === "live") return S.liveHist;
    var r = replayStatus(S.selected, S.t, false);
    return r ? r.clinic.frames.slice(0, r.index + 1) : [];
  }

  function currentEvents() {
    if (S.mode === "live") return S.liveEvents;
    var r = replayStatus(S.selected, S.t, false);
    return r ? C.eventsUpTo(r.clinic.frames, r.index) : [];
  }

  function withAcks(status) {
    if (!status) return status;
    if (S.mode === "live" && status === S.live) return status;
    var copy = {};
    Object.keys(status).forEach(function (k) { copy[k] = status[k]; });
    copy.lifelines = C.lifelinesWithAcks(status, S.acked);
    return copy;
  }

  function fetchJSON(url, ms) {
    var ctrl = window.AbortController ? new AbortController() : null;
    var timer = setTimeout(function () { if (ctrl) ctrl.abort(); }, ms || 2000);
    return fetch(url, { cache: "no-store", signal: ctrl ? ctrl.signal : undefined })
      .then(function (r) { clearTimeout(timer); if (!r.ok) throw new Error(r.status); return r.json(); });
  }

  function pollLive() {
    fetchJSON("api/status", 2500).then(function (st) {
      if (S.live && S.live.power && S.live.power.source !== "battery" && st.power && st.power.source === "battery")
        S.liveGridLost = st.clock;
      if (st.power && st.power.source !== "battery") S.liveGridLost = null;
      S.live = st;
      S.liveFails = 0;
      S.liveEvents = C.mergeEvents(S.liveEvents, st.events, 200);
      S.liveHist.push(st);
      if (S.liveHist.length > 400) S.liveHist.shift();
      setModeBadge();
      render();
    }).catch(function () {
      S.liveFails++;
      setModeBadge();
    }).then(function () { setTimeout(pollLive, 1000); });
  }

  function decideMode() {
    var forced = params.get("mode");
    if (forced === "replay" || location.protocol === "file:") return Promise.resolve("replay");
    return fetchJSON("api/status", 1500).then(function (st) {
      if (st && st.schema === "clinic-guardian.status.v1") { S.live = st; S.liveHist.push(st); return "live"; }
      return "replay";
    }).catch(function () { return forced === "live" ? "live" : "replay"; });
  }

  // measured results: the Linux set ships with the site; a QNX set is used
  // when data/latency-qnx.js or data/restart-qnx.js has been added
  function loadMeasured(globalName, qnxFile, setsKey, keyKey, onQnx) {
    var main = window[globalName];
    if (main) S[setsKey].push({ key: "a", label: main.measured_on, data: main });
    S[keyKey] = S[setsKey].length ? "a" : null;
    var s = document.createElement("script");
    s.src = qnxFile;
    s.onload = function () {
      var q = window[globalName + "_QNX"] || (window[globalName] !== main ? window[globalName] : null);
      window[globalName] = main;
      if (q) {
        window[globalName + "_QNX"] = q;
        S[setsKey].unshift({ key: "q", label: q.measured_on, data: q });
        S[keyKey] = "q";
        onQnx();
      }
    };
    s.onerror = function () {};
    document.body.appendChild(s);
  }

  /* ---------------- helpers ---------------- */

  function esc(s) {
    return String(s === null || s === undefined ? "" : s)
      .replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
  }
  function pct(x) { return Math.round((x || 0) * 100) + "%"; }
  function setHtml(id, html) {
    var el = $(id);
    if (el && el.dataset.html !== html) { el.innerHTML = html; el.dataset.html = html; }
  }
  function icon(id, cls) { return '<svg class="' + (cls || "ic") + '"><use href="#i-' + id + '"/></svg>'; }
  function num(n) { return String(n).replace(/\B(?=(\d{3})+(?!\d))/g, ","); }
  function simName(name) { return esc(name) + ' <span class="simtag">(simulated)</span>'; }
  function devOf(st, id) { return (st.devices || []).filter(function (d) { return d.id === id; })[0] || null; }
  function lifeline(st, key) { return (st.lifelines || []).filter(function (l) { return l.key === key; })[0] || { level: "green", label: key }; }

  /* The one place a clinic's state is worked out. The eye, the headline,
   * the tiles, the alerts and the district cards all read from this, so they
   * can never disagree. */
  function clinicState(st) {
    var by = {}, worst = "green", bad = [];
    (st.lifelines || []).forEach(function (l) {
      by[l.key] = l;
      if (C.levelRank(l.level) > C.levelRank(worst)) worst = l.level;
      if (l.level !== "green") bad.push(l);
    });
    var head;
    if (worst === "green") head = "All lifelines safe";
    else {
      var names = bad.filter(function (l) { return l.level === worst; })
        .map(function (l) { return l.label.replace(" & newborn", ""); });
      head = (worst === "red" ? "Act now: " : "Check: ") + names.join(", ").toLowerCase();
    }
    return { by: by, worst: worst, bad: bad, head: head };
  }

  function spark(values, level, w, h) {
    w = w || 120; h = h || 34;
    var v = values.filter(function (x) { return x !== null && x !== undefined && !isNaN(x); });
    if (v.length < 2) return '<svg class="spark" viewBox="0 0 ' + w + " " + h + '"></svg>';
    var lo = Math.min.apply(null, v), hi = Math.max.apply(null, v);
    if (hi - lo < 1e-6) { hi += 1; lo -= 1; }
    var d = v.map(function (x, i) {
      return (i ? "L" : "M") + (i / (v.length - 1) * w).toFixed(1) + " " + (h - 3 - (x - lo) / (hi - lo) * (h - 6)).toFixed(1);
    }).join("");
    return '<svg class="spark ' + level + '" viewBox="0 0 ' + w + " " + h + '" preserveAspectRatio="none"><path d="' + d +
      " L" + w + " " + h + " L0 " + h + 'Z" class="spark-fill"/><path d="' + d + '" class="spark-line"/></svg>';
  }

  function lastN(arr, n) { return arr.slice(Math.max(0, arr.length - n)); }

  function setModeBadge() {
    var b = $("mode-badge");
    if (S.mode === "live") {
      var lost = S.liveFails > 2;
      b.className = "badge mode " + (lost ? "lost" : "live");
      b.textContent = lost ? "LIVE - CONNECTION LOST" : "LIVE";
    } else {
      b.className = "badge mode";
      b.textContent = "REPLAY";
    }
  }

  /* ---------------- 1 home: the Guardian Eye ---------------- */

  function ack(source, code) {
    var st = currentStatus();
    if (!st) return;
    S.acked[C.alarmKey(st.clinic.id, source, code)] = true;
    if (S.mode === "live") {
      fetch("api/ack?source=" + encodeURIComponent(source) + "&code=" + encodeURIComponent(code), { method: "POST" })
        .catch(function () {});
      (S.live.lifelines || []).forEach(function (l) { if (l.source === source && l.code === code) l.acked = true; });
    }
    render();
  }

  // arcs: top-left power, top-right oxygen, bottom-right medicine, bottom-left cold chain
  var EYE = [
    { key: "power", a0: 186, a1: 264, icon: "bolt", word: "Power", ix: 100, iy: 96 },
    { key: "oxygen", a0: 276, a1: 354, icon: "o2", word: "Oxygen", ix: 220, iy: 96 },
    { key: "medicine", a0: 6, a1: 84, icon: "pill", word: "Medicine", ix: 220, iy: 236 },
    { key: "cold_chain", a0: 96, a1: 174, icon: "snow", word: "Cold chain", ix: 100, iy: 236 }
  ];
  function arcPath(cx, cy, r, a0, a1) {
    var p = function (a) { var t = a * Math.PI / 180; return [cx + r * Math.cos(t), cy + r * Math.sin(t)]; };
    var s = p(a0), e = p(a1);
    return "M" + s[0].toFixed(1) + " " + s[1].toFixed(1) + "A" + r + " " + r + " 0 0 1 " + e[0].toFixed(1) + " " + e[1].toFixed(1);
  }
  function renderEye(cs) {
    var svg = '<defs><filter id="eye-glow" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="5" result="b"/>' +
      '<feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter></defs>' +
      '<circle cx="160" cy="160" r="150" class="eye-halo"/><circle cx="160" cy="160" r="114" class="eye-inner"/>' +
      '<path d="M160 18V48M160 272V302M18 160H48M272 160H302" class="eye-tick"/>';
    EYE.forEach(function (e) {
      var l = cs.by[e.key] || { level: "green" };
      svg += '<path d="' + arcPath(160, 160, 134, e.a0, e.a1) + '" class="eye-track"/>' +
        '<path d="' + arcPath(160, 160, 134, e.a0, e.a1) + '" class="eye-arc ' + l.level + (l.acked ? " acked" : "") + '" filter="url(#eye-glow)"/>' +
        '<use href="#i-' + e.icon + '" x="' + (e.ix - 11) + '" y="' + (e.iy - 24) + '" width="22" height="22" class="eye-ic ' + l.level + '"/>' +
        '<text x="' + e.ix + '" y="' + (e.iy + 12) + '" text-anchor="middle" class="eye-word">' + e.word + "</text>";
    });
    setHtml("h-eye", svg);
  }

  function tile(icon_, label, value, unit, sub, level, sp) {
    return '<article class="tile ' + level + '">' + icon(icon_, "tile-ic") +
      '<div class="tile-txt"><div class="tile-lbl">' + esc(label) + '</div><div class="tile-val">' + value +
      (unit ? '<span class="unit">' + esc(unit) + "</span>" : "") + '</div><div class="tile-sub">' + esc(sub) + "</div></div>" + sp + "</article>";
  }

  function homeTiles(st, cs, hist) {
    var p = st.power || {};
    var vf = devOf(st, "vaccine_fridge"), o2 = devOf(st, "oxygen");
    var lp = cs.by.power || { level: "green" }, lo = cs.by.oxygen || { level: "green" };
    var lc = cs.by.cold_chain || { level: "green" }, lm = cs.by.medicine || { level: "green" };
    var flags = C.medicineFlags(st.medicine);
    var h = lastN(hist, 90);
    var batSub = p.source === "battery" ? (p.runtime_h !== null && p.runtime_h !== undefined ?
      (p.runtime_h > 48 ? "48+" : p.runtime_h.toFixed(1)) + " h on battery" : "on battery") : p.source === "grid" ? "mains on" : "no power";
    return [
      tile("battery", "Battery", Math.round((p.battery_soc || 0) * 100), "%", batSub, lp.level,
        spark(h.map(function (f) { return f.power ? f.power.battery_soc : null; }), lp.level)),
      tile("o2", "Oxygen", o2 && o2.o2_purity !== null && o2.o2_purity !== undefined ? Math.round(o2.o2_purity) : "-", "%",
        o2 && o2.running ? "purity, " + (o2.flow_lpm || 0) + " L/min" : "concentrator off", lo.level,
        spark(h.map(function (f) { var d = devOf(f, "oxygen"); return d ? d.o2_purity : null; }), lo.level)),
      tile("snow", "Vaccine fridge", vf && vf.temp_c !== null ? vf.temp_c.toFixed(1) : "-", "°C",
        "safe " + (vf ? vf.safe_lo + "-" + vf.safe_hi : "2-8") + " °C", lc.level,
        spark(h.map(function (f) { var d = devOf(f, "vaccine_fridge"); return d ? d.temp_c : null; }), lc.level)),
      tile("pill", "Medicines", lm.level === "green" ? "OK" : lm.code === "TEMP_HIGH" ? "AT RISK" : String(Math.max(1, flags.length)), "",
        lm.level === "green" ? (st.medicine || []).length + " checked, in date" : lm.code === "TEMP_HIGH" ? "fridge too warm" :
          (flags.length === 1 ? "needs" : "need") + " attention", lm.level,
        spark(h.map(function (f) { return (f.medicine || []).reduce(function (a, m) { return a + m.stock; }, 0); }), lm.level))
    ].join("");
  }

  /* ---------------- fridge forecast (an estimate, never a level) ---------------- */

  var FRIDGES = ["vaccine_fridge", "blood_fridge"];
  function forecastsNow() {
    if (!PR) return [];
    var h = history();
    if (!h.length) return [];
    return FRIDGES.map(function (id) { return PR.forecast(h, h.length - 1, id); }).filter(Boolean);
  }
  /* checked once against every recorded night */
  function forecastCheck() {
    if (!PR) return null;
    if (!S.fcCheck) S.fcCheck = PR.checkAll(S.order.map(function (id) { return { name: S.clinics[id].meta.clinic_name, frames: S.clinics[id].frames }; }));
    return S.fcCheck;
  }
  function fcState(f) {
    if (f.state === "out") return "Outside its safe range now - see the alarm";
    if (f.state === "normal") {
      var d = devOf(currentStatus(), f.id);
      return d && !d.powered ? "No power, but not warming yet" : d && d.running ? "Cooling normally" : "Resting - its thermostat will start cooling again";
    }
    return "";
  }
  function fcRow(f) {
    if (f.state !== "warming" && f.state !== "freezing")
      return '<div class="fc ok">' + icon("snow") + '<b class="fc-name">' + esc(f.label) + '</b><span class="fc-state">' + esc(fcState(f)) + "</span></div>";
    var span = isFinite(f.late) ? f.late : f.minutes * 2, max = Math.max(span, f.minutes) * 1.08 || 1;
    var x = function (m) { return Math.max(0, Math.min(100, m / max * 100)).toFixed(1) + "%"; };
    var lim = f.state === "warming" ? "until " + f.limit + " °C" : "until below " + f.limit + " °C";
    var rng = PR.rangeText(f);
    return '<div class="fc warn ' + f.state + '"><div class="fc-top">' + icon("snow") + '<b class="fc-name">' + esc(f.label) + "</b>" +
      '<span class="conf ' + f.confidence + '">Confidence ' + f.confidence + "</span></div>" +
      '<div class="fc-big"><b>' + esc(PR.fmtMinutes(f.minutes)) + "</b> <span>" + esc(lim) + "</span></div>" +
      '<div class="fc-bar" aria-hidden="true"><i class="fc-band" style="left:' + x(f.early) + ";width:calc(" + x(isFinite(f.late) ? f.late : max) + " - " + x(f.early) + ')"></i>' +
        '<i class="fc-best" style="left:' + x(f.minutes) + '"></i><span class="fc-now">now</span></div>' +
      (rng ? '<div class="fc-range">Range: ' + esc(rng) + "</div>" : "") +
      '<div class="fc-why"><span>' + esc(PR.CAUSE_WORDS[f.cause]) + "</span> · <span>" + (f.rate > 0 ? "warming " : "cooling ") + Math.abs(f.rate).toFixed(1) + " °C an hour</span></div>" +
      '<div class="muted small">From ' + f.basis.readings + " readings over the last " + f.basis.minutes + " min, if nothing changes.</div></div>";
  }
  function forecastCard() {
    var fs = forecastsNow();
    if (!fs.length) return "";
    var ck = forecastCheck();
    return '<div class="card-title">' + icon("thermo") + 'Fridge forecast <span class="est-tag">Estimate</span></div>' +
      '<div class="fc-list">' + fs.map(fcRow).join("") + "</div>" +
      '<p class="fc-foot muted small"><span>A straight-line estimate from the guardian\'s own readings, not a promise.</span>' +
      (ck && ck.crossed ? " <span>Checked on the " + ck.nights + " recorded nights (simulated): " + ck.held + " of " + ck.crossed +
        " estimates landed inside their range" + (ck.never ? "; " + ck.never + " times things changed first (power back, door closed)." : ".") + "</span>" : "") +
      (ck && ck.bestLead ? " <span>Earliest warning: " + esc(PR.fmtMinutes(ck.bestLead.minutes)) + " before the " + esc(ck.bestLead.fridge.toLowerCase()) + " left its range.</span>" : "") +
      "</p>";
  }

  function renderHome() {
    var st = withAcks(currentStatus());
    if (!st) return;
    var cs = clinicState(st), hist = history();
    renderEye(cs);
    var head = $("h-head");
    if (head.__en !== cs.head) { head.__en = cs.head; head.textContent = cs.head; }
    head.className = "eye-head " + cs.worst;
    $("n-name").textContent = st.clinic.name;
    $("n-clock").textContent = st.clock;
    setHtml("h-tiles", homeTiles(st, cs, hist));
    setHtml("h-forecast", forecastCard());
    setHtml("h-audit", auditCard());

    // wide screens: stat row, live clinic, trend, levels, insight
    var p = st.power || {};
    var alerts = (st.lifelines || []).filter(function (l) { return l.level !== "green" && !l.acked; }).length;
    var vf = devOf(st, "vaccine_fridge");
    var lc = cs.by.cold_chain || { level: "green" };
    setHtml("h-stats",
      '<article class="stat ' + cs.worst + '">' + icon("shield", "stat-ic") + '<div><div class="tile-lbl">Clinic status</div><div class="stat-val">' +
        (cs.worst === "green" ? "Safe" : cs.worst === "red" ? "Act now" : "Check") + '</div><div class="tile-sub">' +
        (cs.bad.length ? cs.bad.length + " of 4 lifelines need you" : "all four lifelines normal") + "</div></div></article>" +
      '<article class="stat ' + (cs.by.power || {}).level + '">' + icon("bolt", "stat-ic") + '<div><div class="tile-lbl">Power</div><div class="stat-val">' +
        (p.source === "battery" ? "Battery" : p.source === "grid" ? "Mains" : "None") + '</div><div class="tile-sub">battery ' + pct(p.battery_soc) + "</div></div></article>" +
      '<article class="stat ' + (alerts ? cs.worst : "green") + '">' + icon("alert", "stat-ic") + '<div><div class="tile-lbl">Alerts</div><div class="stat-val">' +
        alerts + '</div><div class="tile-sub">' + (alerts ? "not yet acknowledged" : "none waiting") + "</div></div></article>" +
      '<article class="stat ' + lc.level + '">' + icon("thermo", "stat-ic") + '<div><div class="tile-lbl">Cold chain</div><div class="stat-val">' +
        (vf && vf.temp_c !== null ? vf.temp_c.toFixed(1) + " °C" : "-") + '</div><div class="tile-sub">vaccine fridge, safe 2-8 °C</div></div></article>');

    var lines = (st.lifelines || []).slice().sort(function (a, b) { return C.levelRank(b.level) - C.levelRank(a.level); });
    setHtml("n-lifelines", lines.map(function (l) {
      var foot;
      if (l.level === "green") foot = "";
      else if (l.acked) foot = '<span class="acked-note">Acknowledged - still being watched</span>';
      else foot = '<button class="ack" data-source="' + esc(l.source) + '" data-code="' + esc(l.code) + '">Acknowledge</button>';
      return '<article class="life ' + l.level + (l.acked ? " acked" : "") + '">' +
        '<div class="life-top"><span class="life-label">' + esc(l.label) + '</span>' +
        '<span class="chip ' + l.level + '">' + C.levelWord(l.level) + '</span></div>' +
        '<div class="life-msg">' + esc(l.message) + '</div>' +
        (l.detail && l.level !== "green" && l.detail !== l.message ? '<div class="life-detail">' + esc(l.detail) + '</div>' : "") +
        (foot || l.alarms > 1 ? '<div class="life-foot">' + foot + (l.alarms > 1 ? '<span class="muted">+' + (l.alarms - 1) + ' more</span>' : "") + "</div>" : "") +
        "</article>";
    }).join(""));

    var evs = currentEvents().slice(-8).reverse();
    /* "power/GRID_LOST cleared after 340 min" reads as code; say it in words */
    var CLEAR_WORDS = { DOOR_OPEN: "door left open", SENSOR_FAULT: "sensor fault", SENSOR_STUCK: "thermometer stuck", TEMP_HIGH: "too warm", TEMP_LOW: "too cold",
      TREND: "temperature drifting", EXPIRED: "out-of-date medicine", FREEZE_EXPOSED: "medicine exposed to freezing",
      SUSPECT_PACK: "suspect medicine pack", PURITY: "low oxygen purity", BATTERY_LOW: "battery low", GRID_LOST: "mains power off",
      SURGE: "power surge", COOLING_FAULT: "fridge not cooling" };
    var SRC_WORDS = { blood_fridge: "Blood fridge", vaccine_fridge: "Vaccine fridge", medicine: "Medicine", oxygen: "Oxygen", power: "Power" };
    var plain = function (t) {
      var m = /^(\w+)\/([A-Z_]+) cleared after (\d+) min$/.exec(t || "");
      if (!m || !CLEAR_WORDS[m[2]]) return t;
      return "Resolved: " + (SRC_WORDS[m[1]] ? SRC_WORDS[m[1]] + " - " : "") + CLEAR_WORDS[m[2]] + " (after " + m[3] + " min)";
    };
    setHtml("n-events", evs.map(function (e) {
      return '<li class="k-' + esc(e.kind) + " s-" + esc(e.severity) + '"><time>' + esc(e.clock) + '</time><span class="dot"></span><span>' +
        esc(plain(e.text)) + "</span></li>";
    }).join("") || '<li><span></span><span></span><span class="muted">Nothing yet.</span></li>');

    // battery through the night so far
    var dur = st.duration_min || 720, tw = 400, th = 150, pad = 30, lvl = (cs.by.power || {}).level;
    var pts = hist.filter(function (f) { return f.power; }).map(function (f) {
      return [pad + f.sim_minute / dur * (tw - pad - 8), 10 + (1 - f.power.battery_soc) * (th - 34)];
    });
    var tr = '<path d="M' + pad + " 10H" + (tw - 8) + "M" + pad + " " + (10 + (th - 34) / 2) + "H" + (tw - 8) + "M" + pad + " " + (th - 24) + "H" + (tw - 8) + '" class="grid-l"/>' +
      '<text x="0" y="14" class="ax">100%</text><text x="6" y="' + (14 + (th - 34) / 2) + '" class="ax">50%</text><text x="12" y="' + (th - 20) + '" class="ax">0%</text>';
    [0, 0.25, 0.5, 0.75, 1].forEach(function (f) {
      tr += '<text x="' + (pad + f * (tw - pad - 8)).toFixed(0) + '" y="' + (th - 4) + '" class="ax" text-anchor="middle">' + C.clockFromMinute(st.start_of_day || 0, Math.round(f * dur)) + "</text>";
    });
    if (pts.length > 1) {
      var d = pts.map(function (q, i) { return (i ? "L" : "M") + q[0].toFixed(1) + " " + q[1].toFixed(1); }).join("");
      tr += '<path d="' + d + "L" + pts[pts.length - 1][0].toFixed(1) + " " + (th - 24) + "L" + pts[0][0].toFixed(1) + " " + (th - 24) + 'Z" class="trend-fill ' + lvl + '"/>' +
        '<path d="' + d + '" class="trend-line ' + lvl + '"/>' +
        '<circle cx="' + pts[pts.length - 1][0].toFixed(1) + '" cy="' + pts[pts.length - 1][1].toFixed(1) + '" r="4" class="trend-dot ' + lvl + '"/>';
    }
    setHtml("h-trend", tr);

    var o2 = devOf(st, "oxygen");
    var meds = st.medicine || [], okMeds = meds.filter(function (m) { return m.stock > m.reorder_at && !m.expired_units && !m.failed_packs; }).length;
    var rows = [
      ["bolt", "Battery", p.battery_soc || 0, pct(p.battery_soc), (cs.by.power || {}).level],
      ["o2", "Oxygen purity", o2 && o2.o2_purity ? o2.o2_purity / 100 : 0, o2 && o2.o2_purity ? Math.round(o2.o2_purity) + "%" : "-", (cs.by.oxygen || {}).level],
      ["pill", "Medicines above reorder level", meds.length ? okMeds / meds.length : 0, okMeds + " of " + meds.length, (cs.by.medicine || {}).level],
      ["snow", "Cold chain", lc.level === "green" ? 1 : lc.level === "amber" ? 0.5 : 0.15, lc.level === "green" ? "in range" : C.levelWord(lc.level), lc.level]
    ];
    setHtml("h-levels", rows.map(function (r) {
      return '<div class="lvl">' + icon(r[0]) + '<span class="lvl-name">' + esc(r[1]) + '</span><span class="lvl-bar"><i class="' + r[4] + '" style="width:' +
        Math.round(Math.max(0.03, Math.min(1, r[2])) * 100) + '%"></i></span><b class="' + r[4] + '">' + esc(r[3]) + "</b></div>";
    }).join(""));

    var ins = cs.worst === "green" ? "All four lifelines are normal." +
      (p.source === "battery" && p.runtime_h ? " The battery would carry the protected machines for about " + (p.runtime_h > 48 ? "48+" : p.runtime_h.toFixed(1)) + " hours." : "") :
      C.topProblem(st) + ".";
    setHtml("h-insight", icon("alert") + "<b>Insight:</b> <span>" + esc(ins) + "</span>");
    $("h-live-sub").textContent = "· " + st.clock;
    if (isWide()) drawIso("h", st, true);
  }

  function isWide() { return window.matchMedia ? window.matchMedia("(min-width: 1100px)").matches : false; }

  /* ---------------- 2 power cut: the clinic at night ---------------- */

  var ISO = {};
  function drawIso(key, st, compact) {
    var svg = $(key + "-iso");
    if (!svg || !window.CGIso) return;
    if (!ISO[key]) ISO[key] = window.CGIso.make(svg, { compact: compact });
    var now = Date.now(), cut = {};
    Object.keys(S.cutUntil).forEach(function (id) { if (S.cutUntil[id] > now) cut[id] = true; });
    ISO[key].update(st, { cut: cut });
  }

  var SCENE = null;
  function drawScene(st) {
    var box = $("p-scene");
    if (!box || !window.CGScene) return;
    if (!SCENE) SCENE = window.CGScene.make(box);
    var now = Date.now(), cut = {};
    Object.keys(S.cutUntil).forEach(function (id) { if (S.cutUntil[id] > now) cut[id] = true; });
    SCENE.update(st, { cut: cut });
  }

  function gridLostClock() {
    if (S.mode === "live") return S.liveGridLost;
    var r = replayStatus(S.selected, S.t, false);
    if (!r) return null;
    var i = r.index;
    while (i > 0 && r.clinic.frames[i - 1].power && r.clinic.frames[i - 1].power.source === "battery") i--;
    return r.clinic.frames[i].clock;
  }

  function renderPower() {
    var st = currentStatus();
    if (!st) return;
    var p = st.power || {}, now = Date.now();
    var changes = C.loadChanges(S.prevPower, st);
    changes.cut.forEach(function (id) { S.cutUntil[id] = now + 2400; });
    changes.back.forEach(function (id) { delete S.cutUntil[id]; });
    drawScene(st);

    var onBat = p.source === "battery", surge = !!(p.isolated || (p.grid_v && p.grid_v > 260));
    var banner;
    if (surge) banner = '<b class="t">' + esc(st.clock) + '</b> - <span class="amber">Surge on the grid (' + Math.round(p.grid_v || 0) + ' V).</span> The guardian has cut the clinic off the grid and runs it on the battery.';
    else if (onBat) banner = '<b class="t">' + esc(gridLostClock() || st.clock) + '</b> - <span class="green">Grid power lost.</span> Guardian protecting life-critical equipment.';
    else if (p.source === "grid") banner = '<b class="t">' + esc(st.clock) + '</b> - Mains power on' +
      (C.fridgeAlert(st, "vaccine_fridge") || C.fridgeAlert(st, "blood_fridge") ? " and the battery is " + ((p.battery_soc || 0) < 0.999 ? "charging" : "full") + "." :
        ". Every machine is running and the battery is " + ((p.battery_soc || 0) < 0.999 ? "charging." : "full."));
    var bfa = C.fridgeAlert(st, "vaccine_fridge") || C.fridgeAlert(st, "blood_fridge");
    if (bfa) banner += ' <span class="' + bfa.level + '">' + esc(bfa.message) + ".</span>";
    else banner = '<b class="t">' + esc(st.clock) + '</b> - <span class="red">No power source.</span>';
    setHtml("p-banner", icon("shield", "banner-logo") + '<div class="banner-txt">' + banner + "</div>");

    var loads = (st.loads || []).filter(function (l) { return l.id !== "guardian"; })
      .slice().sort(function (a, b) { return a.tier_n - b.tier_n; });
    var n = 0;
    setHtml("p-prio", loads.map(function (l) {
      var prot = l.tier === "life-support" || l.tier === "cold-chain";
      var state = l.on ? "ON" : l.coasting ? "RESTING" : "CUT";
      var cls = l.on ? (prot && onBat ? "on prio" : "on") : l.coasting ? "coast" : "cut";
      var why = l.on ? (prot ? "protected - " + l.tier.replace("-", " ") : l.tier) : l.coasting ? "fridge holds its cold, power saved" : l.why;
      var fa = C.fridgeAlert(st, l.id);
      if (fa) { cls += " alert " + fa.level; why = fa.message; state = fa.warm ? "TOO WARM" : "TOO COLD"; }
      // an X only when triage has really cut it; other loads get a neutral dot
      var mark = prot ? String(++n) : !l.on && !l.coasting ? "×" : '<i class="dot-n"></i>';
      return '<li class="' + cls + '"><span class="pn">' + mark + '</span><span class="pl"><b>' + esc(l.label) +
        "</b><small>" + esc(why) + '</small></span><span class="ps">' + state + "</span></li>";
    }).join(""));

    var hrs = p.runtime_h !== null && p.runtime_h !== undefined ? (p.runtime_h > 48 ? "48+" : p.runtime_h.toFixed(1)) : null;
    var main = onBat ? '<span class="big">' + (hrs || "-") + "</span> hours protected" :
      p.source === "grid" ? '<span class="big">' + Math.round((p.battery_soc || 0) * 100) + "%</span> charged, standing by" : '<span class="big">0</span> hours';
    var soc = p.battery_soc || 0;
    setHtml("p-battery",
      '<div class="bb-left">' + icon("battery", "bb-ic " + (soc < 0.25 ? "red" : soc < 0.5 ? "amber" : "green")) +
      '<div><div class="tile-lbl">Battery ' + pct(soc) + (p.load_w ? " · " + Math.round(p.load_w) + " W in use" : "") +
      (p.solar_w > 1 ? " · solar " + Math.round(p.solar_w) + " W" : "") + '</div><div class="bb-main">' + main + "</div></div></div>" +
      '<div class="bb-right">' + icon("shield", "bb-logo") + '<div><b>Clinic Guardian</b><div class="green small">Keeping critical care online</div></div>' +
      '<svg class="pulse" viewBox="0 0 120 30"><path d="M0 15H38L44 5L52 25L58 10L63 15H120"/></svg></div>');

    var cap = "";
    var MACH = window.CGIso ? window.CGIso.MACHINES : {};
    var lbl = function (id) { return MACH[id] ? MACH[id].label : id; };
    if (changes.cut.length) {
      var why = (st.loads || []).filter(function (l) { return l.id === changes.cut[0]; })[0];
      cap = "<b>Cut by triage:</b> " + esc(changes.cut.map(lbl).join(", ")) + (why && why.why ? " - " + esc(why.why) : "") + ". The power goes to oxygen, the incubator and the fridges.";
    } else if (changes.back.length) {
      cap = "<b>Power back:</b> " + esc(changes.back.map(lbl).join(", ")) + ".";
    }
    if (cap) { S.lastCaption = cap; S.captionAt = now; }
    if (S.lastCaption && now - S.captionAt > 9000) S.lastCaption = "";
    setHtml("m-caption", S.lastCaption || "");
    S.prevPower = st;
  }

  /* ---------------- 3 district ---------------- */

  var SAT = { d3: undefined };
  function satFor(key, boxId, onClinic) {
    if (SAT[key] !== undefined) return SAT[key];
    var box = $(boxId);
    if (!box || !window.CGSatMap || !window.CG_DISTRICT) { SAT[key] = null; return null; }
    box.hidden = false;
    if (!box.clientWidth) { box.hidden = true; return null; }
    SAT[key] = window.CGSatMap.make(box, { onClinic: onClinic }) || window.CGSatMap.makeStill(box, { onClinic: onClinic });
    if (!SAT[key]) box.hidden = true;
    return SAT[key];
  }

  var NET_POS = [[130, 70], [270, 55], [150, 205], [70, 140], [345, 150]];
  (function () {
    var D = window.CG_DISTRICT;
    if (!D || !D.clinics.every(function (c) { return typeof c.lat === "number"; })) return;
    var lat = D.clinics.map(function (c) { return c.lat; }), lon = D.clinics.map(function (c) { return c.lon; });
    var la0 = Math.min.apply(null, lat), la1 = Math.max.apply(null, lat);
    var lo0 = Math.min.apply(null, lon), lo1 = Math.max.apply(null, lon);
    NET_POS = D.clinics.map(function (c) {
      return [Math.round(50 + (c.lon - lo0) / ((lo1 - lo0) || 1) * 300), Math.round(30 + (la1 - c.lat) / ((la1 - la0) || 1) * 175)];
    });
  })();

  function openClinic(id) {
    if (!S.clinics[id]) return;
    if (S.mode === "replay") selectClinic(id, false);
    showView("home");
  }

  // tonight's state of every recorded clinic (the replays)
  function tonightList() {
    var list = [];
    if (S.mode === "live" && S.live) list.push({ id: "live", status: S.live, live: true });
    S.order.forEach(function (id) {
      var r = S.mode === "live" ? replayStatus(id, S.districtT || 0, true) : replayStatus(id, S.t, id !== S.selected);
      if (r) list.push({ id: id, status: withAcks(r.status), live: false });
    });
    return C.sortClinics(list);
  }

  var RISK = { red: "HIGH", amber: "MEDIUM", green: "LOW" };
  function coverTxt(D, c) {
    return c.stock === 0 ? D.items[c.item].name + " out" :
      D.items[c.item].name + " " + (c.cover >= 99 ? "99+" : c.cover.toFixed(c.cover < 10 ? 1 : 0)) + " days";
  }

  function coordTxt(lat, lon) {
    return Math.abs(lat).toFixed(4) + "° " + (lat < 0 ? "S" : "N") + ", " + Math.abs(lon).toFixed(4) + "° " + (lon < 0 ? "W" : "E");
  }

  function renderDistrict() {
    var D = window.CG_DISTRICT;
    if (!D) {
      setHtml("d-list", '<div class="muted">No district month found (dashboard/data/district.js). Run <code>make district</code>.</div>');
      return;
    }
    var day = Math.max(0, Math.min(D.days - 1, Math.floor(S.dDay)));
    var R = D[S.dRun];
    var v = C.districtDay(D, S.dRun, day);
    $("d3-day").max = D.days - 1;
    if (String($("d3-day").value) !== String(day)) $("d3-day").value = day;
    $("d3-date").textContent = v.date + " (simulated)";
    $("d3-daynum").textContent = "day " + (day + 1) + " of " + D.days;
    $("d3-play").textContent = S.dPlaying ? "❚❚" : "▶";
    document.querySelectorAll(".dist-controls .seg button").forEach(function (b) {
      b.setAttribute("aria-pressed", b.dataset.run === S.dRun ? "true" : "false");
    });

    // clinics by risk
    var rows = v.rows.map(function (r) {
      var low = null;
      r.cells.forEach(function (c) { if (!low || c.cover < low.cover) low = c; });
      var alerts = R.alerts.filter(function (a) { return a.day <= day && a.clinic === r.clinic; }).length;
      var series = [];
      for (var d = 0; d <= day; d++) {
        var m = Infinity;
        for (var ii = 0; ii < D.items.length; ii++) m = Math.min(m, R.cover10[d][r.clinic][ii] / 10);
        series.push(Math.min(m, 30));
      }
      return { r: r, low: low, alerts: alerts, series: series };
    }).sort(function (a, b) {
      return C.levelRank(b.r.level) - C.levelRank(a.r.level) || a.low.cover - b.low.cover;
    });
    setHtml("d-list", rows.map(function (x, i) {
      var c = D.clinics[x.r.clinic];
      return '<button class="clinic-card ' + x.r.level + '" data-clinic="' + esc(c.id) + '"><span class="rank">' + (i + 1) + "</span>" +
        '<span class="cc-main"><span class="cc-name">' + simName(c.name) + '</span><span class="cc-sub">Warnings: ' + x.alerts +
        " · Lowest: " + esc(coverTxt(D, x.low)) + '</span><span class="cc-geo">' + esc(coordTxt(c.lat, c.lon)) +
        '</span></span><span class="cc-right"><span class="risk ' + x.r.level + '">' + RISK[x.r.level] + "</span>" +
        spark(x.series, x.r.level, 70, 22) + "</span></button>";
    }).join(""));

    // map: satellite where the browser can draw it, else the plain drawing
    var m = satFor("d3", "d3-sat", function (id) { openClinic(id); });
    if (m) {
      $("d3-map").style.display = "none";
      setHtml("d3-sat-why", "");
      m.update({
        clinics: v.rows.map(function (r) {
          var c = D.clinics[r.clinic], low = null;
          r.cells.forEach(function (x) { if (!low || x.cover < low.cover) low = x; });
          return { id: c.id, name: c.short + " (sim.)", lat: c.lat, lon: c.lon, level: r.level, label: low ? coverTxt(D, low) : "" };
        }),
        moves: v.transfers.map(function (t) {
          var a = D.clinics[t.from], b = D.clinics[t.to];
          var it = D.items[t.item];
          return { from: [a.lon, a.lat], to: [b.lon, b.lat], qty: t.qty, what: it.unit + " " + it.name, fromName: a.short, toName: b.short };
        })
      });
    } else {
      var svg = '<defs><marker id="d3-arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">' +
        '<path d="M0 0L10 5L0 10z" fill="#2ee6b0"/></marker></defs>', i, j;
      for (i = 0; i < D.clinics.length; i++)
        for (j = i + 1; j < D.clinics.length; j++)
          if (D.clinics[i].km[j] <= 22)
            svg += '<line class="road" x1="' + NET_POS[i][0] + '" y1="' + NET_POS[i][1] + '" x2="' + NET_POS[j][0] + '" y2="' + NET_POS[j][1] + '"/>';
      v.transfers.forEach(function (t) {
        var f = NET_POS[t.from], to = NET_POS[t.to];
        var dx = to[0] - f[0], dy = to[1] - f[1], len = Math.sqrt(dx * dx + dy * dy) || 1;
        var x1 = f[0] + dx / len * 16, y1 = f[1] + dy / len * 16, x2 = to[0] - dx / len * 18, y2 = to[1] - dy / len * 18;
        var mx = (x1 + x2) / 2 - dy / len * 14, my = (y1 + y2) / 2 + dx / len * 14;
        svg += '<path class="move" marker-end="url(#d3-arrow)" d="M' + x1.toFixed(1) + " " + y1.toFixed(1) + "Q" + mx.toFixed(1) + " " + my.toFixed(1) +
          " " + x2.toFixed(1) + " " + y2.toFixed(1) + '"/><text class="qty" x="' + mx.toFixed(1) + '" y="' + my.toFixed(1) + '" text-anchor="middle">' + t.qty + "</text>";
      });
      v.rows.forEach(function (r) {
        var q = NET_POS[r.clinic];
        svg += '<circle class="node ' + r.level + '" cx="' + q[0] + '" cy="' + q[1] + '" r="11"/>' +
          '<text x="' + q[0] + '" y="' + (q[1] + 27) + '" text-anchor="middle">' + esc(r.name) + "</text>";
      });
      setHtml("d3-map", svg);
    }
    setHtml("d3-moves", v.transfers.map(function (t) {
      return '<div class="move-card">' + icon("truck") + "<span><b>" + t.qty + " " + esc(D.items[t.item].unit) + " of " + esc(D.items[t.item].name) +
        "</b> - " + esc(D.clinics[t.from].short) + " to " + esc(D.clinics[t.to].short) + "<small>" + esc(t.reason) + "</small></span></div>";
    }).join("") || '<div class="move-card quiet">' + icon("truck") + "<span>" + (S.dRun === "without_network" ?
      "Alone: no clinic knows what the others have." : "No transfers needed tonight.") + "</span></div>");

    // unusual rise: the outbreak signal, from the simulated daily use
    var ob = null;
    R.alerts.forEach(function (a) { if (a.kind === "OUTBREAK" && !ob) ob = a; });
    if (!ob) D.with_network.alerts.forEach(function (a) { if (a.kind === "OUTBREAK" && !ob) ob = { clinic: a.clinic, item: a.item, day: 99 }; });
    var ocl = ob ? ob.clinic : 0, oit = ob ? ob.item : 0;
    var normal = D.clinics[ocl].normal[oit] || 1;
    var ratios = [];
    for (var dd = 0; dd <= day; dd++) ratios.push(D.demand[dd][ocl][oit] / normal);
    var seen = ob && ob.day <= day;
    var cw = 260, ch = 96, maxR = Math.max(3, Math.max.apply(null, ratios.concat([1])));
    var ry = function (r) { return (ch - 14 - r / maxR * (ch - 24)).toFixed(1); };
    var line = ratios.map(function (r, i) {
      return (i ? "L" : "M") + (10 + i / (D.days - 1) * (cw - 20)).toFixed(1) + " " + ry(r);
    }).join("");
    var last = ratios[ratios.length - 1];
    setHtml("d-rise",
      '<div class="rise-head ' + (seen ? "amber" : "") + '">' + icon("alert") + "<b>" + (seen ? "Unusual rise" : "Watching for unusual rises") + "</b></div>" +
      '<div class="rise-txt">' + (seen ? esc(ob.text) : esc(D.items[oit].name) + " use at " + esc(D.clinics[ocl].short) + " (simulated) today: " + last.toFixed(1) + "x its normal level.") + "</div>" +
      '<svg viewBox="0 0 ' + cw + " " + ch + '" class="rise-chart"><path d="M10 ' + ry(1) + "H" + (cw - 10) + '" class="grid-l"/><path d="M10 ' + ry(2) + "H" + (cw - 10) + '" class="grid-l warn"/>' +
      '<text x="' + (cw - 10) + '" y="' + (+ry(2) - 3) + '" text-anchor="end" class="ax">2x normal</text><text x="' + (cw - 10) + '" y="' + (+ry(1) - 3) + '" text-anchor="end" class="ax">normal</text>' +
      '<path d="' + line + '" class="rise-line"/>' +
      '<text x="10" y="' + (ch - 2) + '" class="ax">' + esc(D.dates[0]) + '</text><text x="' + (cw - 10) + '" y="' + (ch - 2) + '" text-anchor="end" class="ax">' + esc(D.dates[D.days - 1]) + "</text></svg>" +
      '<div class="rise-badge">' + last.toFixed(1) + "x today</div>");

    var w = C.districtDay(D, "with_network", day), a = C.districtDay(D, "without_network", day);
    var ws = D.with_network.summary, as = D.without_network.summary;
    var warnSoFar = R.alerts.filter(function (x) { return x.day <= day; }).length;
    setHtml("d-overview",
      '<div class="card-title">District overview</div><div class="ovw" id="d3-cmp">' +
      "<div><b>" + D.clinics.length + "</b><span>clinics (simulated)</span></div>" +
      '<div><b class="' + (warnSoFar ? "amber" : "green") + '">' + warnSoFar + "</b><span>warnings so far</span></div>" +
      '<div><b class="' + (v.outDays ? "red" : "green") + '">' + v.outDays + "</b><span>days a medicine ran out</span></div></div>" +
      '<div class="cmp">Doses not given so far: <b>' + w.turnedAway + "</b> with the network, <b>" + a.turnedAway + "</b> alone. Units expired in the month: <b>" +
      ws.expired + "</b> with the network, <b>" + as.expired + "</b> alone.</div>");

    // bottom strip
    var totals = D.items.map(function (it, ii) {
      var s = 0;
      for (var ci = 0; ci < D.clinics.length; ci++) s += R.stock[day][ci][ii];
      return "<span><b>" + num(s) + "</b> " + esc(it.unit) + " " + esc(it.name) + "</span>";
    }).join("");
    var tl = tonightList(), coldOk = tl.filter(function (c) { return lifeline(c.status, "cold_chain").level === "green"; }).length;
    setHtml("d-strip",
      '<div class="strip-cell">' + icon("shield", "strip-logo") + "<div><b>Zeesoo Health Command</b><small>Chiweshe, Mazowe District</small></div></div>" +
      '<div class="strip-cell">' + icon("pill") + '<div><small>Medicine in the district</small><div class="totals">' + totals + "</div></div></div>" +
      '<div class="strip-cell">' + icon("truck") + "<div><small>Transfers tonight</small><b>" + v.transfers.length + "</b></div></div>" +
      '<div class="strip-cell">' + icon("thermo") + '<div><small>Cold chain tonight</small><b class="' + (coldOk === tl.length ? "green" : "amber") + '">' +
        coldOk + " of " + tl.length + " clinics OK</b></div></div>");

    setHtml("d-tonight", tl.map(function (c) {
      var cs = clinicState(c.status);
      return '<button class="night-card ' + cs.worst + '" data-clinic="' + esc(c.id) + '"><span class="nc-dot"></span><span class="nc-name">' +
        simName(c.status.clinic.name) + '</span><span class="nc-top">' + esc(cs.worst === "green" ? "Recorded night: nothing needs action" : C.topProblem(c.status)) + '</span><span class="nc-clock">' + esc(c.status.clock) +
        (c.live ? " · LIVE" : "") + "</span></button>";
    }).join(""));

    setHtml("d3-alerts", v.alerts.slice(0, 6).map(function (al) {
      return '<li class="' + esc(al.kind) + '"><span class="when">' + esc(D.dates[al.day]) + "</span><b>" +
        esc(al.kind === "OUTBREAK" ? "Early warning" : al.kind === "RAN_OUT" ? "Ran out" : "Emergency delivery") +
        "</b> " + esc(al.text) + "</li>";
    }).join("") || '<li class="muted">None yet.</li>');
    var th = "<tr><th></th>" + D.items.map(function (it) { return "<th>" + esc(it.name) + "</th>"; }).join("") + "</tr>";
    setHtml("d3-table", th + v.rows.map(function (r) {
      return "<tr><th>" + esc(r.name) + "</th>" + r.cells.map(function (c) {
        var txt = c.stock === 0 ? "out" : c.cover >= 99 ? "99+" : c.cover.toFixed(c.cover < 10 ? 1 : 0);
        return '<td class="' + c.level + '" title="' + c.stock + " " + esc(D.items[c.item].unit) + ' on hand">' + txt + "</td>";
      }).join("") + "</tr>";
    }).join(""));
    $("d3-note").textContent = D.note + " Day 1 is " + D.dates[0] + ".";
  }

  /* ---------------- 4 medicine store ---------------- */

  function expiryLevel(days) { return days <= 30 ? "red" : days <= 90 ? "amber" : "green"; }

  /* the badge and the sentence under it come from the same number */
  function medExpiry(m) {
    if (m.expired_units) return { level: "red", badge: "Expired", text: m.expired_units + " " + (m.unit || "units") + " out of date - take off the shelf" };
    var lots = (m.lots || []).filter(function (l) { return l.qty > 0; });
    if (!lots.length) return { level: m.stock === 0 ? "red" : "green", badge: "-", text: "no batches in stock" };
    var first = lots.slice().sort(function (a, b) { return a.days_left - b.days_left; })[0];
    return { level: expiryLevel(first.days_left), badge: first.days_left + "d", days: first.days_left,
             text: (first.days_left === 0 ? "0 days: the earliest batch expires today" : first.days_left + (first.days_left === 1 ? " day" : " days") + " to the earliest expiry") + " (lot " + first.lot + ")" };
  }

  function renderMedicine() {
    var st = currentStatus();
    if (!st) return;
    setHtml("s-name", simName(st.clinic.name) + " · " + esc(st.clock));
    var meds = st.medicine || [];
    var store = st.store || { scans: 0, scans_failed: 0, notes: 0, recent_scans: [] };
    var bad = (store.recent_scans || []).filter(function (x) { return x.result !== "GENUINE"; });
    var cards = bad.slice(-2).reverse().map(function (x) {
      return '<article class="med alarm"><div class="alarm-top">' + icon("alert") + "<b>Batch not recognised - do not dispense</b></div>" +
        '<div class="alarm-msg">Possible falsified medicine. Keep it aside for the pharmacist.</div>' +
        '<div class="alarm-meta">' + esc(x.item || "Unknown product") + (x.lot ? " · lot " + esc(x.lot) : "") + "<br>" +
        "Pack code " + esc(x.serial || "-") + " · " + esc(C.scanWord(x.result)) + "<br>Scanned " + esc(C.clockFromMinute(st.start_of_day || 0, x.minute)) + "</div>" +
        icon("scan", "alarm-scan") + "</article>";
    });
    // a fridge out of range: the same level and sentence as Home and Power
    ["vaccine_fridge", "blood_fridge"].forEach(function (id) {
      var fa = C.fridgeAlert(st, id), d = devOf(st, id);
      if (!fa) return;
      cards.unshift('<article class="med alarm fridge ' + fa.level + '"><div class="alarm-top">' + icon("thermo") + "<b>" + esc(fa.message) + "</b></div>" +
        '<div class="alarm-meta">' + (d && d.temp_c !== null ? d.temp_c.toFixed(1) + " °C now, safe " + d.safe_lo + "-" + d.safe_hi + " °C<br>" : "") +
        "Out of range since " + esc(fa.since) + "</div></article>");
    });
    meds.forEach(function (m) {
      var ex = medExpiry(m);
      var sh = C.stockShare(m);
      var stockLvl = m.stock === 0 ? "red" : m.stock <= m.reorder_at ? "amber" : "green";
      var stockTxt = m.stock === 0 ? "Out of stock" : m.stock <= m.reorder_at ? "Low - reorder at " + m.reorder_at : "Reorder at " + m.reorder_at;
      var risk = C.medAtRisk(st, m);
      var extra = (risk ? '<div class="med-risk ' + risk.level + '">' + esc(risk.text) + "</div>" : "") +
        (m.freeze_exposed ? '<div class="med-warn">May have frozen - shake test before use</div>' :
        m.heat_exposed ? '<div class="med-warn">Got too warm - check before use</div>' :
        m.failed_packs ? '<div class="med-warn">' + m.failed_packs + " suspect pack set aside</div>" : "");
      cards.push('<article class="med' + (risk ? " risk " + risk.level : extra ? " red" : "") + '"><div class="med-top"><div><div class="med-name">' + esc(m.name) +
        '</div><div class="med-use">' + esc(m.use) + " · " + (m.store === "shelf" ? "shelf" : m.store === "blood_fridge" ? "blood fridge" : "vaccine fridge") + '</div></div><span class="badge-d ' + ex.level + '">' +
        esc(ex.badge) + '</span></div><div class="med-stock"><small>Stock</small><b>' + num(m.stock) + "</b> " + esc(m.unit || "") +
        ' <span class="muted">of ' + num(sh.full) + "</span></div>" +
        '<div class="bar" title="against a full level of ' + sh.full + '"><i class="' + stockLvl + '" style="width:' + Math.round(Math.max(sh.share > 0 ? 0.02 : 0, sh.share) * 100) + '%"></i></div>' +
        '<div class="med-line ' + stockLvl + '"><span>' + esc(stockTxt) + '</span><span class="muted"> · </span><span class="muted">full at ' + num(sh.full) + "</span></div>" +
        '<div class="med-exp ' + ex.level + '">' + icon("thermo") + "<span>" + esc(ex.text) + "</span></div>" + extra + "</article>");
    });
    setHtml("s-items", cards.join(""));

    setHtml("s-cold", ["vaccine_fridge", "blood_fridge"].map(function (id) {
      var d = devOf(st, id);
      if (!d) return "";
      var t = d.temp_c, ok = t !== null && t >= d.safe_lo && t <= d.safe_hi;
      var word = t === null ? "no reading" : ok ? "OK" : t < d.safe_lo ? "Too cold" : "Too warm";
      var fa = C.fridgeAlert(st, id);
      var inside = meds.filter(function (m) { return m.store === id; }).map(function (m) { return m.name.replace(" vaccine", ""); });
      return '<div class="cold ' + (fa ? fa.level : ok ? "green" : "amber") + '">' + icon("snow") + '<div><div class="cold-name">' + esc(d.label) +
        '</div><div class="cold-val"><b>' + (t === null ? "-" : t.toFixed(1) + " °C") + "</b> " + word + ' <span class="muted">(safe ' + d.safe_lo + "-" + d.safe_hi + " °C)</span></div>" +
        (inside.length ? '<div class="muted small">' + esc(inside.join(", ")) + "</div>" : "") + coldForecast(id) + "</div></div>";
    }).join(""));
    $("s-scan-sum").textContent = store.scans + " packs scanned tonight, " + store.scans_failed + " failed · " +
      store.notes + " signed delivery note" + (store.notes === 1 ? "" : "s");
    setHtml("s-scans", (store.recent_scans || []).slice().reverse().map(function (x) {
      var good = x.result === "GENUINE";
      return "<li><time>" + esc(C.clockFromMinute(st.start_of_day || 0, x.minute)) + "</time><span>" +
        esc(x.item || "unknown product") + (x.lot ? ' <span class="muted">lot ' + esc(x.lot) + "</span>" : "") +
        '</span><span class="tag ' + (good ? "ok" : "bad") + '">' + esc(C.scanWord(x.result)) + "</span></li>";
    }).join("") || '<li><span></span><span class="muted">No deliveries scanned yet.</span><span></span></li>');
    var lg = st.ledger || {};
    setHtml("s-trail", icon("shield", "trail-logo") + "<span><b>Tamper-proof record trail</b><small>" + (lg.entries || 0) +
      " sealed entries tonight · last at " + esc(st.clock) + ' · sealed by the guardian, not signed by a person</small></span><span class="trail-go">Cold chain proof ›</span>');
  }

  function coldForecast(id) {
    var f = forecastsNow().filter(function (x) { return x.id === id; })[0];
    if (!f || (f.state !== "warming" && f.state !== "freezing")) return "";
    return '<div class="cold-fc ' + f.state + '"><span class="est-tag">Estimate</span> <span>' +
      esc((f.state === "warming" ? "Passes " : "Below ") + f.limit + " °C in about " + PR.fmtMinutes(f.minutes)) + "</span> " +
      '<span class="conf ' + f.confidence + '">Confidence ' + f.confidence + "</span></div>";
  }

  /* ---------------- 5 Guardian Operations: approvals + SMS (simulated) ---------------- */

  var OPS = window.CGOps;
  var LANG_NAMES = { en: "English", sn: "Shona", nd: "isiNdebele" };

  function nurseLang() {
    if (!S.nurseLang) S.nurseLang = (window.CGI18n && window.CGI18n.lang) || "en";
    return S.nurseLang;
  }
  /* the nurse's language file, loaded once; English until it arrives */
  function nurseTr(lang) {
    if (lang === "en" || !window.CGI18n) return null;
    S.opsDict = S.opsDict || {};
    if (S.opsDict[lang]) return S.opsDict[lang] === "none" ? null : function (s) { return window.CGI18n.tr(S.opsDict[lang], s); };
    if (S.opsDict[lang] === undefined && window.CGI18n.load) {
      S.opsDict[lang] = null;
      window.CGI18n.load(lang).then(function (d) { S.opsDict[lang] = window.CGI18n.compile(d, lang); render(); })
        .catch(function () { S.opsDict[lang] = "none"; });
    }
    return null;
  }
  function opsNow() { var st = currentStatus(); return st ? st.sim_minute : 0; }
  /* decisions made later in a replay than where it now stands don't count yet */
  function opsDecisions(now) {
    var d = {};
    Object.keys(S.decisions || {}).forEach(function (k) { if (S.decisions[k].minute <= now) d[k] = S.decisions[k]; });
    return d;
  }
  function opsState() {
    var st = currentStatus();
    if (!OPS || !st) return null;
    var now = st.sim_minute, lang = nurseLang();
    var dec = opsDecisions(now);
    var box = OPS.inbox(OPS.proposals(st, forecastsNow()), dec);
    var texts = OPS.nurseTexts(currentEvents(), st.clinic.name, lang, nurseTr(lang)).concat(OPS.approvedTexts(dec));
    var log = OPS.deliver(texts, S.gaps, now).sort(function (a, b) { return b.minute - a.minute || (a.id < b.id ? 1 : -1); });
    return { st: st, now: now, lang: lang, box: box, log: log, sum: OPS.summary(log), signal: OPS.signalOn(S.gaps) };
  }
  function smsStatus(m) {
    if (m.status === "waiting") return '<span class="tag wait">Waiting for signal</span>';
    if (m.status === "sent_late") return '<span class="tag late">Sent ' + m.late + " min late</span>";
    return '<span class="tag ok">Sent</span>';
  }
  function smsBody(text) { return esc(text).replace(/\n/g, "<br>"); }

  function renderTabBadge() {
    var b = $("tab-badge");
    if (!b) return;
    var o = opsState(), n = o ? o.box.waiting.length : 0;
    b.hidden = !n;
    if (b.dataset.n !== String(n)) { b.dataset.n = String(n); b.textContent = String(n); }
  }

  function renderInbox() {
    var o = opsState();
    if (!o) return;
    setHtml("o-name", simName(o.st.clinic.name) + " · " + esc(o.st.clock));
    var w = o.box.waiting;
    setHtml("o-count", w.length ? '<span class="count">' + w.length + "</span>" : "");
    setHtml("o-waiting", w.map(function (p) {
      var lvl = p.severity === "CRITICAL" ? "red" : "amber";
      return '<article class="prop ' + lvl + '"><div class="prop-top">' + icon(lvl === "red" ? "bang" : "alert") + "<b>" + esc(p.title) + "</b></div>" +
        '<div class="prop-why">' + esc(p.why) + "</div>" +
        '<div class="prop-to"><span>To:</span> <span>' + esc(p.role) + '</span> <span class="simtag">(fictional)</span></div>' +
        '<div class="prop-msg" translate="no">' + esc(p.body) + "</div>" +
        '<div class="prop-meta"><span>Message in English</span> · <span>' + p.segments + " SMS</span></div>" +
        '<div class="prop-act"><button class="btn-approve" data-act="approve" data-id="' + esc(p.id) + '">' + icon("check") + "<span>Approve and send</span></button>" +
        '<button class="btn-dismiss" data-act="dismiss" data-id="' + esc(p.id) + '">Dismiss</button></div></article>';
    }).join("") || '<div class="prop-none">' + icon("shieldok") + "<span>Nothing waiting. The guardian has nothing to ask anyone outside the clinic right now.</span></div>");
    var sent = {};
    o.log.forEach(function (m) { if (m.kind === "approved") sent[m.id.slice(1)] = m; });
    setHtml("o-done", o.box.done.map(function (d) {
      var m = sent[d.p.id];
      var how = d.state === "dismissed" ? '<span class="tag dim">Dismissed</span>' : m ? smsStatus(m) : '<span class="tag ok">Approved</span>';
      return '<div class="done-row ' + d.state + '"><time>' + esc(d.clock) + "</time><span>" + esc(d.p.title) + "</span>" + how + "</div>";
    }).join("") || '<div class="muted small">No decisions yet.</div>');

    document.querySelectorAll("#o-lang button").forEach(function (b) {
      b.setAttribute("aria-pressed", b.dataset.lang === o.lang ? "true" : "false");
    });
    var sig = $("o-signal");
    sig.setAttribute("aria-pressed", o.signal ? "true" : "false");
    setHtml("o-signal", icon("signal") + "<span>" + (o.signal ? "Phone signal on" : "No phone signal") + "</span>");
    var s = o.sum;
    setHtml("o-sum", "<span>" + s.sent + " sent (" + s.segments + " SMS)</span> · <span>" + s.waiting + " waiting for signal</span>" +
      (s.late ? " · <span>" + s.late + " sent late, worst " + s.worstLate + " min</span>" : ""));
    setHtml("o-log", o.log.slice(0, 40).map(function (m) {
      return '<li class="sms ' + m.status + (m.kind === "approved" ? " out" : "") + '"><div class="sms-top"><time>' + esc(m.clock) + '</time><span class="sms-to"><span>To:</span> <span>' +
        esc(m.role) + "</span></span>" + smsStatus(m) + "</div>" +
        '<div class="sms-body" translate="no">' + smsBody(m.body) + "</div>" +
        '<div class="sms-meta"><span translate="no">' + esc(m.lang.toUpperCase()) + "</span> · <span>" + m.segments + " SMS, " + m.chars + " characters</span></div></li>";
    }).join("") || '<li class="sms-none muted">No texts yet tonight.</li>');
  }

  function opsAct(act, id) {
    var o = opsState();
    if (!o) return;
    var p = o.box.waiting.filter(function (x) { return x.id === id; })[0];
    if (!p) return;
    S.decisions = OPS.decide(opsDecisions(o.now), p, act === "approve" ? "approved" : "dismissed", o.now, o.st.clock);
    render();
  }
  function opsSignal() {
    S.gaps = OPS.setSignal(S.gaps, !OPS.signalOn(S.gaps), opsNow());
    render();
  }
  function opsReset() { S.decisions = {}; S.gaps = []; S.bridge = {}; S.bridgeSel = null; S.bridgePractice = false; }

  /* ---------------- Medicine Bridge (layer 4, step 6) - SIMULATED ---------------- */

  var BR = window.CGBridge;
  var BSTEP = [["NEED", "Need posted"], ["FUNDED", "Funded"], ["DISPENSED", "Dispensed"], ["SEALED", "Sealed"]];
  var BNEXT = ["Fund (simulated donor)", "Dispense and scan the pack", "Seal the record"];

  function bridgeNeeds(st) {
    var list = BR.needs(st, S.bridgePractice);
    var have = {};
    list.forEach(function (n) { have[n.id] = true; });
    // a need already started stays on the list even when stock is back up
    Object.keys(S.bridge).forEach(function (id) {
      if (!have[id]) { var r = S.bridge[id]; list.push({ id: id, med: r.med, packs: r.packs, units: r.units, unit: r.unit, why: "earlier" }); }
    });
    return list;
  }
  function needWhy(n) {
    if (n.why === "out") return "Out of stock";
    if (n.why === "low") return "Low: " + n.stock + " left, reorder at " + n.reorder;
    if (n.why === "practice") return "Practice need - not from tonight's stock";
    return "Posted earlier tonight";
  }

  function renderBridge() {
    var st = currentStatus();
    if (!st || !BR) return;
    setHtml("b-name", simName(st.clinic.name) + " · " + esc(st.clock));
    var list = bridgeNeeds(st);
    var html = list.map(function (n) {
      var r = S.bridge[n.id], done = r ? r.t.length : 0;
      var track = BSTEP.map(function (s, i) {
        return '<li class="' + (i < done ? "done" : i === done ? "next" : "") + '"><i></i><b>' + s[1] + "</b><time>" + (i < done ? esc(r.t[i]) : "") + "</time></li>";
      }).join("");
      var act = done < 4 ? '<button class="btn-approve" data-bridge="' + esc(n.id) + '">' + (done ? BNEXT[done - 1] : "Post the need") + "</button>"
        : '<button class="btn-dismiss" data-bproof="' + esc(n.id) + '">Show the proof</button>';
      return '<article class="need' + (n.why === "practice" ? " practice" : "") + (done === 4 ? " sealed" : "") + '"><div class="need-top"><div><div class="med-name">' + esc(n.med) +
        '</div><div class="need-qty">' + n.packs + " pack (" + n.units + " " + esc(n.unit) + ")</div></div>" +
        '<span class="need-id" translate="no">' + esc(n.id) + "</span></div>" +
        '<div class="need-why">' + esc(needWhy(n)) + "</div>" +
        '<ol class="b-track">' + track + "</ol>" +
        (r && r.lot ? '<div class="need-pack">' + icon("scan") + '<span><span>Scanned</span> <code translate="no">' + esc(BR.gs1(r)) + "</code> <span>Product matches, in date</span></span></div>" : "") +
        (r && r.error ? '<div class="need-err">' + esc(r.error) + "</div>" : "") +
        '<div class="prop-act">' + act + "</div></article>";
    }).join("");
    if (!list.length) html = '<div class="prop-none">' + icon("shieldok") + "<span>No medicine is short at this clinic right now.</span></div>" +
      '<div class="prop-act"><button class="btn-dismiss" data-bpractice="1">Post a practice need</button></div>';
    setHtml("b-needs", html);
    renderBridgeProof();
  }

  function renderBridgeProof() {
    var ids = Object.keys(S.bridge).filter(function (id) { return S.bridge[id].t.length === 4; });
    var id = ids.indexOf(S.bridgeSel) >= 0 ? S.bridgeSel : ids[ids.length - 1];
    if (!id) {
      setHtml("b-proof", '<div class="card-title">' + icon("proof") + "Proof card</div>" +
        '<div class="muted small">The proof card appears here once a need has been funded, dispensed and sealed.</div>');
      return;
    }
    var r = S.bridge[id], h = BR.head(r), url = BR.link(r, location.href);
    var chk = BR.check(url.slice(url.indexOf("?"))), ok = chk.ok && chk.head === h;
    var qr = "";
    if (window.qrcode) {
      var q = window.qrcode(0, "L");
      q.addData(url);
      q.make();
      qr = q.createSvgTag({ cellSize: 3, margin: 2, scalable: true, alt: "QR code that opens the check page for Medicine Bridge record " + r.id });
    }
    var row = function (k, v, mono) { return "<div><dt>" + k + "</dt><dd" + (mono ? ' class="mono" translate="no"' : "") + ">" + v + "</dd></div>"; };
    setHtml("b-proof", '<div class="card-title">' + icon("proof") + "Medicine Bridge proof</div>" +
      (ok ? '<div class="vbadge green">' + icon("check") + "<span><b>Sealed - 4 steps chained</b><small>Re-checked in this browser just now</small></span></div>"
          : '<div class="vbadge red">' + icon("alert") + "<span><b>Seal check failed</b><small>" + esc(chk.reason || "") + "</small></span></div>") +
      '<dl class="b-rows">' +
      row("Need", esc(r.id), true) +
      row("Medicine", "<span>" + esc(r.med) + "</span> · <span>" + r.packs + " pack (" + r.units + " " + esc(r.unit) + ")</span>") +
      row("Clinic", simName(r.clinic)) +
      row("Funded by", esc(r.donor)) +
      row("Pack", esc(BR.gs1(r)), true) +
      row("Steps", r.t.map(esc).join(" · ")) +
      row("Last seal", esc(h.slice(0, 16)) + "…", true) +
      "</dl>" +
      '<div class="b-qr"><div class="qr">' + qr + '</div><div><b>Scan to check this record</b><div class="muted small">Opens a page that rebuilds the four lines and re-checks every seal on your phone.</div>' +
      '<a class="verify-link" href="' + esc(url) + '">Open the check page ›</a></div></div>' +
      '<div class="muted small">No patient name or details are in this record. No prices. Sealed with the published demo key, so anyone can re-check it. SIMULATED.</div>');
  }

  function bridgeAct(id) {
    var st = currentStatus();
    if (!st) return;
    var r = S.bridge[id];
    if (!r) {
      var n = BR.needs(st, S.bridgePractice).filter(function (x) { return x.id === id; })[0];
      if (!n) return;
      S.bridge[id] = BR.start(n, st.clock);
    } else {
      S.bridge[id] = BR.step(r, st, st.clock);
    }
    if (S.bridge[id].t.length === 4) S.bridgeSel = id;
    render();
  }
  function syncMedPanes() {
    if ($("med-store").hidden !== (S.medTab !== "store")) $("med-store").hidden = S.medTab !== "store";
    if ($("med-bridge").hidden !== (S.medTab !== "bridge")) $("med-bridge").hidden = S.medTab !== "bridge";
    if ($("med-scan") && $("med-scan").hidden !== (S.medTab !== "scan")) $("med-scan").hidden = S.medTab !== "scan";
    document.querySelectorAll(".med-seg button").forEach(function (b) { b.setAttribute("aria-pressed", b.dataset.med === S.medTab ? "true" : "false"); });
  }
  function showMedTab(tab) {
    S.medTab = tab === "bridge" || tab === "scan" ? tab : "store";
    render();
  }

  /* ---------------- pack check (fix 2): GS1 DataMatrix + verifiers ---------------- */

  var G1 = window.CGGS1;
  var KVERDICT = { OK: ["Pass", "green", "check"], UNAVAILABLE: ["Not checked", "amber", "alert"] };
  function scanVerifiers() {
    if (!S.scanV && G1 && window.CG_MED_LIST) S.scanV = { reg: G1.regulator("MCAZ"), local: G1.localList(window.CG_MED_LIST) };
    return S.scanV;
  }
  /* samples made from tonight's store, so they match what is on the shelf */
  function scanSamples(st) {
    var meds = (st && st.medicine) || [], out = [];
    var m = meds.filter(function (x) { return (x.lots || []).some(function (l) { return l.qty > 0 && l.days_left > 0; }); })[0];
    var GS = G1.GS;
    if (m) {
      var lot = m.lots.filter(function (l) { return l.qty > 0 && l.days_left > 0; })[0];
      var good = "]d2" + G1.raw({ gtin: m.gtin, exp: lot.expires, lot: lot.lot, serial: "PK40117" });
      out.push(["Genuine pack", good]);
      out.push(["Same code again", good]);
    }
    out.push(["Recalled batch", "]d2" + "0102900001000598" + "17251130" + "10AMX2511" + GS + "21PK40221"]);
    out.push(["Made-up product number", "]d2" + "0102900001000599" + "17270430" + "10AMX2704" + GS + "21PK40330"]);
    out.push(["Not on the list", "]d2" + "0102900001000734" + "17270430" + "10ZX2704" + GS + "21PK40412"]);
    out.push(["Impossible date", "]d2" + "0102900001000598" + "17270231" + "10AMX2702" + GS + "21PK40508"]);
    return out;
  }
  function scanCheck(code) {
    var st = currentStatus(), V = scanVerifiers();
    if (!G1 || !V) return;
    var today = (st && st.store && st.store.date) || "";
    var p = G1.parse(code), r = null;
    if (p.ok) {
      r = G1.chain([V.reg, V.local], p, today);
      if (r.verdict === "OK") V.local.dispensed(p);
    }
    S.scanLast = { code: code, p: p, r: r, today: today };
    render();
  }
  function scanSample(i) {
    var list = scanSamples(currentStatus()), x = list[i];
    if (!x) return;
    var V = scanVerifiers();
    /* "Same code again": make sure the first scan happened */
    if (x[0] === "Same code again" && V && !V.local.list.used.length) {
      var p0 = G1.parse(x[1]);
      if (p0.ok) V.local.dispensed(p0);
    }
    $("k-input").value = G1.printable(x[1]);
    scanCheck(x[1]);
  }
  function renderScan() {
    var st = currentStatus();
    if (!st || !G1) return;
    setHtml("k-name", simName(st.clinic.name) + " · " + esc(st.clock));
    var samples = scanSamples(st);
    var sh = samples.map(function (x, i) { return '<button class="btn-dismiss" type="button" data-kscan="' + i + '">' + esc(x[0]) + "</button>"; }).join("");
    if ($("k-samples").getAttribute("data-n") !== String(samples.length)) { setHtml("k-samples", sh); $("k-samples").setAttribute("data-n", String(samples.length)); }
    var L = S.scanLast, V = scanVerifiers(), html;
    if (!L) {
      html = '<div class="card-title">' + icon("scan") + "Result</div>" +
        '<div class="prop-none">' + icon("scan") + "<span>Pick a sample scan to see how a pack is read and checked.</span></div>";
    } else {
      var p = L.p, r = L.r;
      var row = function (k, v, mono) { return "<div><dt>" + k + "</dt><dd" + (mono ? ' class="mono" translate="no"' : "") + ">" + v + "</dd></div>"; };
      var w = !p.ok ? ["Not read", "red", "alert"] : KVERDICT[r.verdict] || ["Stop - set it aside", "red", "alert"];
      var why = p.ok ? esc(G1.TEXT[r.verdict] || r.detail) : esc(p.err);
      html = '<div class="card-title">' + icon("scan") + "Result</div>" +
        '<div class="vbadge ' + w[1] + '">' + icon(w[2]) + "<span><b>" + w[0] + "</b><small>" + why + "</small></span></div>" +
        (p.ok && r.verdict === "RECALLED" ? '<div class="need-err">' + esc(r.detail) + "</div>" : "") +
        (p.ok && r.verdict !== "OK" && r.verdict !== "UNAVAILABLE" ? '<div class="muted small">Do not use it. Set it aside for the pharmacist.</div>' : "") +
        '<dl class="b-rows k-rows">' +
        (p.ok ? row("Product", "<span>" + esc(r.product || "not on the list") + "</span>") + row("GTIN", esc(p.gtin), true) + row("Batch", esc(p.lot), true) +
          row("Expiry", esc(p.exp), true) + row("Serial", esc(p.serial), true) : "") +
        row("Scanned", esc(G1.printable(L.code)), true) + "</dl>" +
        (p.ok ? '<div class="muted small k-src"><span>Checked by: local list</span> <span translate="no">' + esc(V.local.list.version) + "</span>" +
          (r.skipped && r.skipped.length ? " · <span>Regulator (MCAZ): not connected yet</span>" : "") + "</div>" : "");
    }
    setHtml("k-result", html);
  }

  /* ---------------- 6 cold chain proof ---------------- */

  function prepareProof() {
    var P = window.CG_PROOF;
    if (!P || !SEAL) return null;
    return { P: P, check: SEAL.verifyLedger(P.ledger, P.demo_key), rec: SEAL.readRecord(P),
             url: new URL("verify.html?r=" + encodeURIComponent(P.record_id), location.href).href };
  }

  function renderProofChain() {
    if (!S.proof) S.proof = prepareProof();
    var X = S.proof;
    if (!X) { setHtml("c-verified", '<span class="red">No cold chain record found (data/proof.js). Run <code>make proof</code>.</span>'); return; }
    if ($("c-chart").dataset.done) return;
    var P = X.P, rec = X.rec, ok = X.check.ok && X.check.head === P.head;
    setHtml("c-verified", '<div class="vbadge ' + (ok ? "green" : "red") + '">' + icon(ok ? "check" : "alert") + "<span><b>" +
      (ok ? "Tamper-proof record - chain verified" : "Record failed its check") + "</b><small>" +
      (ok ? X.check.entries + " sealed lines re-checked in this browser just now" : esc(X.check.reason)) + "</small></span></div>");
    var pctIn = rec.hours ? rec.hoursInRange / rec.hours * 100 : 0;
    setHtml("c-inrange", icon("check") + "In range " + rec.hoursInRange + " of " + rec.hours + " hours (" + (Math.floor(pctIn * 10) / 10).toFixed(1) + "%)");

    // chart: each day's lowest-to-highest band and its average, over the 2-8 °C band
    var W = 900, H = 320, L = 64, Rr = 14, T = 12, Bt = 40, lo = 0, hi = 11.5;
    var y = function (t) { return T + (hi - t) / (hi - lo) * (H - T - Bt); };
    var x = function (minute) { return L + minute / (P.days * 1440) * (W - L - Rr); };
    var svg = '<rect x="' + L + '" y="' + y(P.fridge.safe_hi) + '" width="' + (W - L - Rr) + '" height="' + (y(P.fridge.safe_lo) - y(P.fridge.safe_hi)) + '" class="safe-band"/>';
    [0, 2, 4, 6, 8, 10].forEach(function (t) {
      svg += '<path d="M' + L + " " + y(t) + "H" + (W - Rr) + '" class="grid-l"/><text x="' + (L - 8) + '" y="' + (y(t) + 4) + '" text-anchor="end" class="ax">' + t + " °C</text>";
    });
    var days = [];
    for (var d = 0; d < P.days; d++) days.push({ lo: Infinity, hi: -Infinity, sum: 0, n: 0 });
    rec.readings.forEach(function (r) {
      if (r.low === null) return;
      var k = Math.max(0, Math.min(P.days - 1, Math.floor((r.minute - 1) / 1440)));
      var Dd = days[k];
      Dd.lo = Math.min(Dd.lo, r.low); Dd.hi = Math.max(Dd.hi, r.high); Dd.sum += r.temp; Dd.n++;
    });
    var line = "", dots = "";
    days.forEach(function (Dd, k) {
      if (!Dd.n) return;
      var cx = x(k * 1440 + 720), bad = Dd.lo < P.fridge.safe_lo || Dd.hi > P.fridge.safe_hi;
      svg += '<rect x="' + (cx - 6).toFixed(1) + '" y="' + y(Dd.hi).toFixed(1) + '" width="12" height="' + Math.max(2, y(Dd.lo) - y(Dd.hi)).toFixed(1) + '" rx="4" class="day-band' + (bad ? " bad" : "") + '"/>';
      line += (line ? "L" : "M") + cx.toFixed(1) + " " + y(Dd.sum / Dd.n).toFixed(1);
      dots += '<circle cx="' + cx.toFixed(1) + '" cy="' + y(Dd.sum / Dd.n).toFixed(1) + '" r="' + (bad ? 5.5 : 3.5) + '" class="avg-dot' + (bad ? " bad" : "") + '"/>';
    });
    svg += '<path d="' + line + '" class="avg-line"/>' + dots;
    [1, 5, 10, 15, 20, 25, 30].forEach(function (dn) {
      svg += '<text x="' + x((dn - 1) * 1440 + 720).toFixed(1) + '" y="' + (H - 12) + '" text-anchor="middle" class="ax">' + SEAL.recordDate(P, (dn - 1) * 1440 + 720) + "</text>";
    });
    rec.excursions.forEach(function (e) {
      var k = Math.floor(e.left / 1440), cx = x(k * 1440 + 720);
      // the box sits above the 8 °C line, so the dip below 2 °C stays in view
      var bw = 600, bh = 58, bx = Math.max(L + 4, Math.min(W - Rr - bw - 4, cx - bw / 2)), by = T;
      svg += '<path d="M' + cx.toFixed(1) + " " + (y(days[k].hi) - 4).toFixed(1) + "V" + (by + bh) + '" class="callout-l"/>' +
        '<rect x="' + bx.toFixed(1) + '" y="' + by + '" width="' + bw + '" height="' + bh + '" rx="10" class="callout"/>' +
        '<text x="' + (bx + bw / 2).toFixed(1) + '" y="' + (by + 24) + '" text-anchor="middle" class="callout-t">' +
        (e.kind === "TEMP_LOW" ? "Freeze risk" : "Warming") + " caught: warning at " + SEAL.recordClock(P, e.warned !== null ? e.warned : e.left) + ", " + SEAL.recordDate(P, e.left) + "</text>" +
        '<text x="' + (bx + bw / 2).toFixed(1) + '" y="' + (by + 46) + '" text-anchor="middle" class="callout-s">' + e.minutes + " min " +
        (e.kind === "TEMP_LOW" ? "below " + P.fridge.safe_lo : "above " + P.fridge.safe_hi) + " °C, lowest " + rec.lowest.toFixed(1) + " °C, back in range at " + SEAL.recordClock(P, e.cleared) + "</text>";
    });
    $("c-chart").innerHTML = svg;
    $("c-chart").dataset.done = "1";

    var lots = (P.contents || []).map(function (c) {
      return "<li><b>" + esc(c.name) + "</b><span>Lot " + esc(c.lot) + " · " + c.qty + " " + esc(c.unit) + " · expires " + esc(c.expires) +
        (c.freeze_exposed ? ' · <span class="red">freeze-exposed</span>' : "") + "</span></li>";
    }).join("");
    setHtml("c-contents", '<div class="card-title">' + icon("snow") + 'In this fridge</div><ul class="lots">' + lots + "</ul>");
    setHtml("c-clinic", '<div class="card-title">' + icon("home") + 'Clinic</div><div class="pc-big">' + simName(P.clinic.name) +
      '</div><div class="muted">Chiweshe, Mazowe District, Zimbabwe</div><div class="muted small">' + esc(P.fridge.label) + ", safe " + P.fridge.safe_lo + "-" + P.fridge.safe_hi + " °C</div>");
    setHtml("c-period", '<div class="card-title">' + icon("proof") + 'Record period</div><div class="pc-big">' + SEAL.recordDate(P, 0, true) + " - " +
      SEAL.recordDate(P, P.days * 1440 - 1, true) + '</div><div class="muted">' + P.days + " days on the simulation's calendar · " + rec.hours + " hourly readings</div>" +
      '<div class="muted small">Data source: Clinic Guardian ' + esc(P.guardian_version) + ". The 30 days end before the record was sealed on " + esc(SEAL.niceDate(P.made_utc.slice(0, 10))) + ".</div>");
    var qr = "";
    if (window.qrcode) {
      var q = window.qrcode(0, "M");
      q.addData(X.url);
      q.make();
      qr = q.createSvgTag({ cellSize: 4, margin: 2, scalable: true, alt: "QR code that opens the check page for record " + P.record_id });
    }
    setHtml("c-qr", '<div class="qr">' + qr + '</div><div><div class="card-title">' + icon("check") + "Scan to verify this record</div>" +
      '<div class="muted small">Opens a page that re-checks every sealed line on your phone.</div><div class="rec-id">' + esc(P.record_id) +
      '</div><a class="verify-link" href="' + esc(X.url) + '">Open the check page ›</a></div>');
    setHtml("c-seal", icon("shield", "seal-logo") + "<span><b>Sealed by Clinic Guardian, not signed by a person.</b> Every line is chained with HMAC-SHA256. HMAC uses a secret key; for this demo the key is published so anyone can re-check it. A real guardian signs its record with its own Ed25519 key, made on the device, and anyone checks it with the public key alone. SIMULATED data.</span>");
  }

  /* ---------------- 5 never crashes + the speed race ---------------- */

  function utcTime(iso) { return iso ? iso.slice(11, 23) : "-"; }

  function renderCrash() {
    var set = S.restartSets.filter(function (s) { return s.key === S.restartKey; })[0] || S.restartSets[0];
    var R = set ? set.data : null;
    if (!R) setHtml("r-kill", '<div class="muted">No kill test found (data/restart.js). Run <code>make restart</code>.</div>');
    else {
      var sm = R.samples.slice().sort(function (a, b) { return Math.abs(a.restart_ms - R.restart_ms.p50) - Math.abs(b.restart_ms - R.restart_ms.p50); })[0];
      var night = "";
      var h = S.clinics.hornbill;
      if (h) {
        var f = h.frames[h.frames.length - 1];
        var ev = C.eventsUpTo(h.frames, h.frames.length - 1).filter(function (e) { return /stopped by signal/.test(e.text); })[0];
        if (f.alarm_service && f.alarm_service.restarts && ev)
          night = '<div class="night-kill">In the full-night replay at ' + simName("Hornbill Health Post") + " the service is killed at " + esc(ev.clock) +
            " and is back in " + f.alarm_service.last_restart_ms.toFixed(2) + " ms.</div>";
      }
      setHtml("r-kill",
        '<div class="kill-row killed">' + icon("bang") + '<span class="svc">alarm-service</span><b>KILLED</b><time>' + utcTime(sm.killed_utc) + "</time></div>" +
        '<div class="kill-arrow">↓</div>' +
        '<div class="kill-row back">' + icon("check") + '<span class="svc">alarm-service</span><b>RESTARTED</b><time>' + utcTime(sm.ready_utc) + "<small>(" + sm.restart_ms.toFixed(2) + " ms)</small></time></div>" +
        '<div class="kill-line"><span class="kl-track"></span><span class="kl-pt k"><i></i><time>' + utcTime(sm.killed_utc) + '</time><em>killed</em></span>' +
          '<span class="kl-pt r"><i></i><time>' + utcTime(sm.ready_utc) + '</time><em>back</em></span></div>' +
        '<div class="kill-sum">' + icon("shieldok", "ks-logo") + '<div><div class="ks-big"><span class="zero">' + R.alarms_lost + "</span> alarms lost</div>" +
          '<div class="ks-sub">Continuous protection, even during faults.</div><small>' +
          R.alarms_delivered + " of " + R.alarms_sent + " alarms delivered across " + R.rounds + " kills. " + R.alarms_resent + " were sent while the service was down and re-sent when it came back.</small></div></div>" +
        '<div class="kill-stats"><div><b>' + R.restart_ms.avg.toFixed(2) + " ms</b><span>average restart</span></div><div><b>" + R.restart_ms.max.toFixed(2) +
          " ms</b><span>worst of " + R.rounds + "</span></div></div>" +
        '<div class="measured">Measured on ' + esc(R.measured_on) + ", " + esc(R.timestamp_utc.slice(0, 10)) + ". Clock times are UTC to the millisecond; the restart time comes from a finer clock." +
          (/qnx/i.test(R.measured_on) ? "" : window.CG_QNX_RUN ? " On QNX the kill was seen once, in an emulator - see Seen on QNX 8.0 below." : " QNX numbers come later, from the same test on QNX.") + "</div>" + night);
    }
    renderRace();
    renderQnxRun();
  }

  /* What Mo saw on QNX 8.0 (her report, data/qnx-run.js), with the race gap
     from her latency file. Emulated, so no clock time here is clinic-grade. */
  function renderQnxRun() {
    var Q = window.CG_QNX_RUN, el = $("q-run");
    if (!el) return;
    if (!Q) { el.hidden = true; return; }
    el.hidden = false;
    var lq = window.CG_LATENCY_QNX, ls = lq ? C.latencySummary(lq) : null;
    var k = Q.alarm_service_kill || {}, lg = Q.ledger || {};
    var row = function (a, b) { return '<div class="qr-row"><span>' + a + "</span><b>" + b + "</b></div>"; };
    setHtml("q-run",
      '<div class="sc-head">' + icon("check", "sc-ic ok") + '<div><div class="sc-title">Seen on QNX 8.0</div><div class="muted">The same code, run on QNX</div></div>' +
        '<span class="emu-tag">Emulated, no hardware acceleration</span></div>' +
      '<div class="qr-list">' +
        row("System", esc(Q.uname)) +
        row("Full-night scenario", Q.full_night === "ran OK" ? "Ran OK" : esc(Q.full_night)) +
        row("Alarm service killed (" + esc(k.signal) + ")", "Back in " + k.back_ms.toFixed(1) + " ms, " + k.alarms_lost + " alarms lost") +
        row("Record", (lg.result === "INTACT" ? "Intact" : esc(lg.result)) + ", " + lg.entries + " entries") +
        (ls && ls.ratio ? row("Alarm race", "Real-time " + Math.round(ls.ratio) + "x faster in the worst case") : "") +
      "</div>" +
      '<div class="measured">Mo\'s own run on ' + esc(Q.measured_on) + ", " + esc(Q.date) + ". In an emulator every step runs in software, so these times are far slower than real hardware and are not clinic-grade figures.</div>");
  }

  var RACE = { start: 0, key: "" };
  function axUs(us) { return us >= 1000000 ? us / 1000000 + " s" : C.fmtUs(us); }
  function renderRace() {
    // with QNX and Linux results both present, they sit side by side; the
    // headline is the gap (normal worst / real-time worst), not clock times
    setHtml("l-sources", S.latencySets.length > 1 ? '<div class="latc-row">' + S.latencySets.map(function (s) {
      var su = C.latencySummary(s.data), emu = C.isEmulated(s.data), q = /qnx/i.test(s.label || "");
      var big = su && su.ratio ? Math.round(su.ratio) + "x" : "-";
      return '<button class="latc' + (s.key === S.latencyKey ? " on" : "") + (emu ? " emu" : "") + '" data-lat="' + s.key + '">' +
        '<span class="latc-os">' + (q ? "QNX 8.0" : "Linux") + "</span>" +
        (emu ? '<span class="emu-tag">Emulated, no hardware acceleration</span>' : "") +
        '<b class="latc-x">' + big + '</b><span class="latc-s">faster in the worst case at real-time priority</span>' +
        '<small class="latc-on">' + esc(s.label) + "</small></button>";
    }).join("") + "</div>" : "");
    var set = S.latencySets.filter(function (s) { return s.key === S.latencyKey; })[0] || S.latencySets[0];
    var sum = set ? C.latencySummary(set.data) : null;
    if (!sum || !sum.normal || !sum.realtime) { setHtml("l-body", '<div class="muted">No latency results found (data/latency.js).</div>'); return; }
    var n = sum.normal.latency, r = sum.realtime.latency;
    var key = sum.measuredOn + n.max_us;
    if (RACE.key === key) return;
    RACE.key = key;
    var isQnx = /qnx/i.test(sum.measuredOn || "");
    var P = ["min_us", "p50_us", "p99_us", "p999_us", "max_us"], NAMES = ["fastest", "median", "99%", "99.9%", "worst"];
    var W = 520, Hh = 240, L = 70, Rr = 16, T = 18, Bt = 44;
    var lg = function (us) { return Math.log10(Math.max(1, us)); };
    var lo = Math.floor(lg(Math.min(r.min_us, n.min_us))), hi = lg(Math.max(10000, n.max_us * 1.3));
    var y = function (us) { return T + (hi - lg(us)) / (hi - lo) * (Hh - T - Bt); };
    var x = function (i) { return L + i / (P.length - 1) * (W - L - Rr); };
    var g = "";
    var ticks = [], stepD = hi - lo > 5 ? 2 : 1;
    for (var dd = Math.ceil(lo); dd <= Math.floor(hi); dd += stepD) ticks.push(Math.pow(10, dd));
    ticks.forEach(function (us) {
      g += '<path d="M' + L + " " + y(us).toFixed(1) + "H" + (W - Rr) + '" class="grid-l"/><text x="' + (L - 6) + '" y="' + (y(us) + 4).toFixed(1) + '" text-anchor="end" class="ax">' + axUs(us) + "</text>";
    });
    P.forEach(function (p, i) {
      g += '<path d="M' + x(i).toFixed(1) + " " + T + "V" + (Hh - Bt) + '" class="grid-l"/><text x="' + x(i).toFixed(1) + '" y="' + (Hh - Bt + 16) + '" text-anchor="middle" class="ax">' + NAMES[i] + "</text>";
    });
    g += '<text x="' + ((L + W - Rr) / 2) + '" y="' + (Hh - 6) + '" text-anchor="middle" class="ax-t">Alarms, from fastest to slowest</text>' +
      '<text transform="translate(14 ' + ((T + Hh - Bt) / 2) + ') rotate(-90)" text-anchor="middle" class="ax-t">Time to raise the alarm</text>';
    var curve = function (st, cls) {
      var d = P.map(function (p, i) { return (i ? "L" : "M") + x(i).toFixed(1) + " " + y(st[p]).toFixed(1); }).join("");
      return '<path d="' + d + '" class="race-curve ' + cls + '"/>' + P.map(function (p, i) {
        return '<circle cx="' + x(i).toFixed(1) + '" cy="' + y(st[p]).toFixed(1) + '" r="3.5" class="race-pt ' + cls + '"/>';
      }).join("");
    };
    // a boxed call-out at the end of each line, like the design
    var bh = 34;
    var boxY = function (st, above) {
      var cy = y(st.max_us), by = above && cy - bh - 8 >= 2 ? cy - bh - 8 : cy + 8;
      return Math.max(2, Math.min(Hh - Bt - bh, by));
    };
    // the two boxes must not cover each other when the worst cases are close
    var nmY = boxY(n, true), rtY = boxY(r, true);
    if (Math.abs(nmY - rtY) < bh + 4) rtY = boxY(r, false);
    if (Math.abs(nmY - rtY) < bh + 4) rtY = Math.min(Hh - Bt - bh, nmY + bh + 4);
    var callout = function (st, cls, by) {
      var cx = x(4), cy = y(st.max_us), bw = 92, bx = cx - bw - 10;
      return '<g class="race-box ' + cls + '"><rect x="' + bx.toFixed(1) + '" y="' + by.toFixed(1) + '" width="' + bw + '" height="' + bh + '" rx="7"/>' +
        '<text x="' + (bx + bw / 2).toFixed(1) + '" y="' + (by + 15).toFixed(1) + '" text-anchor="middle" class="rb-v">' + C.fmtUs(st.max_us) + "</text>" +
        '<text x="' + (bx + bw / 2).toFixed(1) + '" y="' + (by + 28).toFixed(1) + '" text-anchor="middle" class="rb-s">' + (emu ? "(emulated)" : "(worst case)") + "</text></g>" +
        '<circle cx="' + cx.toFixed(1) + '" cy="' + cy.toFixed(1) + '" r="6" class="race-end ' + cls + '"/>';
    };
    var ratio = n.max_us / r.max_us, emu = C.isEmulated(set.data);
    var others = S.latencySets.filter(function (x) { return x !== set; });
    setHtml("l-body",
      (emu ? '<div class="emu-note"><b>Emulated, no hardware acceleration.</b> <span>QNX ran inside QEMU with no KVM, so every step ran in software. These times are far slower than real hardware and are not clinic-grade figures. Read the gap between the two lines.</span></div>' : "") +
      '<div class="race">' +
        '<div class="lane rt"><span class="lane-name">Real-time guardian</span><span class="track"><i id="race-rt"></i></span><b>' + C.fmtUs(r.max_us) + "</b></div>" +
        '<div class="lane nm"><span class="lane-name">Normal priority</span><span class="track"><i id="race-nm"></i></span><b>' + C.fmtUs(n.max_us) + "</b></div>" +
        '<div class="race-foot"><button class="again" id="race-again">Race again</button><span class="muted small">Worst case of ' + num(sum.samples) +
        " alarms each, slowed down so you can see it.</span></div>" +
      "</div>" +
      '<svg viewBox="0 0 ' + W + " " + Hh + '" class="race-chart" role="img" aria-label="Time to raise the alarm, from fastest to worst">' + g + curve(n, "nm") + curve(r, "rt") + callout(n, "nm", nmY) + callout(r, "rt", rtY) + "</svg>" +
      '<div class="race-sum"><div>' + icon("stopwatch") + '<span><small class="rs-k">Real-time guardian</small><b class="green">' + C.fmtUs(r.max_us) + "</b> worst case<small>real-time guardian (" + esc(sum.realtime.policy) +
        ")</small>" + (emu ? '<small class="emu-s">emulator time, not clinic-grade</small>' : "") + "</span></div><div>" + icon("gauge") + '<span><small class="rs-k">Normal priority</small><b class="amber">' + C.fmtUs(n.max_us) + "</b> worst case<small>same code, shares the CPU</small>" +
        (emu ? '<small class="emu-s">emulator time, not clinic-grade</small>' : "") + "</span></div></div>" +
      '<div class="measured">Measured on ' + esc(sum.measuredOn) + ", " + esc((sum.when || "").slice(0, 10)) + ", with other work flooding every CPU. " +
        (isQnx ? "" : others.length ? "These are Linux numbers; the QNX numbers from the same test sit beside them. " : "These are Linux numbers; the QNX numbers come later, from the same test on QNX. ") +
        "Real-time was " + Math.round(ratio) + "x faster in the worst case.</div>");
    RACE.start = performance.now();
    RACE.n = n.max_us; RACE.r = r.max_us;
  }
  function animateRace(ts) {
    var a = $("race-rt"), b = $("race-nm");
    if (!a || !b || !RACE.n) return;
    var el = (ts - RACE.start) / 1000, total = 3.2;   // the normal worst case takes 3.2 s on screen
    a.style.width = (Math.min(1, el / (total * RACE.r / RACE.n)) * 100).toFixed(1) + "%";
    b.style.width = (Math.min(1, el / total) * 100).toFixed(1) + "%";
  }

  function renderProof() {
    document.querySelectorAll(".proof-seg button").forEach(function (b) {
      b.setAttribute("aria-pressed", b.dataset.proof === S.proofTab ? "true" : "false");
    });
    $("proof-chain").hidden = S.proofTab !== "chain";
    $("proof-crash").hidden = S.proofTab !== "crash";
    $("proof-audit").hidden = S.proofTab !== "audit";
    if (S.proofTab === "chain") renderProofChain();
    else if (S.proofTab === "audit") renderAudit();
    else renderCrash();
  }


  /* ---------------- Night Audit (layer 4) ---------------- */

  /* "2026-12-12T20:46:19Z" -> Harare time (UTC+2, no daylight saving) */
  var MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];
  function harare(iso) {
    var d = new Date(Date.parse(iso) + 2 * 3600 * 1000);
    if (isNaN(d.getTime())) return { date: "", clock: "" };
    var h = d.getUTCHours(), m = d.getUTCMinutes();
    return { date: d.getUTCDate() + " " + MONTHS[d.getUTCMonth()] + " " + d.getUTCFullYear(),
             clock: (h < 10 ? "0" : "") + h + ":" + (m < 10 ? "0" : "") + m };
  }
  function auditData() {
    var set = S.auditSets.filter(function (x) { return x.key === S.auditKey; })[0] || S.auditSets[0];
    return set ? set.data : null;
  }
  function auditLevel(A) { return A.failed ? "bad" : A.skipped ? "part" : "ok"; }
  function auditCheck(A) {
    if (!A.__check) {
      A.__check = A.sealed && A.sealed.lines && A.sealed.demo_key && window.CGSeal
        ? window.CGSeal.verifyLedger(A.sealed.lines, A.sealed.demo_key) : null;
    }
    return A.__check;
  }
  function auditHeadline(A) {
    return A.passed + " of " + A.total + " self-tests passed, " + A.alarms_lost + " alarm" + (A.alarms_lost === 1 ? "" : "s") + " lost";
  }
  function auditCard() {
    var A = auditData();
    if (!A) return "";
    var h = harare(A.timestamp_utc);
    return '<span class="am">' + icon("moon") + '</span><span class="at"><b>' + esc(h.clock) + " - " + esc(auditHeadline(A)) + "</b><span>Night Audit · " +
      esc(h.date) + " (Harare time), " + (A.trigger === "nightly" ? "nightly run" : "run on demand") + " · runs every night at " + esc(A.schedule) +
      '</span></span><span class="ago">' + (A.failed ? A.failed + " failed ›" : A.skipped ? A.skipped + " not run ›" : "All passed ›") + "</span>";
  }
  var AUDIT_GROUPS = [["service", "The alarm service is attacked"], ["sensor", "Thermometers fail"], ["power", "The grid attacks"],
    ["ledger", "Someone tampers with the record"], ["latency", "The CPU is flooded"]];
  var AUDIT_WORDS = {
    signal: "Signal sent", restart_ms: "New process ready after", old_pid: "Process killed", new_pid: "New process", kills: "Kills",
    pids: "Processes, in order", alarms_sent: "Alarms sent", alarms_delivered: "Alarms delivered", alarms_lost: "Alarms lost",
    frozen_value_c: "Thermometer stuck at", detected_after_sim_min: "Caught after (simulated minutes)", window_min: "Rule: no change for (minutes)",
    false_alarm_before: "False alarm before the fault", surge_v: "Surge", limit_v: "Cut-off above", trials: "Tries",
    cut_off_on_first_reading: "Cut off on the surge reading", decision_us: "Decision time", note: "Note", lines: "Records in the scratch ledger",
    edited_line: "Record edited", deleted_line: "Record deleted", kept: "Records kept", verifier_result: "Verifier answer",
    caught_at_line: "Caught at line", reason: "Verifier says", chain_alone_checks: "Chain alone still checks",
    head_matches_anchor: "Newest seal matches the anchor", samples: "Alarms timed", limit_us: "Limit", rt_granted: "Real-time priority granted",
    realtime_avg_us: "Average, real-time", realtime_worst_us: "Worst, real-time", normal_worst_us: "Worst, normal priority", tool: "Tool"
  };
  var AUDIT_HOW = {
    service: "Real processes, real signals and real timing; the siren is simulated (alarms are written to a file).",
    sensor: "The real safety brain; the fridge and its readings are SIMULATED.",
    power: "The real safety brain and power triage; the grid is SIMULATED. No physical relay, so its switching time is not included.",
    ledger: "The real ledger and verifier, on a scratch copy - the clinic's own record is never touched.",
    latency: "Real timing with every CPU flooded, by the cg-latency tool."
  };
  function auditVal(k, v) {
    if (v === true) return "yes";
    if (v === false) return "no";
    if (v === null || v === undefined) return "-";
    if (Array.isArray(v)) return v.map(function (x) { return /_ms$/.test(k) ? Number(x).toFixed(2) + " ms" : String(x); }).join(" · ");
    if (typeof v === "object") return ["min", "avg", "max"].filter(function (q) { return v[q] !== undefined; })
      .map(function (q) { return q.replace("avg", "average").replace("max", "worst").replace("min", "fastest") + " " + C.fmtUs(v[q]); }).join(" · ");
    if (/_us$/.test(k) && typeof v === "number") return C.fmtUs(v);
    if (/_ms$/.test(k) && typeof v === "number") return v.toFixed(2) + " ms";
    if (k === "surge_v" || k === "limit_v") return v + " V";
    if (k === "frozen_value_c") return Number(v).toFixed(2) + " °C";
    if (k === "verifier_result") return v === 0 ? "intact" : v === 1 ? "tampered" : "could not read";
    if (k === "cut_off_on_first_reading") return String(v);
    return String(v);
  }
  function renderAudit() {
    var A = auditData();
    if (!A) {
      setHtml("a-sum", '<div class="muted">No Night Audit results found (data/audit.js). Run <code>make audit</code>.</div>');
      setHtml("a-list", ""); setHtml("a-sealed", ""); setHtml("a-note", "");
      return;
    }
    var h = harare(A.timestamp_utc), lvl = auditLevel(A), chk = auditCheck(A);
    var R = 34, circ = 2 * Math.PI * R, frac = A.total ? A.passed / A.total : 0;
    var sealOk = chk && chk.ok && chk.head === A.sealed.head;
    setHtml("a-sealed", chk ? '<div class="vbadge ' + (sealOk ? "green" : "red") + '">' + icon(sealOk ? "check" : "alert") + "<span><b>" +
      (sealOk ? "Results sealed - chain verified" : "Results failed their seal check") + "</b><small>" +
      (sealOk ? chk.entries + " sealed lines re-checked in this browser just now" : esc(chk.reason || "the newest seal does not match")) + "</small></span></div>" : "");
    setHtml("a-sum", '<svg class="as-ring" viewBox="0 0 84 84" role="img" aria-label="' + esc(auditHeadline(A)) + '"><circle class="bg" cx="42" cy="42" r="' + R + '"/>' +
      '<circle class="fg" cx="42" cy="42" r="' + R + '" stroke-dasharray="' + (circ * frac).toFixed(1) + " " + circ.toFixed(1) + '"/>' +
      '<text x="42" y="48" text-anchor="middle">' + A.passed + "/" + A.total + "</text></svg>" +
      '<div><div class="as-big"><b>' + esc(h.clock) + "</b> - " + esc(auditHeadline(A)) + "</div>" +
      '<div class="as-sub">' + esc(h.date) + ", " + esc(h.clock) + " Harare time, " + (A.trigger === "nightly" ? "the nightly run" : "run on demand") +
      ". Guardian runs it by itself every night at " + esc(A.schedule) + ". Measured on " + esc(A.measured_on) + ".</div></div>" +
      '<div class="as-facts"><div><b>' + A.alarms_sent + "</b><span>alarms sent while it was attacked</span></div><div><b>" + A.alarms_lost +
      "</b><span>alarms lost</span></div><div><b>" + (A.duration_ms / 1000).toFixed(1) + " s</b><span>the whole audit took</span></div></div>");
    var tests = A.tests || [];
    setHtml("a-list", AUDIT_GROUPS.map(function (g) {
      var ts = tests.filter(function (t) { return t.group === g[0]; });
      if (!ts.length) return "";
      return '<div class="audit-group">' + esc(g[1]) + "</div>" + ts.map(function (t) {
        var cls = t.status === "pass" ? "pass" : t.status === "fail" ? "fail" : "skip";
        var rows = Object.keys(t.measured || {}).filter(function (k) { return k !== "note"; }).map(function (k) {
          return "<tr><td>" + esc(AUDIT_WORDS[k] || k) + "</td><td>" + esc(auditVal(k, t.measured[k])) + "</td></tr>";
        }).join("");
        return '<details class="audit-test ' + cls + '"><summary>' + icon(cls === "pass" ? "check" : cls === "fail" ? "bang" : "alert") +
          '<span class="tn">' + esc(t.name) + '</span><span class="tk">' + (cls === "pass" ? "passed" : cls === "fail" ? "FAILED" : "not run") + "</span></summary>" +
          '<div class="tb"><p>' + esc(t.result) + "</p>" + (rows ? "<table>" + rows + "</table>" : "") +
          (t.measured && t.measured.note ? '<p class="where">' + esc(t.measured.note) + "</p>" : "") +
          '<div class="where">' + esc(AUDIT_HOW[t.group] || "") + " Measured on " + esc(A.measured_on) + ", " + esc(h.date) + " " + esc(h.clock) +
          " Harare time, in " + (t.took_ms < 1 ? "under 1 ms" : t.took_ms < 1000 ? t.took_ms.toFixed(0) + " ms" : (t.took_ms / 1000).toFixed(1) + " s") + ".</div></div></details>";
      }).join("");
    }).join(""));
    setHtml("a-note", "The results are sealed into the guardian's tamper-proof record (" + (A.sealed && A.sealed.lines ? A.sealed.lines.length : 0) +
      " lines, newest seal " + esc(A.sealed && A.sealed.head ? A.sealed.head.slice(0, 16) : "-") + "…). Run it yourself: <code>make audit</code>, or " +
      "<code>cg-audit --at 06:00</code> on the clinic device." + (/qnx/i.test(A.measured_on) ? "" : " QNX results show here first once they exist (data/audit-qnx.js)."));
  }

  /* ---------------- player ---------------- */

  function selectedLen() { var c = S.clinics[S.selected]; return c ? c.len : 0; }

  function syncPlayer() {
    var st = currentStatus();
    var len = selectedLen();
    var range = $("p-time");
    if (String(range.max) !== String(len)) range.max = len;
    if (Math.abs(parseFloat(range.value) - S.t) > 0.5) range.value = Math.floor(S.t);
    $("p-clock").textContent = st ? st.clock : "--:--";
    $("p-scen").textContent = st ? st.scenario + " · replay" : "replay";
    $("p-play").textContent = S.playing ? "❚❚" : "▶";
    if ($("p-clinic").value !== S.selected) $("p-clinic").value = S.selected;
  }

  function setupPlayer() {
    var sel = $("p-clinic");
    sel.innerHTML = S.order.map(function (id) {
      var m = S.clinics[id].meta;
      return '<option value="' + esc(id) + '">' + esc((m.clinic_name || id) + " (simulated) · " + m.scenario) + "</option>";
    }).join("");
    sel.value = S.selected;
    sel.addEventListener("change", function () { selectClinic(sel.value, true); });
    $("p-speed").value = String(S.speed);
    $("p-play").addEventListener("click", togglePlay);
    $("p-speed").addEventListener("change", function () { S.speed = parseFloat($("p-speed").value) || 4; });
    $("p-time").addEventListener("input", function () { S.t = parseFloat($("p-time").value) || 0; S.prevPower = null; render(); });
    document.addEventListener("keydown", function (e) {
      if (e.target && (e.target.tagName === "INPUT" || e.target.tagName === "SELECT")) return;
      if (e.key === " ") { e.preventDefault(); togglePlay(); }
    });
  }

  function togglePlay() {
    if (!S.playing && S.t >= selectedLen()) { S.t = 0; S.acked = {}; S.prevPower = null; opsReset(); }
    S.playing = !S.playing;
    render();
  }

  function selectClinic(id, restart) {
    if (!S.clinics[id]) return;
    if (id !== S.selected) opsReset();
    S.selected = id;
    if (restart) { S.t = 0; S.acked = {}; S.playing = true; opsReset(); }
    else S.t = Math.min(S.t, selectedLen());
    S.prevPower = null;
    S.cutUntil = {};
    render();
  }

  /* ---------------- views + loop ---------------- */

  function showView(v) {
    if (OLD[v]) v = OLD[v];
    if (VIEWS.indexOf(v) < 0) v = "home";
    S.view = v;
    document.querySelectorAll(".tabs button").forEach(function (b) {
      b.setAttribute("aria-selected", b.dataset.view === v ? "true" : "false");
    });
    VIEWS.forEach(function (k) { $("view-" + k).hidden = k !== v; });
    document.body.dataset.view = v;
    if (v === "power") S.prevPower = null;
    render();
    if (SAT.d3) SAT.d3.resize();
    try { window.scrollTo(0, 0); } catch (e) { /* not in tests */ }
  }

  function renderTop() {
    var st = currentStatus();
    setHtml("top-clinic", st ? icon("pin") + "<span>" + simName(st.clinic.name) + ' <span class="muted">· Chiweshe</span></span><span class="top-clock">' + esc(st.clock) + "</span>" : "");
  }

  function render() {
    if (!S.mode) return;
    renderTop();
    if (S.view === "home") renderHome();
    else if (S.view === "power") renderPower();
    else if (S.view === "district") renderDistrict();
    else if (S.view === "medicine") { syncMedPanes(); if (S.medTab === "bridge") renderBridge(); else if (S.medTab === "scan") renderScan(); else renderMedicine(); }
    else if (S.view === "inbox") renderInbox();
    else if (S.view === "proof") renderProof();
    renderTabBadge();
    if (S.mode === "replay") syncPlayer();
  }

  var lastTick = 0, lastRender = 0;
  function tick(ts) {
    var dt = lastTick ? Math.min(0.25, (ts - lastTick) / 1000) : 0;
    lastTick = ts;
    if (S.mode === "replay" && S.playing) {
      S.t += dt * S.speed;
      if (S.t >= selectedLen()) { S.t = selectedLen(); S.playing = false; }
    }
    if (S.mode === "live") S.districtT = (S.districtT || 0) + dt * 2;
    if (S.dPlaying && window.CG_DISTRICT) {
      S.dDay += dt * 1.5;
      if (S.dDay >= window.CG_DISTRICT.days - 1) { S.dDay = window.CG_DISTRICT.days - 1; S.dPlaying = false; }
    }
    if (S.view === "proof" && S.proofTab === "crash") animateRace(ts);
    if (ts - lastRender > 200 && (S.mode === "replay" || S.view === "district")) {
      lastRender = ts;
      render();
    }
    requestAnimationFrame(tick);
  }

  /* About: the why, from CLAUDE.md */
  function showAbout(on) {
    var box = $("about");
    if (!box) return;
    box.hidden = !on;
    if (on && $("about-close") && $("about-close").focus) $("about-close").focus();
  }
  function wireAbout() {
    if (!$("about")) return;
    $("about-open").addEventListener("click", function () { showAbout(true); });
    $("about-close").addEventListener("click", function () { showAbout(false); });
    $("about").addEventListener("click", function (e) { if (e.target === $("about")) showAbout(false); });
    $("about-replay").addEventListener("click", function () { showAbout(false); playIntro(true); });
    document.addEventListener("keydown", function (e) { if (e.key === "Escape" && !$("about").hidden) showAbout(false); });
    if (/[?&]about=1\b/.test(location.search)) showAbout(true);
  }

  function wireUi() {
    wireAbout();
    document.querySelectorAll(".tabs button").forEach(function (b) {
      b.addEventListener("click", function () { showView(b.dataset.view); });
    });
    $("n-lifelines").addEventListener("click", function (e) {
      var btn = e.target.closest(".ack");
      if (btn) ack(btn.dataset.source, btn.dataset.code);
    });
    ["d-list", "d-tonight"].forEach(function (id) {
      $(id).addEventListener("click", function (e) {
        var card = e.target.closest("[data-clinic]");
        if (card) openClinic(card.dataset.clinic);
      });
    });
    $("d3-play").addEventListener("click", function () {
      var D = window.CG_DISTRICT;
      if (!D) return;
      if (!S.dPlaying && S.dDay >= D.days - 1) S.dDay = 0;
      S.dPlaying = !S.dPlaying;
      render();
    });
    $("d3-day").addEventListener("input", function () {
      S.dDay = parseFloat($("d3-day").value) || 0;
      S.dPlaying = false;
      render();
    });
    document.querySelectorAll(".dist-controls .seg button").forEach(function (b) {
      b.addEventListener("click", function () { S.dRun = b.dataset.run; render(); });
    });
    document.querySelectorAll(".proof-seg button").forEach(function (b) {
      b.addEventListener("click", function () { S.proofTab = b.dataset.proof; RACE.key = ""; render(); });
    });
    $("view-inbox").addEventListener("click", function (e) {
      var b = e.target.closest("button[data-act]");
      if (b) opsAct(b.dataset.act, b.dataset.id);
      var l = e.target.closest("#o-lang button");
      if (l) { S.nurseLang = l.dataset.lang; render(); }
      if (e.target.closest("#o-signal")) opsSignal();
    });
    $("view-medicine").addEventListener("click", function (e) {
      var t = e.target.closest("button[data-med]");
      if (t) { showMedTab(t.dataset.med); return; }
      var b = e.target.closest("button[data-bridge]");
      if (b) { bridgeAct(b.dataset.bridge); return; }
      var p = e.target.closest("button[data-bproof]");
      if (p) { S.bridgeSel = p.dataset.bproof; render(); return; }
      if (e.target.closest("button[data-bpractice]")) { S.bridgePractice = true; render(); }
      var k = e.target.closest("button[data-kscan]");
      if (k) { scanSample(+k.dataset.kscan); return; }
    });
    if ($("k-form")) $("k-form").addEventListener("submit", function (e) {
      e.preventDefault();
      scanCheck($("k-input").value);
    });
    $("s-trail").addEventListener("click", function () { S.proofTab = "chain"; showView("proof"); });
    $("h-audit").addEventListener("click", function () { S.proofTab = "audit"; showView("proof"); });
    $("view-proof").addEventListener("click", function (e) {
      var b = e.target.closest("button[data-lat]");
      if (b) { S.latencyKey = b.dataset.lat; RACE.key = ""; renderRace(); }
      if (e.target.closest("#race-again")) RACE.start = performance.now();
    });
    if (window.matchMedia) {
      var mq = window.matchMedia("(min-width: 1100px)");
      if (mq.addEventListener) mq.addEventListener("change", function () { render(); });
    }
  }

  // the opening plays the recorded full night (once per visit, js/intro.js)
  function playIntro(force) {
    if (!window.CGIntro) return false;
    var id = S.order.filter(function (k) { return S.clinics[k].meta.scenario === "full-night"; })[0];
    if (!id) return false;
    return window.CGIntro.maybePlay(S.clinics[id].frames, {
      force: !!force,
      onDone: function () { if (S.mode === "replay") { S.t = 0; S.acked = {}; S.prevPower = null; render(); } }
    });
  }

  // Zee, the guide (js/zee.js): it reads the same state the screens show,
  // and the tour moves the replay and the views
  function fullNightId() { return S.order.filter(function (k) { return S.clinics[k].meta.scenario === "full-night"; })[0]; }
  function mountZee() {
    if (!window.CGZee) return;
    window.CGZee.mount({
      canTour: function () { return S.mode === "replay" && !!fullNightId(); },
      ctx: function () {
        var id = fullNightId(), pp = prepareProof();
        var rs = S.restartSets.filter(function (x) { return x.key === S.restartKey; })[0] || S.restartSets[0];
        return { status: withAcks(currentStatus()), events: currentEvents(), frames: id ? S.clinics[id].frames : [],
                 audit: auditData(), restart: rs ? rs.data : null, proof: pp ? pp.P : null, proofRec: pp ? pp.rec : null,
                 district: window.CG_DISTRICT || null, forecasts: forecastsNow(), forecastCheck: forecastCheck() };
      },
      go: function (o) {
        var id = fullNightId();
        if (S.mode === "replay" && id) {
          S.playing = false;
          if (S.selected !== id) { S.selected = id; S.cutUntil = {}; opsReset(); }
          if (typeof o.t === "number") { S.t = o.t; S.acked = {}; }
          S.prevPower = null;
        }
        if (o.proofTab) { S.proofTab = o.proofTab; RACE.key = ""; }
        if (typeof o.day === "number") { S.dDay = o.day; S.dPlaying = false; }
        showView(o.view);
      },
      resume: function () { render(); }
    });
  }

  function start() {
    loadReplays();
    playIntro();
    loadMeasured("CG_LATENCY", "data/latency-qnx.js", "latencySets", "latencyKey", function () { RACE.key = ""; render(); });
    loadMeasured("CG_RESTART", "data/restart-qnx.js", "restartSets", "restartKey", function () { render(); });
    loadMeasured("CG_AUDIT", "data/audit-qnx.js", "auditSets", "auditKey", function () { render(); });
    wireUi();
    decideMode().then(function (mode) {
      S.mode = mode;
      setModeBadge();
      if (mode === "replay") {
        if (!S.order.length) {
          $("view-home").innerHTML = '<div class="card">No recorded scenarios found (dashboard/replay/*.js). Run <code>make replays</code>.</div>';
          return;
        }
        $("player").hidden = false;
        document.body.classList.add("has-player");
        setupPlayer();
      } else {
        pollLive();
      }
      showView(S.view);
      mountZee();
      requestAnimationFrame(tick);
    });
  }

  // for the tests: the parts that decide what the screens say
  window.CGApp = { clinicState: clinicState, medExpiry: medExpiry, expiryLevel: expiryLevel, state: S, show: showView, ops: opsState, medTab: showMedTab };

  start();
})();
