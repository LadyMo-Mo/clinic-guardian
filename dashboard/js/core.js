/*
 * Clinic Guardian dashboard - pure logic (no DOM).
 *
 * Shared by the browser (window.CGCore) and the tests (node: require()).
 * Everything here works on the status JSON the guardian serves at
 * /api/status or recorded with --record. All data is SIMULATED.
 *
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  var LEVEL_RANK = { green: 0, amber: 1, red: 2 };

  /* Apply a patch made by tools/compact_replay.py:
   *   {"$m": {...}}         merge keys into the old object
   *   {"$l": [[i, patch]]}  patch items of a list
   *   anything else         replaces the old value */
  function applyPatch(old, patch) {
    if (patch && typeof patch === "object" && !Array.isArray(patch)) {
      if (Object.prototype.hasOwnProperty.call(patch, "$m") && old && typeof old === "object") {
        var out = {};
        Object.keys(old).forEach(function (k) { out[k] = old[k]; });
        Object.keys(patch.$m).forEach(function (k) { out[k] = applyPatch(old[k], patch.$m[k]); });
        return out;
      }
      if (Object.prototype.hasOwnProperty.call(patch, "$l") && Array.isArray(old)) {
        var list = old.slice();
        patch.$l.forEach(function (p) { list[p[0]] = applyPatch(old[p[0]], p[1]); });
        return list;
      }
    }
    return patch;
  }

  /* Turn a recorded replay into full frames (events kept per frame). */
  function expandReplay(rep) {
    var frames = [], prev = null;
    (rep.frames || []).forEach(function (f) {
      var full;
      if (f.d && prev) {
        full = {};
        Object.keys(prev).forEach(function (k) { full[k] = prev[k]; });
        Object.keys(f).forEach(function (k) {
          if (k === "d") return;
          full[k] = (k === "events") ? f[k] : applyPatch(prev[k], f[k]);
        });
      } else {
        full = f;
      }
      frames.push(full);
      prev = full;
    });
    return frames;
  }

  /* Index of the last frame at or before sim minute t (frames sorted). */
  function frameIndexAt(frames, t) {
    var lo = 0, hi = frames.length - 1, best = 0;
    if (!frames.length) return -1;
    if (t < frames[0].sim_minute) return 0;
    while (lo <= hi) {
      var mid = (lo + hi) >> 1;
      if (frames[mid].sim_minute <= t) { best = mid; lo = mid + 1; } else { hi = mid - 1; }
    }
    return best;
  }

  /* All events up to and including frame i, oldest first, no duplicates. */
  function eventsUpTo(frames, i) {
    var seen = {}, out = [];
    for (var k = 0; k <= i && k < frames.length; k++) {
      (frames[k].events || []).forEach(function (e) {
        if (!seen[e.id]) { seen[e.id] = 1; out.push(e); }
      });
    }
    out.sort(function (a, b) { return a.id - b.id; });
    return out;
  }

  /* Merge new events into a list (live mode), keeping the last `max`. */
  function mergeEvents(list, fresh, max) {
    var seen = {};
    list.forEach(function (e) { seen[e.id] = 1; });
    (fresh || []).forEach(function (e) { if (!seen[e.id]) { list.push(e); seen[e.id] = 1; } });
    list.sort(function (a, b) { return a.id - b.id; });
    return list.length > (max || 200) ? list.slice(list.length - (max || 200)) : list;
  }

  function levelRank(l) { return LEVEL_RANK[l] || 0; }

  function alarmKey(clinicId, source, code) { return clinicId + "/" + source + "/" + code; }

  /* Lifelines with dashboard-side acknowledgements applied (replay mode). */
  function lifelinesWithAcks(status, acked) {
    var id = status.clinic ? status.clinic.id : "";
    return (status.lifelines || []).map(function (l) {
      var c = {};
      Object.keys(l).forEach(function (k) { c[k] = l[k]; });
      if (l.source && acked && acked[alarmKey(id, l.source, l.code)]) c.acked = true;
      return c;
    });
  }

  /* How bad is a clinic right now: higher = worse. */
  function severityScore(status) {
    var reds = 0, ambers = 0, unacked = 0;
    (status.lifelines || []).forEach(function (l) {
      if (l.level === "red") reds++;
      else if (l.level === "amber") ambers++;
      if (l.level !== "green" && !l.acked) unacked++;
    });
    return reds * 100 + ambers * 10 + unacked;
  }

  /* District view: worst problems first, then by name. */
  function sortClinics(list) {
    return list.slice().sort(function (a, b) {
      var d = severityScore(b.status) - severityScore(a.status);
      if (d) return d;
      return String(a.status.clinic.name).localeCompare(String(b.status.clinic.name));
    });
  }

  /* The single most important sentence for a clinic. */
  function topProblem(status) {
    var worst = null;
    (status.lifelines || []).forEach(function (l) {
      if (l.level === "green") return;
      if (!worst || levelRank(l.level) > levelRank(worst.level)) worst = l;
    });
    return worst ? worst.message : "All lifelines normal";
  }

  /* A fridge out of its safe range, exactly as the guardian's alarm puts it.
   * Home, Power and Medicine all read this, so the level and the sentence are
   * the same everywhere. */
  function fridgeAlert(status, id) {
    var a = (status.alarms || []).filter(function (x) {
      return x.source === id && (x.code === "TEMP_HIGH" || x.code === "TEMP_LOW");
    })[0];
    if (!a) return null;
    return { code: a.code, warm: a.code === "TEMP_HIGH", level: a.severity === "CRITICAL" ? "red" : "amber",
             message: a.message, since: clockFromMinute(status.start_of_day || 0, a.since_minute || 0) };
  }

  /* A medicine kept in a fridge that is too warm right now. */
  function medAtRisk(status, m) {
    if (!m || !m.store || m.store === "shelf") return null;
    var f = fridgeAlert(status, m.store);
    if (!f || !f.warm) return null;
    return { level: f.level, text: "AT RISK - fridge too warm since " + f.since };
  }

  /* How full a medicine is, against the clinic's full stock level. */
  function stockShare(m) {
    var full = m.full_at > 0 ? m.full_at : Math.max(m.stock, (m.reorder_at || 0) * 2, 1);
    return { full: full, share: Math.max(0, Math.min(1, m.stock / full)) };
  }

  function levelWord(level) {
    return level === "red" ? "Act now" : level === "amber" ? "Check" : "OK";
  }

  function clockFromMinute(startOfDay, minute) {
    var m = ((startOfDay + minute) % 1440 + 1440) % 1440;
    var h = Math.floor(m / 60), mm = m % 60;
    return (h < 10 ? "0" : "") + h + ":" + (mm < 10 ? "0" : "") + mm;
  }

  /* Which power lines are live on the clinic map. */
  function powerFlows(status) {
    var p = status.power || {}, loads = status.loads || [];
    var gridLive = !!(p.grid_ok && p.grid_connected && p.source === "grid");
    var solarLive = (p.solar_w || 0) > 1;
    var batteryLive = p.source === "battery";
    var surge = !!(p.isolated || (p.grid_v && p.grid_v > 260));
    var out = { grid: gridLive, solar: solarLive, battery: batteryLive, surge: surge,
                charging: gridLive && (p.battery_soc || 0) < 0.999, loads: {} };
    loads.forEach(function (l) { out.loads[l.id] = { on: !!l.on, coasting: !!l.coasting, tier: l.tier, why: l.why }; });
    return out;
  }

  /* Loads that went dark (or came back) between two statuses. */
  function loadChanges(prev, next) {
    var cut = [], back = [], before = {};
    if (!prev) return { cut: cut, back: back };
    (prev.loads || []).forEach(function (l) { before[l.id] = l.on; });
    (next.loads || []).forEach(function (l) {
      if (before[l.id] === true && !l.on) cut.push(l.id);
      if (before[l.id] === false && l.on) back.push(l.id);
    });
    return { cut: cut, back: back };
  }

  /* Latency results for the panel. */
  function latencySummary(lat) {
    if (!lat || !lat.runs) return null;
    var byName = {};
    lat.runs.forEach(function (r) { byName[r.name] = r; });
    var n = byName.normal, rt = byName.realtime;
    var s = {
      measuredOn: lat.measured_on, when: lat.timestamp_utc, samples: lat.samples_per_run,
      noise: lat.noise, noiseThreads: lat.noise_threads, ipc: lat.ipc,
      normal: n, realtime: rt, rtGranted: !!(rt && rt.rt_granted), ratio: null
    };
    if (n && rt && rt.rt_granted && rt.latency.max_us > 0)
      s.ratio = n.latency.max_us / rt.latency.max_us;
    return s;
  }

  /* A run measured inside an emulator (QEMU with no KVM): every step runs in
   * software, so its clock times are not clinic-grade figures. Only the gap
   * between the two runs means something there. */
  function isEmulated(lat) {
    return !!lat && /emulat|no kvm|without kvm|\btcg\b/i.test(String(lat.measured_on || ""));
  }

  /* Histogram rows with bar widths 0..1 on a square-root scale, so a few
   * slow outliers stay visible next to thousands of fast alarms. */
  function histogramBars(stats) {
    var rows = (stats && stats.histogram) || [];
    var max = 0;
    rows.forEach(function (r) { if (r.count > max) max = r.count; });
    var first = -1, last = -1;
    rows.forEach(function (r, i) { if (r.count > 0) { if (first < 0) first = i; last = i; } });
    if (first < 0) return [];
    return rows.slice(first, last + 1).map(function (r) {
      return { label: r.label, count: r.count, width: max ? Math.sqrt(r.count / max) : 0 };
    });
  }

  function fmtUs(us) {
    if (us === null || us === undefined || isNaN(us)) return "-";
    if (us >= 1000000) return (us / 1000000).toFixed(us >= 10000000 ? 1 : 2) + " s";
    if (us >= 1000) return (us / 1000).toFixed(us >= 10000 ? 0 : 1) + " ms";
    return (us >= 100 ? us.toFixed(0) : us.toFixed(1)) + " µs";
  }


  /* ---------- Layer 3: medicine store + district network ---------- */

  /* days of cover x10 -> level */
  function coverLevel(cover10) {
    if (cover10 < 20) return "red";
    if (cover10 < 60) return "amber";
    return "green";
  }

  function lotWord(daysLeft) {
    if (daysLeft < 0) return "expired";
    if (daysLeft === 0) return "expires today";
    if (daysLeft === 1) return "expires tomorrow";
    if (daysLeft < 60) return daysLeft + " days left";
    return Math.round(daysLeft / 30) + " months left";
  }

  var SCAN_WORDS = {
    GENUINE: "genuine", BAD_CODE: "unreadable", BAD_CHECK_DIGIT: "bad product number",
    UNKNOWN_PRODUCT: "unknown product", EXPIRED: "expired", NOT_ON_NOTE: "not on any delivery note",
    MISMATCH: "doesn't match its note", DUPLICATE: "copied code", RECALLED: "recalled batch"
  };
  function scanWord(result) { return SCAN_WORDS[result] || String(result || "").toLowerCase(); }

  /* Medicine items that need the nurse, worst first. */
  function medicineFlags(meds) {
    var out = [];
    (meds || []).forEach(function (m) {
      if (m.failed_packs) out.push({ level: "red", name: m.name, text: m.failed_packs + " suspect pack set aside - " + m.failed_reason });
      if (m.freeze_exposed) out.push({ level: "red", name: m.name, text: "may have frozen - shake test" });
      else if (m.heat_exposed) out.push({ level: "red", name: m.name, text: "got too warm - check before use" });
      if (m.stock === 0) out.push({ level: "red", name: m.name, text: "out of stock" });
      else if (m.stock <= m.reorder_at) out.push({ level: "amber", name: m.name, text: "running low (" + m.stock + " left)" });
      if (m.expired_units) out.push({ level: "amber", name: m.name, text: m.expired_units + " " + (m.unit || "units") + " out of date - take off the shelf" });
    });
    out.sort(function (a, b) { return levelRank(b.level) - levelRank(a.level); });
    return out;
  }

  /* One day of the district month for one run ("with_network" or
   * "without_network"). */
  function districtDay(D, run, day) {
    var R = D[run];
    day = Math.max(0, Math.min(D.days - 1, Math.floor(day)));
    var rows = D.clinics.map(function (c, ci) {
      var worst = "green";
      var cells = D.items.map(function (it, ii) {
        var cover10 = R.cover10[day][ci][ii], stock = R.stock[day][ci][ii];
        var lvl = stock === 0 ? "red" : coverLevel(cover10);
        if (levelRank(lvl) > levelRank(worst)) worst = lvl;
        return { item: ii, stock: stock, cover: cover10 / 10, level: lvl,
                 demand: D.demand[day][ci][ii], served: R.served[day][ci][ii] };
      });
      return { clinic: ci, name: c.short, cells: cells, level: worst };
    });
    var turnedAway = 0, outDays = 0;
    for (var d = 0; d <= day; d++) {
      for (var ci = 0; ci < D.clinics.length; ci++) {
        for (var ii = 0; ii < D.items.length; ii++) {
          turnedAway += D.demand[d][ci][ii] - R.served[d][ci][ii];
          if (R.stock[d][ci][ii] === 0) outDays++;
        }
      }
    }
    return {
      day: day, date: D.dates[day], rows: rows,
      transfers: R.transfers.filter(function (t) { return t.day === day; }),
      alerts: R.alerts.filter(function (a) { return a.day <= day; }).slice().reverse(),
      turnedAway: turnedAway, outDays: outDays
    };
  }

  var api = {
    applyPatch: applyPatch, expandReplay: expandReplay, frameIndexAt: frameIndexAt,
    eventsUpTo: eventsUpTo, mergeEvents: mergeEvents, levelRank: levelRank, alarmKey: alarmKey,
    lifelinesWithAcks: lifelinesWithAcks, severityScore: severityScore, sortClinics: sortClinics,
    topProblem: topProblem, levelWord: levelWord, clockFromMinute: clockFromMinute,
    powerFlows: powerFlows, loadChanges: loadChanges, latencySummary: latencySummary, isEmulated: isEmulated,
    histogramBars: histogramBars, fmtUs: fmtUs,
    coverLevel: coverLevel, lotWord: lotWord, fridgeAlert: fridgeAlert, medAtRisk: medAtRisk, stockShare: stockShare, scanWord: scanWord, medicineFlags: medicineFlags,
    districtDay: districtDay
  };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGCore = api;
})(this);
