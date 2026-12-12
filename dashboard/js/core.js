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
    if (us >= 1000) return (us / 1000).toFixed(us >= 10000 ? 0 : 1) + " ms";
    return (us >= 100 ? us.toFixed(0) : us.toFixed(1)) + " µs";
  }

  var api = {
    applyPatch: applyPatch, expandReplay: expandReplay, frameIndexAt: frameIndexAt,
    eventsUpTo: eventsUpTo, mergeEvents: mergeEvents, levelRank: levelRank, alarmKey: alarmKey,
    lifelinesWithAcks: lifelinesWithAcks, severityScore: severityScore, sortClinics: sortClinics,
    topProblem: topProblem, levelWord: levelWord, clockFromMinute: clockFromMinute,
    powerFlows: powerFlows, loadChanges: loadChanges, latencySummary: latencySummary,
    histogramBars: histogramBars, fmtUs: fmtUs
  };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGCore = api;
})(this);
