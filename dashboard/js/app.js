/*
 * Clinic Guardian dashboard - views and data sources.
 *
 * LIVE mode:   polls the guardian's status server (/api/status) once a second.
 * REPLAY mode: plays recorded runs (replay/*.js) with no backend at all, so
 *              the page also works as a public demo opened from disk.
 *
 * URL options: ?mode=live|replay  &view=nurse|district|meds|map|latency
 *              &day=N&run=alone (district month on the Medicines view)
 *              &clinic=hornbill  &speed=4  &t=0 (sim minute)  &paused=1
 *
 * All data shown is SIMULATED.
 * SPDX-License-Identifier: MIT
 */
(function () {
  "use strict";
  var C = window.CGCore;
  var $ = function (id) { return document.getElementById(id); };
  var params = new URLSearchParams(location.search);

  var S = {
    mode: null,             // "live" | "replay"
    view: params.get("view") || "nurse",
    clinics: {},            // id -> {meta, frames, len}
    order: [],
    selected: params.get("clinic") || "hornbill",
    t: parseFloat(params.get("t") || "0") || 0,
    playing: params.get("paused") !== "1",
    speed: parseFloat(params.get("speed") || "4") || 4,
    acked: {},              // replay-mode acknowledgements
    live: null,             // latest live status
    liveEvents: [],
    liveFails: 0,
    prevForMap: null,       // status the map last drew
    mapClinic: null,
    cutUntil: {},           // load id -> time the red "cut" flash ends
    lastCaption: "",
    latencySets: [],        // [{key,label,data}]
    latencyKey: null,
    dDay: parseFloat(params.get("day") || "0") || 0,   // district month: day
    dRun: params.get("run") === "alone" ? "without_network" : "with_network",
    dPlaying: false
  };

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
      S.live = st;
      S.liveFails = 0;
      S.liveEvents = C.mergeEvents(S.liveEvents, st.events, 200);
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
      if (st && st.schema === "clinic-guardian.status.v1") { S.live = st; return "live"; }
      return "replay";
    }).catch(function () { return forced === "live" ? "live" : "replay"; });
  }

  function loadLatency() {
    var main = window.CG_LATENCY;
    if (main) S.latencySets.push({ key: "a", label: main.measured_on, data: main });
    // QNX results, if they have been added (dashboard/data/latency-qnx.js).
    // That file is written by `cg-latency --js` on QNX, so it sets
    // window.CG_LATENCY again; keep the first set and take the new one as QNX.
    var s = document.createElement("script");
    s.src = "data/latency-qnx.js";
    s.onload = function () {
      var q = window.CG_LATENCY_QNX || (window.CG_LATENCY !== main ? window.CG_LATENCY : null);
      window.CG_LATENCY = main;
      if (q) {
        window.CG_LATENCY_QNX = q;
        S.latencySets.unshift({ key: "q", label: q.measured_on, data: q });
        S.latencyKey = "q";
        renderLatency();
      }
    };
    s.onerror = function () {};
    document.body.appendChild(s);
    S.latencyKey = S.latencySets.length ? S.latencySets[0].key : null;
  }

  /* ---------------- helpers ---------------- */

  function esc(s) {
    return String(s === null || s === undefined ? "" : s)
      .replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
  }
  function pct(x) { return Math.round((x || 0) * 100) + "%"; }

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

  function powerLine(st) {
    var p = st.power || {};
    var parts = [];
    if (p.source === "grid") parts.push("Mains power");
    else if (p.source === "battery") parts.push("On battery");
    else parts.push("No power source");
    parts.push("battery " + pct(p.battery_soc));
    if (p.source === "battery" && p.runtime_h !== null && p.runtime_h !== undefined)
      parts.push("about " + (p.runtime_h > 48 ? "48+" : p.runtime_h.toFixed(1)) + " h left");
    if (p.solar_w > 1) parts.push("solar " + Math.round(p.solar_w) + " W");
    return parts.join(" · ");
  }

  /* ---------------- nurse view ---------------- */

  function ack(source, code) {
    var st = currentStatus();
    if (!st) return;
    var key = C.alarmKey(st.clinic.id, source, code);
    S.acked[key] = true;
    if (S.mode === "live") {
      fetch("api/ack?source=" + encodeURIComponent(source) + "&code=" + encodeURIComponent(code), { method: "POST" })
        .catch(function () {});
      (S.live.lifelines || []).forEach(function (l) { if (l.source === source && l.code === code) l.acked = true; });
    }
    render();
  }

  function renderNurse() {
    var st = withAcks(currentStatus());
    if (!st) return;
    $("n-name").textContent = st.clinic.name;
    $("n-sub").textContent = powerLine(st) + (st.finished ? " · scenario finished" : "");
    $("n-clock").textContent = st.clock;

    var html = (st.lifelines || []).map(function (l) {
      var foot;
      if (l.level === "green") foot = "";
      else if (l.acked) foot = '<span class="acked-note">Acknowledged - still being watched</span>';
      else foot = '<button class="ack" data-source="' + esc(l.source) + '" data-code="' + esc(l.code) + '">Acknowledge</button>';
      return '<article class="life ' + l.level + (l.acked ? " acked" : "") + '">' +
        '<div class="life-top"><span class="life-label">' + esc(l.label) + '</span>' +
        '<span class="chip ' + l.level + '">' + C.levelWord(l.level) + '</span></div>' +
        '<div class="life-msg">' + esc(l.message) + '</div>' +
        (l.detail && l.level !== "green" ? '<div class="life-detail">' + esc(l.detail) + '</div>' : "") +
        '<div class="life-foot">' + foot + (l.alarms > 1 ? '<span class="muted">+' + (l.alarms - 1) + ' more</span>' : "") + '</div>' +
        '</article>';
    }).join("");
    var box = $("n-lifelines");
    if (box.dataset.html !== html) { box.innerHTML = html; box.dataset.html = html; }

    var evs = currentEvents().slice(-9).reverse();
    var eh = evs.map(function (e) {
      return '<li class="k-' + esc(e.kind) + " s-" + esc(e.severity) + '"><time>' + esc(e.clock) + '</time><span class="dot"></span><span>' +
        esc(e.text) + "</span></li>";
    }).join("") || '<li><span></span><span></span><span class="muted">Nothing yet.</span></li>';
    var eb = $("n-events");
    if (eb.dataset.html !== eh) { eb.innerHTML = eh; eb.dataset.html = eh; }

    var svc = st.alarm_service || {};
    var svcText = !svc.present ? "not running" :
      (svc.alive ? "running (process " + svc.pid + ")" : "DOWN - restarting") +
      (svc.restarts ? " · restarted " + svc.restarts + "×, back in " + (svc.last_restart_ms || 0).toFixed(1) + " ms" : "");
    var lat = st.alarm_latency_us || {};
    var facts = [
      ["Alarm service", svcText],
      ["Alarms delivered", svc.present ? (svc.delivered + (svc.pending ? " (" + svc.pending + " waiting)" : "")) : "-"],
      ["Alarm response", lat.count ? C.fmtUs(lat.avg) + " average, worst " + C.fmtUs(lat.max) : "-"],
      ["Evidence log", (st.ledger ? st.ledger.entries + " sealed entries" : "-")],
      ["Safety brain", st.rt_brain ? "real-time priority" : "normal priority"],
      ["Messaging", st.ipc]
    ];
    var fh = facts.map(function (f) { return "<dt>" + esc(f[0]) + "</dt><dd>" + esc(f[1]) + "</dd>"; }).join("");
    var fb = $("n-facts");
    if (fb.dataset.html !== fh) { fb.innerHTML = fh; fb.dataset.html = fh; }
  }

  /* ---------------- district view ---------------- */

  function districtList() {
    var list = [];
    if (S.mode === "live" && S.live) list.push({ id: "live", status: S.live, live: true, place: "this guardian" });
    S.order.forEach(function (id) {
      var r;
      if (S.mode === "live") r = replayStatus(id, S.districtT || 0, true);
      else r = replayStatus(id, S.t, id !== S.selected);
      if (!r) return;
      list.push({ id: id, status: withAcks(r.status), live: false, place: r.clinic.meta.place || "" });
    });
    return C.sortClinics(list);
  }

  function renderDistrict() {
    var html = districtList().map(function (c) {
      var st = c.status, worst = "green";
      (st.lifelines || []).forEach(function (l) { if (C.levelRank(l.level) > C.levelRank(worst)) worst = l.level; });
      var lines = (st.lifelines || []).map(function (l) {
        return '<span class="cc-line ' + l.level + '"><i></i>' + esc(l.label.replace(" & newborn", "")) + "</span>";
      }).join("");
      return '<button class="clinic-card ' + worst + '" data-clinic="' + esc(c.id) + '">' +
        '<div class="cc-head"><div><div class="cc-name">' + esc(st.clinic.name) + '</div><div class="cc-place">' + esc(c.place) + '</div></div>' +
        '<div class="cc-clock">' + esc(st.clock) + '<div class="cc-src' + (c.live ? " live" : "") + '">' + (c.live ? "LIVE" : "REPLAY") + "</div></div></div>" +
        '<div class="cc-top">' + esc(C.topProblem(st)) + "</div>" +
        '<div class="cc-lines">' + lines + "</div>" +
        '<div class="cc-foot"><span>' + esc(powerLine(st)) + "</span></div>" +
        "</button>";
    }).join("");
    var box = $("d-list");
    if (box.dataset.html !== html) { box.innerHTML = html; box.dataset.html = html; }
    renderDistrictSat();
  }

  /* ---------------- satellite maps (MapLibre + EOxCloudless) ---------------- */

  var SAT = { d: undefined, d3: undefined };

  // a map is made the first time its view is on screen; null means no
  // MapLibre/WebGL here, so the plain drawing stays
  function satFor(key, boxId, onClinic) {
    if (SAT[key] !== undefined) return SAT[key];
    var box = $(boxId);
    if (!box || !window.CGSatMap || !window.CG_DISTRICT) { SAT[key] = null; return null; }
    box.hidden = false;
    if (!box.clientWidth) { box.hidden = true; return null; }   // view not on screen yet
    SAT[key] = window.CGSatMap.make(box, { onClinic: onClinic }) ||
               window.CGSatMap.makeStill(box, { onClinic: onClinic });
    if (!SAT[key]) box.hidden = true;
    return SAT[key];
  }

  function siteOf(id) {
    var D = window.CG_DISTRICT;
    if (!D) return null;
    for (var i = 0; i < D.clinics.length; i++) if (D.clinics[i].id === id) return D.clinics[i];
    return null;
  }

  function renderDistrictSat() {
    var panel = $("d-sat-panel");
    if (!panel) return;
    if (SAT.d === undefined) panel.hidden = false;
    var m = satFor("d", "d-sat", function (id) {
      if (S.mode === "replay") selectClinic(id, false);
      showView("nurse");
    });
    if (!m) { if (SAT.d === null) panel.hidden = true; return; }
    setHtml("d-sat-why", m.still ? "Still picture: zoom and pan need a browser with WebGL." : "");
    var pins = [];
    districtList().forEach(function (c) {
      var site = siteOf(c.id);
      if (!site) return;
      var worst = "green";
      (c.status.lifelines || []).forEach(function (l) { if (C.levelRank(l.level) > C.levelRank(worst)) worst = l.level; });
      var hit = (c.status.lifelines || []).filter(function (l) { return l.level !== "green"; })
        .map(function (l) { return l.label.replace(" & newborn", ""); });
      pins.push({ id: c.id, name: site.short, lat: site.lat, lon: site.lon, level: worst,
                  label: hit.length ? hit.join(", ") : "normal" });
    });
    m.update({ clinics: pins, moves: [] });
  }

  function renderNetworkSat(D, v) {
    var m = satFor("d3", "d3-sat", null);
    if (!m) return false;
    $("d3-map").style.display = "none";
    m.update({
      clinics: v.rows.map(function (r) {
        var c = D.clinics[r.clinic], low = null;
        r.cells.forEach(function (x) { if (!low || x.cover < low.cover) low = x; });
        var label = !low ? "" : low.stock === 0 ? D.items[low.item].name + " out" :
          D.items[low.item].name + " " + (low.cover >= 99 ? "99+" : low.cover.toFixed(low.cover < 10 ? 1 : 0)) + " days";
        return { id: c.id, name: c.short, lat: c.lat, lon: c.lon, level: r.level, label: label };
      }),
      moves: v.transfers.map(function (t) {
        var a = D.clinics[t.from], b = D.clinics[t.to];
        return { from: [a.lon, a.lat], to: [b.lon, b.lat], qty: t.qty };
      })
    });
    return true;
  }

  /* ---------------- clinic map ---------------- */

  // where each load sits on the floor plan
  var MACHINES = {
    delivery_lights: { x: 548, y: 82, room: "Delivery room", label: "Delivery lights" },
    incubator:       { x: 548, y: 142, room: "Delivery room", label: "Newborn incubator", dev: "incubator" },
    oxygen:          { x: 788, y: 112, room: "Oxygen", label: "Oxygen concentrator", dev: "oxygen" },
    vaccine_fridge:  { x: 548, y: 272, room: "Cold room", label: "Vaccine fridge", dev: "vaccine_fridge" },
    blood_fridge:    { x: 548, y: 332, room: "Cold room", label: "Blood fridge", dev: "blood_fridge" },
    sterilizer:      { x: 788, y: 302, room: "Sterilizing", label: "Sterilizer" },
    office:          { x: 548, y: 492, room: "Office", label: "Office computer" },
    cooling:         { x: 788, y: 492, room: "Ward", label: "Fans / cooling" }
  };
  var ROOMS = [
    { name: "Delivery room", x: 520, y: 24, w: 222, h: 176 },
    { name: "Oxygen", x: 758, y: 24, w: 222, h: 176 },
    { name: "Cold room", x: 520, y: 214, w: 222, h: 176 },
    { name: "Sterilizing", x: 758, y: 214, w: 222, h: 176 },
    { name: "Office", x: 520, y: 404, w: 222, h: 172 },
    { name: "Ward", x: 758, y: 404, w: 222, h: 172 }
  ];
  var CTRL = { x: 300, y: 262, w: 150, h: 76 };
  var SRC = {
    grid: { x: 40, y: 70, label: "Grid" },
    solar: { x: 40, y: 262, label: "Solar panel" },
    battery: { x: 40, y: 454, label: "Battery bank" }
  };
  var NODE_W = 170, NODE_H = 44, SRC_W = 170, SRC_H = 76;

  function svgEl(tag, attrs, parent) {
    var e = document.createElementNS("http://www.w3.org/2000/svg", tag);
    Object.keys(attrs || {}).forEach(function (k) { e.setAttribute(k, attrs[k]); });
    if (parent) parent.appendChild(e);
    return e;
  }
  function text(parent, x, y, str, cls) {
    var t = svgEl("text", { x: x, y: y }, parent);
    if (cls) t.setAttribute("class", cls);
    t.textContent = str;
    return t;
  }
  function wire(parent, id, d) {
    var g = svgEl("g", { id: "w-" + id, "class": "w" }, parent);
    svgEl("path", { d: d, "class": "wire" }, g);
    svgEl("path", { d: d, "class": "flow" }, g);
    return g;
  }

  function buildMap(st) {
    var svg = $("map");
    while (svg.firstChild) svg.removeChild(svg.firstChild);
    var defs = svgEl("defs", {}, svg);
    var f = svgEl("filter", { id: "glow", x: "-50%", y: "-50%", width: "200%", height: "200%" }, defs);
    svgEl("feGaussianBlur", { stdDeviation: "2.5", result: "b" }, f);
    var m = svgEl("feMerge", {}, f);
    svgEl("feMergeNode", { "in": "b" }, m);
    svgEl("feMergeNode", { "in": "SourceGraphic" }, m);

    ROOMS.forEach(function (r) {
      svgEl("rect", { x: r.x, y: r.y, width: r.w, height: r.h, rx: 10, "class": "room" }, svg);
      text(svg, r.x + 14, r.y + 24, r.name, "room-title");
    });
    var wires = svgEl("g", {}, svg);
    // sources -> controller
    Object.keys(SRC).forEach(function (k) {
      var s = SRC[k], x1 = s.x + SRC_W, y1 = s.y + SRC_H / 2, x2 = CTRL.x, y2 = CTRL.y + CTRL.h / 2;
      wire(wires, "src-" + k, "M" + x1 + " " + y1 + " C " + (x1 + 60) + " " + y1 + ", " + (x2 - 60) + " " + y2 + ", " + x2 + " " + y2);
    });
    // controller -> machines: each wire runs down its own lane of the power
    // bus, then along a corridor between the rooms, so no line crosses a machine
    var CORRIDOR = { oxygen: 12, sterilizer: 207, cooling: 397 }, lane = 0, rlane = 0;
    (st.loads || []).forEach(function (l) {
      var mpos = MACHINES[l.id];
      if (!mpos) return;
      var x1 = CTRL.x + CTRL.w, y1 = CTRL.y + CTRL.h / 2, x2 = mpos.x, y2 = mpos.y + NODE_H / 2;
      var trunk = 466 + 6 * lane++, d;
      if (x2 > 700) {
        var cx = 747 + 3 * rlane++, cy = CORRIDOR[l.id] !== undefined ? CORRIDOR[l.id] : y2;
        d = "M" + x1 + " " + y1 + " H " + trunk + " V " + cy + " H " + cx + " V " + y2 + " H " + x2;
      } else {
        d = "M" + x1 + " " + y1 + " H " + trunk + " V " + y2 + " H " + x2;
      }
      wire(wires, l.id, d);
    });
    // source nodes
    Object.keys(SRC).forEach(function (k) {
      var s = SRC[k], g = svgEl("g", { id: "n-src-" + k, "class": "node src" }, svg);
      svgEl("rect", { x: s.x, y: s.y, width: SRC_W, height: SRC_H, rx: 12 }, g);
      text(g, s.x + 16, s.y + 28, s.label);
      text(g, s.x + 16, s.y + 52, "-", "sub").id = "t-src-" + k;
      if (k === "battery") {
        svgEl("rect", { x: s.x + 16, y: s.y + 60, width: SRC_W - 32, height: 6, rx: 3, fill: "#1d2c36" }, g);
        svgEl("rect", { x: s.x + 16, y: s.y + 60, width: 0, height: 6, rx: 3, "class": "bat-fill", id: "bat-fill" }, g);
      }
    });
    // controller
    var cg = svgEl("g", { "class": "node ctrl" }, svg);
    svgEl("rect", { x: CTRL.x, y: CTRL.y, width: CTRL.w, height: CTRL.h, rx: 12 }, cg);
    text(cg, CTRL.x + 16, CTRL.y + 30, "Guardian");
    text(cg, CTRL.x + 16, CTRL.y + 52, "power triage", "sub").id = "t-ctrl";
    // machines
    (st.loads || []).forEach(function (l) {
      var mpos = MACHINES[l.id];
      if (!mpos) return;
      var g = svgEl("g", { id: "n-" + l.id, "class": "node" }, svg);
      svgEl("rect", { x: mpos.x, y: mpos.y, width: NODE_W, height: NODE_H, rx: 9 }, g);
      text(g, mpos.x + 12, mpos.y + 19, mpos.label);
      text(g, mpos.x + 12, mpos.y + 36, "", "sub").id = "t-" + l.id;
    });
    text(svg, CTRL.x, CTRL.y + CTRL.h + 22, "", "tag teal").id = "t-mode";
    text(svg, SRC.grid.x, SRC.grid.y - 12, "", "tag red").id = "t-grid-tag";
  }

  function setClass(el, cls, on) { if (el) el.classList.toggle(cls, !!on); }

  function deviceText(st, id) {
    var dev = (st.devices || []).filter(function (d) { return d.id === id; })[0];
    if (!dev) return null;
    if (id === "oxygen") return { txt: (dev.o2_purity !== null ? Math.round(dev.o2_purity) + "% O₂" : "--") + " · " + (dev.flow_lpm || 0).toFixed(0) + " L/min", dev: dev,
      bad: dev.o2_purity !== null && dev.o2_purity < 82, warn: dev.o2_purity !== null && dev.o2_purity < 87 };
    if (dev.temp_c === null || !dev.sensor_ok) return { txt: "no reading", dev: dev, warn: true };
    var out = dev.temp_c < dev.safe_lo || dev.temp_c > dev.safe_hi;
    return { txt: dev.temp_c.toFixed(1) + " °C" + (dev.door_open ? " · door open" : ""), dev: dev, bad: out, warn: dev.door_open };
  }

  function renderMap() {
    var st = currentStatus();
    if (!st) return;
    var clinicId = st.clinic.id;
    if (S.mapClinic !== clinicId) { buildMap(st); S.mapClinic = clinicId; S.prevForMap = null; S.cutUntil = {}; }
    $("m-name").textContent = st.clinic.name + " · " + st.clock;
    var flows = C.powerFlows(st), p = st.power || {};
    var now = Date.now();
    var changes = C.loadChanges(S.prevForMap, st);
    changes.cut.forEach(function (id) { S.cutUntil[id] = now + 2400; });
    changes.back.forEach(function (id) { delete S.cutUntil[id]; });

    // sources
    var g = $("w-src-grid"), gn = $("n-src-grid");
    setClass(g, "live", flows.grid); setClass(g, "surge", flows.surge);
    setClass(gn, "live", flows.grid); setClass(gn, "surge", flows.surge);
    $("t-src-grid").textContent = !p.grid_ok ? "off" : flows.surge ? Math.round(p.grid_v) + " V - isolated" :
      (p.grid_connected ? Math.round(p.grid_v || 230) + " V" : "disconnected");
    $("t-grid-tag").textContent = flows.surge ? "SURGE - GRID ISOLATED" : "";
    var so = $("w-src-solar");
    setClass(so, "live", flows.solar); setClass($("n-src-solar"), "live", flows.solar);
    $("t-src-solar").textContent = p.solar_w > 1 ? Math.round(p.solar_w) + " W" : "night - 0 W";
    var b = $("w-src-battery");
    setClass(b, "live", flows.battery); setClass(b, "prio", flows.battery); setClass($("n-src-battery"), "live", flows.battery);
    $("t-src-battery").textContent = pct(p.battery_soc) + (flows.battery ? " · supplying" : flows.charging ? " · charging" : " · standby");
    var fill = $("bat-fill");
    if (fill) {
      fill.setAttribute("width", Math.max(0, Math.min(1, p.battery_soc || 0)) * (SRC_W - 32));
      fill.style.fill = (p.battery_soc || 0) < 0.25 ? "var(--red)" : (p.battery_soc || 0) < 0.5 ? "var(--amber)" : "var(--teal)";
    }
    var onBattery = p.source === "battery";
    $("t-ctrl").textContent = onBattery ? "on battery - triage on" : p.source === "grid" ? "grid - all loads on" : "no power";
    $("t-mode").textContent = onBattery ? "LIFE-CRITICAL FIRST" : "";

    // machines
    (st.loads || []).forEach(function (l) {
      var w = $("w-" + l.id), n = $("n-" + l.id), t = $("t-" + l.id);
      if (!w || !n) return;
      var cutting = S.cutUntil[l.id] && S.cutUntil[l.id] > now;
      var priority = l.on && onBattery && (l.tier === "life-support" || l.tier === "cold-chain");
      setClass(w, "live", l.on);
      setClass(w, "prio", priority);
      setClass(w, "coast", !l.on && l.coasting);
      setClass(w, "cut", !l.on && cutting);
      setClass(n, "off", !l.on && !l.coasting);
      var info = MACHINES[l.id].dev ? deviceText(st, MACHINES[l.id].dev) : null;
      setClass(n, "bad", info && info.bad);
      setClass(n, "warn", info && !info.bad && info.warn);
      var sub;
      if (!l.on) sub = l.coasting ? "resting - holding its cold" : "OFF - cut by triage";
      else sub = info ? info.txt : (l.watts ? Math.round(l.watts) + " W" : "on");
      if (l.on && info && l.coasting === false && info.txt) sub = info.txt;
      t.textContent = sub;
    });

    // caption: what just happened
    var cap = "";
    if (changes.cut.length) {
      var names = changes.cut.map(function (id) { return MACHINES[id] ? MACHINES[id].label : id; });
      var why = (st.loads || []).filter(function (l) { return l.id === changes.cut[0]; })[0];
      cap = "<b>Cut by triage:</b> " + esc(names.join(", ")) + (why && why.why ? " - " + esc(why.why) : "") + ". Power goes to oxygen, the incubator and the fridges.";
    } else if (changes.back.length) {
      cap = "<b>Power back:</b> " + esc(changes.back.map(function (id) { return MACHINES[id] ? MACHINES[id].label : id; }).join(", ")) + ".";
    } else if (flows.surge) {
      cap = "<b>Surge on the grid (" + Math.round(p.grid_v) + " V).</b> The guardian has isolated the grid and runs the clinic from the battery.";
    }
    if (cap) { S.lastCaption = cap; S.captionAt = now; }
    if (S.lastCaption && now - (S.captionAt || 0) > 9000 && !flows.surge) S.lastCaption = "";
    var cb = $("m-caption");
    if (cb.dataset.html !== (S.lastCaption || "")) { cb.innerHTML = S.lastCaption || ""; cb.dataset.html = S.lastCaption || ""; }
    S.prevForMap = st;
  }

  /* ---------------- latency panel ---------------- */

  function histHtml(stats) {
    return '<div class="hist">' + C.histogramBars(stats).map(function (r) {
      return '<div class="row"><span class="lbl">' + esc(r.label) + '</span><span><i class="bar" style="display:block;width:' +
        (r.width * 100).toFixed(1) + '%"></i></span><span class="n">' + r.count + "</span></div>";
    }).join("") + "</div>";
  }

  function runCard(run, cls) {
    if (!run) return "";
    var l = run.latency;
    return '<div class="panel lat-card ' + cls + '"><h3>' + esc(run.title) + '</h3>' +
      '<div class="pol">' + esc(run.policy) + ", priority " + run.priority + " · " + l.count + " alarms</div>" +
      (run.rt_requested && !run.rt_granted ? '<div class="warn-box">Real-time priority was refused on this machine, so this run used normal priority.</div>' : "") +
      '<div class="big"><div class="worst"><b>' + C.fmtUs(l.max_us) + '</b><span>worst case</span></div>' +
      '<div><b>' + C.fmtUs(l.avg_us) + '</b><span>average</span></div>' +
      '<div><b>' + C.fmtUs(l.p99_us) + '</b><span>99% within</span></div>' +
      '<div><b>' + C.fmtUs(l.min_us) + '</b><span>best</span></div></div>' +
      histHtml(l) + "</div>";
  }

  function renderLatency() {
    var src = $("l-sources"), body = $("l-body");
    if (!S.latencySets.length) {
      src.innerHTML = "";
      body.innerHTML = '<div class="panel">No latency results yet. Run <code>cg-latency --js dashboard/data/latency.js</code>.</div>';
      return;
    }
    src.innerHTML = S.latencySets.length > 1 ? S.latencySets.map(function (s) {
      return '<button data-lat="' + s.key + '" aria-pressed="' + (s.key === S.latencyKey) + '">' + esc(s.label) + "</button>";
    }).join("") : "";
    var set = S.latencySets.filter(function (s) { return s.key === S.latencyKey; })[0] || S.latencySets[0];
    var sum = C.latencySummary(set.data);
    var n = sum.normal, rt = sum.realtime;
    var maxW = Math.max(n ? n.latency.max_us : 0, rt ? rt.latency.max_us : 0, 1);
    var logw = function (v) { return Math.max(2, Math.log10(1 + v) / Math.log10(1 + maxW) * 100); };
    var cmp = (n && rt) ? '<div class="panel compare"><h2>Worst case, side by side</h2>' +
      '<div class="row"><span>Normal priority</span><span><i class="bar normal" style="display:block;width:' + logw(n.latency.max_us).toFixed(1) + '%"></i></span><span class="v">' + C.fmtUs(n.latency.max_us) + "</span></div>" +
      '<div class="row"><span>Real-time priority</span><span><i class="bar realtime" style="display:block;width:' + logw(rt.latency.max_us).toFixed(1) + '%"></i></span><span class="v">' + C.fmtUs(rt.latency.max_us) + "</span></div>" +
      (sum.ratio ? '<div class="note">With real-time priority the slowest alarm was <b>' + sum.ratio.toFixed(0) + "×</b> faster. Bar lengths use a log scale.</div>" : "") +
      "</div>" : "";
    body.innerHTML = '<div class="measured">Measured on: <b>' + esc(sum.measuredOn) + "</b></div>" +
      '<div class="lat-grid">' + runCard(n, "normal") + runCard(rt, "realtime") + "</div>" + cmp +
      '<div class="note">' + sum.samples + " alarms per run, one sensor reading every " + set.data.period_us + " µs" +
      (sum.noise ? ", with " + sum.noiseThreads + " low-priority tasks keeping every CPU busy" : ", no CPU flood") +
      ". Clock: CLOCK_MONOTONIC. Messaging: " + esc(sum.ipc) + ". Recorded " + esc(sum.when) +
      ". These are measured numbers, not estimates; the sensors are simulated but the timing is real. Results from one machine are not a promise for another.</div>";
  }

  /* ---------------- player ---------------- */

  function selectedLen() { var c = S.clinics[S.selected]; return c ? c.len : 0; }

  function syncPlayer() {
    var st = currentStatus();
    $("p-play").textContent = S.playing ? "❚❚" : "▶";
    $("p-play").setAttribute("aria-label", S.playing ? "Pause" : "Play");
    var slider = $("p-time");
    slider.max = selectedLen();
    if (document.activeElement !== slider) slider.value = Math.floor(S.t);
    $("p-clock").textContent = st ? st.clock : "--:--";
    var c = S.clinics[S.selected];
    $("p-scen").textContent = c ? c.meta.scenario + " · replay of a recorded run" : "";
  }

  function setupPlayer() {
    var sel = $("p-clinic");
    sel.innerHTML = S.order.map(function (id) {
      var c = S.clinics[id];
      return '<option value="' + esc(id) + '">' + esc((c.meta.clinic_name || id) + " - " + c.meta.scenario) + "</option>";
    }).join("");
    sel.value = S.selected;
    sel.addEventListener("change", function () { selectClinic(sel.value, true); });
    $("p-speed").value = String(S.speed);
    if ($("p-speed").value !== String(S.speed)) {
      var o = document.createElement("option"); o.value = S.speed; o.textContent = S.speed + " min/s";
      $("p-speed").appendChild(o); $("p-speed").value = String(S.speed);
    }
    $("p-speed").addEventListener("change", function () { S.speed = parseFloat($("p-speed").value) || 4; });
    $("p-play").addEventListener("click", togglePlay);
    $("p-time").addEventListener("input", function () { S.t = parseFloat($("p-time").value) || 0; S.prevForMap = null; render(); });
    document.addEventListener("keydown", function (e) {
      if (e.code === "Space" && e.target === document.body) { e.preventDefault(); togglePlay(); }
    });
  }

  function togglePlay() {
    if (!S.playing && S.t >= selectedLen()) { S.t = 0; S.acked = {}; S.prevForMap = null; }
    S.playing = !S.playing;
    syncPlayer();
  }

  function selectClinic(id, restart) {
    if (!S.clinics[id]) return;
    S.selected = id;
    if (restart) { S.t = 0; S.acked = {}; S.playing = true; }
    $("p-clinic").value = id;
    S.prevForMap = null;
    render();
  }


  /* ---------------- medicines view (Layer 3) ---------------- */

  function setHtml(id, html) {
    var el = $(id);
    if (el && el.dataset.html !== html) { el.innerHTML = html; el.dataset.html = html; }
  }

  function renderStore() {
    var st = currentStatus();
    if (!st) return;
    $("s-name").textContent = "Medicine store · " + st.clinic.name + " · " + st.clock;
    var meds = st.medicine || [];
    var flags = C.medicineFlags(meds);
    setHtml("s-flags", flags.map(function (f) {
      return '<li class="' + f.level + '"><b>' + esc(f.name) + "</b>: " + esc(f.text) + "</li>";
    }).join("") || '<li class="green">All medicines in date, in stock and checked.</li>');

    var store = st.store || { scans: 0, scans_failed: 0, notes: 0, recent_scans: [] };
    $("s-scan-sum").textContent = store.scans + " packs scanned tonight, " + store.scans_failed + " failed · " +
      store.notes + " signed delivery note" + (store.notes === 1 ? "" : "s") + (store.date ? " · " + store.date : "");
    setHtml("s-scans", (store.recent_scans || []).slice().reverse().map(function (x) {
      var good = x.result === "GENUINE";
      return "<li><time>" + esc(C.clockFromMinute(st.start_of_day || 0, x.minute)) + "</time><span>" +
        esc(x.item || "unknown product") + (x.lot ? ' <span class="muted">lot ' + esc(x.lot) + "</span>" : "") +
        '</span><span class="tag ' + (good ? "ok" : "bad") + '">' + esc(C.scanWord(x.result)) + "</span></li>";
    }).join("") || '<li><span></span><span class="muted">No deliveries scanned yet.</span><span></span></li>');

    setHtml("s-items", meds.map(function (m) {
      var lvl = (m.failed_packs || m.freeze_exposed || m.heat_exposed || m.stock === 0) ? "red" :
        (m.stock <= m.reorder_at || m.expired_units) ? "amber" : "";
      var lots = (m.lots || []).map(function (l) {
        return '<tr class="' + (l.days_left <= 30 ? "soon" : "") + '"><td>' + esc(l.lot) + "</td><td>" + l.qty +
          "</td><td>" + esc(C.lotWord(l.days_left)) + "</td></tr>";
      }).join("");
      if (m.expired_units)
        lots += '<tr class="gone"><td>' + esc(m.expired_lot || "expired") + "</td><td>" + m.expired_units + "</td><td>expired</td></tr>";
      return '<article class="med ' + lvl + '"><div class="med-top"><span class="med-name">' + esc(m.name) +
        '</span><span class="med-stock">' + m.stock + ' <span class="muted small">' + esc(m.unit || "") + "</span></span></div>" +
        '<div class="med-use">' + esc(m.use) + " · " + esc(m.store === "shelf" ? "shelf" : "vaccine fridge") +
        " · reorder at " + m.reorder_at + "</div>" +
        (lots ? '<table class="lots">' + lots + "</table>" : "") + "</article>";
    }).join(""));
  }

  var NET_POS = [[130, 70], [270, 55], [150, 205], [70, 140], [345, 150]];
  // the plain drawing uses the same fictional sites as the satellite map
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

  function renderNetwork() {
    var D = window.CG_DISTRICT;
    if (!D) {
      setHtml("d3-cmp", '<div class="panel muted">No district month found (dashboard/data/district.js). Run <code>make district</code>.</div>');
      return;
    }
    var day = Math.max(0, Math.min(D.days - 1, Math.floor(S.dDay)));
    var v = C.districtDay(D, S.dRun, day);
    var w = C.districtDay(D, "with_network", day), a = C.districtDay(D, "without_network", day);
    $("d3-day").max = D.days - 1;
    if (String($("d3-day").value) !== String(day)) $("d3-day").value = day;
    $("d3-date").textContent = v.date;
    $("d3-daynum").textContent = "day " + (day + 1) + " of " + D.days;
    $("d3-play").textContent = S.dPlaying ? "❚❚" : "▶";
    document.querySelectorAll(".seg button").forEach(function (b) {
      b.setAttribute("aria-pressed", b.dataset.run === S.dRun ? "true" : "false");
    });

    var ws = D.with_network.summary, as = D.without_network.summary;
    function kpi(k, net, alone) {
      return '<div class="kpi"><div class="k">' + esc(k) + '</div><div class="v"><b>' + net + "</b><s>alone " + alone + "</s></div></div>";
    }
    setHtml("d3-cmp",
      kpi("Doses, tablets, sachets not given (so far)", w.turnedAway, a.turnedAway) +
      kpi("Clinic-medicine days out of stock (so far)", w.outDays, a.outDays) +
      kpi("Units expired on a shelf (month)", ws.expired, as.expired) +
      kpi("Outbreak spotted", ws.outbreak_day >= 0 ? D.dates[ws.outbreak_day] : "-",
          as.outbreak_day >= 0 ? D.dates[as.outbreak_day] : "never"));

    // map: satellite if this browser can draw it, else roads, clinics, tonight's transfers
    var svg = "", i, j;
    if (renderNetworkSat(D, v)) svg = null;
    if (svg !== null) {
    svg += '<defs><marker id="d3-arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">' +
      '<path d="M0 0L10 5L0 10z" fill="#48c6dc"/></marker></defs>';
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
        " " + x2.toFixed(1) + " " + y2.toFixed(1) + '"/>';
      svg += '<text class="qty" x="' + mx.toFixed(1) + '" y="' + my.toFixed(1) + '" text-anchor="middle">' + t.qty + "</text>";
    });
    v.rows.forEach(function (r) {
      var p = NET_POS[r.clinic];
      svg += '<circle class="node ' + r.level + '" cx="' + p[0] + '" cy="' + p[1] + '" r="11"/>' +
        '<text x="' + p[0] + '" y="' + (p[1] + 27) + '" text-anchor="middle">' + esc(r.name) + "</text>";
    });
    }
    if (svg !== null) setHtml("d3-map", svg);

    // days of stock left per clinic and medicine
    var th = "<tr><th>Days of stock</th>" + D.items.map(function (it) { return "<th>" + esc(it.name) + "</th>"; }).join("") + "</tr>";
    setHtml("d3-table", th + v.rows.map(function (r) {
      return "<tr><th>" + esc(r.name) + "</th>" + r.cells.map(function (c) {
        var txt = c.stock === 0 ? "out" : c.cover >= 99 ? "99+" : c.cover.toFixed(c.cover < 10 ? 1 : 0);
        return '<td class="' + c.level + '" title="' + c.stock + " " + esc(D.items[c.item].unit) + ' on hand">' + txt + "</td>";
      }).join("") + "</tr>";
    }).join(""));

    setHtml("d3-moves", v.transfers.map(function (t) {
      return "<li><b>Move " + t.qty + " " + esc(D.items[t.item].unit) + " of " + esc(D.items[t.item].name) + "</b> " +
        esc(D.clinics[t.from].short) + " → " + esc(D.clinics[t.to].short) + '. <span class="muted">' + esc(t.reason) + "</span></li>";
    }).join("") || '<li class="muted">' + (S.dRun === "without_network" ? "Alone, no clinic knows what the others have." :
      "No transfers needed tonight.") + "</li>");
    setHtml("d3-alerts", v.alerts.slice(0, 6).map(function (al) {
      return '<li class="' + esc(al.kind) + '"><span class="when">' + esc(D.dates[al.day]) + "</span><b>" +
        esc(al.kind === "OUTBREAK" ? "Early warning" : al.kind === "RAN_OUT" ? "Ran out" : "Emergency delivery") +
        "</b> " + esc(al.text) + "</li>";
    }).join("") || '<li class="muted">None yet.</li>');
    $("d3-note").textContent = D.note + " Day 1 is " + D.dates[0] + ".";
  }

  function renderMeds() {
    renderStore();
    renderNetwork();
  }

  /* ---------------- views + loop ---------------- */

  function showView(v) {
    if (["nurse", "district", "meds", "map", "latency"].indexOf(v) < 0) v = "nurse";
    S.view = v;
    document.querySelectorAll(".tabs button").forEach(function (b) {
      b.setAttribute("aria-selected", b.dataset.view === v ? "true" : "false");
    });
    ["nurse", "district", "meds", "map", "latency"].forEach(function (k) { $("view-" + k).hidden = k !== v; });
    if (v === "map") S.prevForMap = null;
    render();
    ["d", "d3"].forEach(function (k) { if (SAT[k]) SAT[k].resize(); });
  }

  function render() {
    if (!S.mode) return;
    if (S.view === "nurse") renderNurse();
    else if (S.view === "district") renderDistrict();
    else if (S.view === "meds") renderMeds();
    else if (S.view === "map") renderMap();
    else if (S.view === "latency") renderLatency();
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
      S.dDay += dt * 1.5;   // 1.5 days a second
      if (S.dDay >= window.CG_DISTRICT.days - 1) { S.dDay = window.CG_DISTRICT.days - 1; S.dPlaying = false; }
    }
    if (ts - lastRender > 200 && (S.mode === "replay" || S.view === "district" || S.view === "meds")) {
      lastRender = ts;
      render();
    }
    requestAnimationFrame(tick);
  }

  function wire_ui() {
    document.querySelectorAll(".tabs button").forEach(function (b) {
      b.addEventListener("click", function () { showView(b.dataset.view); });
    });
    $("n-lifelines").addEventListener("click", function (e) {
      var btn = e.target.closest(".ack");
      if (btn) ack(btn.dataset.source, btn.dataset.code);
    });
    $("d-list").addEventListener("click", function (e) {
      var card = e.target.closest(".clinic-card");
      if (!card) return;
      if (card.dataset.clinic !== "live" && S.mode === "replay") selectClinic(card.dataset.clinic, false);
      showView("nurse");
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
    document.querySelectorAll(".seg button").forEach(function (b) {
      b.addEventListener("click", function () { S.dRun = b.dataset.run; render(); });
    });
    $("l-sources").addEventListener("click", function (e) {
      var b = e.target.closest("button[data-lat]");
      if (b) { S.latencyKey = b.dataset.lat; renderLatency(); }
    });
  }

  function start() {
    loadReplays();
    loadLatency();
    wire_ui();
    decideMode().then(function (mode) {
      S.mode = mode;
      setModeBadge();
      if (mode === "replay") {
        if (!S.order.length) {
          $("view-nurse").innerHTML = '<div class="panel">No recorded scenarios found (dashboard/replay/*.js). Run <code>make replays</code>.</div>';
          return;
        }
        $("player").hidden = false;
        setupPlayer();
      } else {
        pollLive();
      }
      showView(S.view);
      requestAnimationFrame(tick);
    });
  }

  start();
})();
