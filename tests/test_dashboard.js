/*
 * Dashboard tests (node, no browser needed):
 *   1. core.js logic: patches, replays, sorting, latency summary
 *   2. every recorded replay rebuilds into valid, ordered frames
 *   3. a smoke run of app.js on a tiny stand-in DOM: every view renders in
 *      replay mode and in live mode without throwing, and shows the words
 *      the nurse needs.
 *
 * Run: node tests/test_dashboard.js   (or make test)
 * SPDX-License-Identifier: MIT
 */
"use strict";
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const C = require("../dashboard/js/core.js");

const ROOT = path.join(__dirname, "..", "dashboard");
let checks = 0, fails = 0;
function ok(cond, what) {
  checks++;
  if (!cond) { fails++; console.log("FAIL: " + what); }
}

/* ---------- 1. core logic ---------- */
{
  ok(C.coverLevel(15) === "red" && C.coverLevel(40) === "amber" && C.coverLevel(200) === "green", "coverLevel");
  ok(C.lotWord(-1) === "expired" && C.lotWord(0) === "expires today" && C.lotWord(200) === "7 months left", "lotWord");
  ok(C.scanWord("DUPLICATE") === "copied code", "scanWord");
  const fl = C.medicineFlags([{ name: "A", stock: 3, reorder_at: 5 }, { name: "B", stock: 9, reorder_at: 5, failed_packs: 1, failed_reason: "x" }]);
  ok(fl.length === 2 && fl[0].name === "B" && fl[0].level === "red", "medicineFlags: worst first");
}
{
  const old = { a: 1, b: { c: 2, d: 3 }, l: [{ x: 1 }, { x: 2 }] };
  const p = { $m: { b: { $m: { d: 4 } }, l: { $l: [[1, { $m: { x: 5 } }]] } } };
  const n = C.applyPatch(old, p);
  ok(n.a === 1 && n.b.c === 2 && n.b.d === 4, "applyPatch merges nested keys");
  ok(n.l[0].x === 1 && n.l[1].x === 5, "applyPatch patches list items");
  ok(old.b.d === 3 && old.l[1].x === 2, "applyPatch leaves the old value untouched");
  ok(C.applyPatch(old, [1, 2])[1] === 2, "a plain value replaces the old one");

  const frames = [{ sim_minute: 0 }, { sim_minute: 5 }, { sim_minute: 9 }];
  ok(C.frameIndexAt(frames, 0) === 0 && C.frameIndexAt(frames, 7) === 1 && C.frameIndexAt(frames, 99) === 2,
     "frameIndexAt finds the frame in effect");
  ok(C.clockFromMinute(1080, 360) === "00:00" && C.clockFromMinute(1080, 425) === "01:05", "clock wraps at midnight");

  const mk = (name, levels) => ({ status: { clinic: { name }, lifelines: levels.map((l) => ({ level: l, acked: false })) } });
  const sorted = C.sortClinics([mk("Calm", ["green", "green"]), mk("Bad", ["red", "green"]), mk("Meh", ["amber", "green"])]);
  ok(sorted.map((c) => c.status.clinic.name).join() === "Bad,Meh,Calm", "district puts the worst clinic first");

  const ev = C.mergeEvents([{ id: 1 }, { id: 2 }], [{ id: 2 }, { id: 3 }], 10);
  ok(ev.map((e) => e.id).join() === "1,2,3", "events merge without duplicates");

  ok(C.fmtUs(55.5) === "55.5 µs" && C.fmtUs(6994.5) === "7.0 ms" && C.fmtUs(150) === "150 µs", "time formatting");

  const st = { clinic: { id: "c" }, lifelines: [{ level: "red", source: "s", code: "K", acked: false }] };
  const acked = C.lifelinesWithAcks(st, { "c/s/K": true });
  ok(acked[0].acked === true && st.lifelines[0].acked === false, "dashboard acknowledgement marks a copy");

  const prev = { loads: [{ id: "a", on: true }, { id: "b", on: false }] };
  const next = { loads: [{ id: "a", on: false }, { id: "b", on: true }] };
  const ch = C.loadChanges(prev, next);
  ok(ch.cut.join() === "a" && ch.back.join() === "b", "map sees a load cut and a load restored");
}

/* ---------- latency results ---------- */
function loadScript(file, sandbox) {
  vm.runInNewContext(fs.readFileSync(file, "utf8"), sandbox, { filename: file });
}
{
  const sb = { window: {} };
  loadScript(path.join(ROOT, "data", "latency.js"), sb);
  const lat = sb.window.CG_LATENCY;
  ok(lat && lat.schema === "clinic-guardian.latency.v1", "latency.js holds the results");
  const json = JSON.parse(fs.readFileSync(path.join(__dirname, "..", "results", "latency.json"), "utf8"));
  ok(JSON.stringify(json) === JSON.stringify(lat), "latency.js and results/latency.json are the same run");
  ok(typeof lat.measured_on === "string" && lat.measured_on.length > 3, "results say where they were measured");
  const s = C.latencySummary(lat);
  ok(s.normal && s.realtime, "both runs present");
  ok(s.normal.latency.count > 0 && s.realtime.latency.count > 0, "both runs measured alarms");
  ["min_us", "avg_us", "p99_us", "max_us"].forEach((k) => {
    ok(s.normal.latency[k] > 0 && s.realtime.latency[k] > 0, "latency " + k + " is a real measurement");
  });
  ok(s.normal.latency.min_us <= s.normal.latency.avg_us && s.normal.latency.avg_us <= s.normal.latency.max_us, "min <= avg <= max");
  const sum = (r) => r.latency.histogram.reduce((a, b) => a + b.count, 0);
  ok(sum(s.normal) === s.normal.latency.count && sum(s.realtime) === s.realtime.latency.count, "histograms count every alarm");
  ok(C.histogramBars(s.normal.latency).every((b) => b.width >= 0 && b.width <= 1), "histogram bars are scaled 0..1");
}

/* ---------- 2. replays ---------- */
const replayDir = path.join(ROOT, "replay");
const replayFiles = fs.readdirSync(replayDir).filter((f) => f.endsWith(".js")).sort();
ok(replayFiles.length >= 5, "five recorded clinics");
const allReplays = {};
replayFiles.forEach((f) => {
  const sb = { window: {} };
  loadScript(path.join(replayDir, f), sb);
  Object.assign(allReplays, sb.window.CG_REPLAYS);
});
Object.keys(allReplays).forEach((id) => {
  const rep = allReplays[id];
  const frames = C.expandReplay(rep);
  ok(rep.meta.simulated === true, id + ": marked simulated");
  ok(frames.length === rep.meta.frames, id + ": every frame rebuilt");
  let ordered = true, complete = true, simulated = true;
  frames.forEach((f, i) => {
    if (i && f.sim_minute < frames[i - 1].sim_minute) ordered = false;
    if (!f.lifelines || f.lifelines.length !== 4 || !f.power || !f.loads || !f.clinic) complete = false;
    if (f.simulated !== true) simulated = false;
  });
  ok(ordered, id + ": frames in time order");
  ok(complete, id + ": every frame has power, loads and the four lifelines");
  ok(simulated, id + ": every frame says simulated");
  ok(frames[frames.length - 1].finished === true, id + ": last frame marks the end");
});
{
  const frames = C.expandReplay(allReplays.hornbill);
  const story = C.eventsUpTo(frames, frames.length - 1).map((e) => e.text).join("\n");
  ["power is off", "too cold", "surge", "alarm service", "back"].forEach((w) => {
    ok(story.toLowerCase().includes(w), "full night tells the story: " + w);
  });
  const reds = new Set();
  frames.forEach((f) => f.lifelines.forEach((l) => { if (l.level === "red") reds.add(l.key); }));
  ok(reds.has("cold_chain") && reds.has("power"), "full night turns cold chain and power red");
  let cut = false;
  for (let i = 1; i < frames.length; i++) if (C.loadChanges(frames[i - 1], frames[i]).cut.length) cut = true;
  ok(cut, "full night shows triage cutting a load");
  ok(frames.some((f) => f.alarm_service && f.alarm_service.restarts === 1), "full night shows the alarm service restarted");
}

/* ---------- 3. app.js smoke run on a stand-in DOM ---------- */
function fakeDom() {
  const byId = {};
  function el(tag, id) {
    const e = {
      tagName: tag, id: id || "", children: [], attrs: {}, style: {}, dataset: {}, hidden: false,
      _text: "", _html: "", listeners: {}, value: "", max: 0,
      classList: {
        set: new Set(),
        toggle(c, on) { if (on) this.set.add(c); else this.set.delete(c); },
        contains(c) { return this.set.has(c); }
      },
      set textContent(v) { this._text = String(v); },
      get textContent() { return this._text; },
      set innerHTML(v) { this._html = String(v); },
      get innerHTML() { return this._html; },
      set className(v) { this._cls = v; }, get className() { return this._cls || ""; },
      setAttribute(k, v) { this.attrs[k] = String(v); if (k === "id") { this.id = v; byId[v] = this; } },
      getAttribute(k) { return this.attrs[k]; },
      appendChild(c) { this.children.push(c); if (c.id) byId[c.id] = c; return c; },
      removeChild(c) { this.children = this.children.filter((x) => x !== c); },
      get firstChild() { return this.children[0] || null; },
      addEventListener(t, fn) { (this.listeners[t] = this.listeners[t] || []).push(fn); },
      closest() { return null; }
    };
    Object.defineProperty(e, "id", {
      get() { return this._id; },
      set(v) { this._id = v; if (v) byId[v] = this; }, configurable: true
    });
    e.id = id || "";
    return e;
  }
  const html = fs.readFileSync(path.join(ROOT, "index.html"), "utf8");
  const ids = [...html.matchAll(/id="([^"]+)"/g)].map((m) => m[1]);
  ids.forEach((id) => { byId[id] = el("div", id); });
  const tabs = [...html.matchAll(/data-view="([^"]+)"/g)].map((m) => { const b = el("button"); b.dataset.view = m[1]; return b; });
  const segs = [...html.matchAll(/data-run="([^"]+)"/g)].map((m) => { const b = el("button"); b.dataset.run = m[1]; return b; });
  const document = {
    body: el("body"),
    activeElement: null,
    getElementById: (id) => byId[id] || null,
    querySelectorAll: (sel) => (sel === ".tabs button" ? tabs : sel === ".seg button" ? segs : []),
    createElement: (t) => el(t),
    createElementNS: (ns, t) => el(t),
    addEventListener() {}
  };
  return { document, byId, html };
}

function runApp(opts) {
  const dom = fakeDom();
  const rafs = [];
  const sandbox = {
    console, Date, Math, JSON, String, Number, Object, Array, Set, isNaN, parseFloat, parseInt, encodeURIComponent,
    setTimeout: (fn) => { if (opts.timers) opts.timers.push(fn); return 0; }, clearTimeout() {},
    URLSearchParams,
    location: { search: opts.search || "", protocol: opts.protocol || "file:" },
    document: dom.document,
    requestAnimationFrame: (fn) => rafs.push(fn),
    fetch: opts.fetch || (() => Promise.reject(new Error("no server"))),
    AbortController: undefined,
    Promise
  };
  sandbox.window = sandbox;
  loadScript(path.join(ROOT, "js", "core.js"), sandbox);
  loadScript(path.join(ROOT, "data", "latency.js"), sandbox);
  loadScript(path.join(ROOT, "data", "district.js"), sandbox);
  replayFiles.forEach((f) => loadScript(path.join(replayDir, f), sandbox));
  loadScript(path.join(ROOT, "js", "app.js"), sandbox);
  return { dom, rafs, sandbox };
}

async function smoke() {
  // index.html loads what it needs
  const html = fs.readFileSync(path.join(ROOT, "index.html"), "utf8");
  ok(/SIMULATED/.test(html), "page says SIMULATED");
  replayFiles.forEach((f) => ok(html.includes('src="replay/' + f + '"'), "page loads replay/" + f));
  ok(html.includes('name="viewport"'), "page is set up for phones");
  ok(!/<script[^>]+src="https?:/.test(html) && !/<link[^>]+href="https?:/.test(html), "no outside frameworks or CDNs");
  ok(/Clinic Guardian - a Zeesoo system/.test(html) && /a Zeesoo system/.test(html), "page carries the Zeesoo brand");
  ok(html.includes("#10b981") && html.includes("#f59e0b"), "logo has an emerald eye and an amber eye");
  ok(html.includes('src="vendor/maplibre-gl/maplibre-gl.js"') && fs.existsSync(path.join(ROOT, "vendor", "maplibre-gl", "maplibre-gl.js")),
     "MapLibre is loaded from the repo");
  ok(!/mapbox/i.test(html) && !/mapbox\.com|api\.mapbox/i.test(fs.readFileSync(path.join(ROOT, "js", "satmap.js"), "utf8")), "no Mapbox");
  ok(html.includes('src="js/satmap.js"') && fs.existsSync(path.join(ROOT, "favicon.svg")), "satellite map script and icon present");
  {
    const sb = { window: {} };
    sb.window.window = sb.window;
    vm.runInNewContext(fs.readFileSync(path.join(ROOT, "js", "satmap.js"), "utf8"), sb.window);
    const M = sb.window.CGSatMap;
    ok(M && M.make({}) === null && M.makeStill(null) === null, "with no MapLibre and no page the satellite map steps aside for the plain drawing");
    ok(/EOX/.test(M.imagery.attribution) && /Copernicus Sentinel/.test(M.imagery.attribution), "imagery credit names EOX and Copernicus Sentinel");
  }

  // replay mode, walk through the night on every view
  const app = runApp({ search: "?mode=replay&clinic=hornbill&speed=30" });
  await new Promise((r) => setImmediate(r));
  const $ = (id) => app.dom.byId[id];
  ok($("mode-badge").textContent === "REPLAY", "replay mode with no backend");
  const tabsBtns = app.dom.document.querySelectorAll(".tabs button");
  const tab = (v) => tabsBtns.find((b) => b.dataset.view === v);
  let t = 1;
  let sawRed = false, sawCut = false, threw = null;
  try {
    // play the whole night once on each view
    for (let v = 0; v < tabsBtns.length; v++) {
      tabsBtns[v].listeners.click[0]();
      $("p-time").value = "0";
      $("p-time").listeners.input[0]();
      for (let step = 0; step < 120 && app.rafs.length; step++) {
        t += 600;   // ticks are capped at 0.25 s -> 7.5 sim minutes at 30 min/s
        app.rafs.shift()(t);
        if ($("n-lifelines").innerHTML.includes("life red")) sawRed = true;
        if (($("m-caption").innerHTML || "").includes("Cut by triage")) sawCut = true;
      }
      if (app.sandbox && $("p-play").listeners.click) $("p-play").listeners.click[0]();   // play again from the start
    }
  } catch (e) { threw = e; }
  ok(!threw, "replay run of every view throws nothing" + (threw ? ": " + threw.stack : ""));
  ok($("n-name").textContent === "Hornbill Health Post", "nurse view names the clinic");
  ok(sawRed, "nurse view showed a red lifeline during the night");
  ok($("n-lifelines").innerHTML.includes("Act now") || $("n-lifelines").innerHTML.includes("OK"), "lifeline status words shown");
  ok(sawCut, "clinic map announced a triage cut");
  tab("district").listeners.click[0]();
  ok(($("d-list").innerHTML.match(/clinic-card/g) || []).length === 5, "district view shows five clinics");

  // Layer 3: medicines view after the full night
  tab("meds").listeners.click[0]();
  $("p-time").value = "720";
  $("p-time").listeners.input[0]();
  ok($("s-items").innerHTML.includes("Amoxicillin") && $("s-items").innerHTML.includes("lots"), "store lists medicines with batches");
  ok($("s-scans").innerHTML.includes("not on any delivery note"), "the trader's pack shows as failed");
  ok($("s-scans").innerHTML.includes("genuine"), "the courier's packs show as genuine");
  ok($("s-scan-sum").textContent.includes("5 packs scanned"), "scan counts shown");
  ok($("s-items").innerHTML.includes("ORS2706") && !$("s-items").innerHTML.includes(">ORS2612<"),
     "expired ORS batch gone from usable stock by morning");
  ok($("d3-cmp").innerHTML.includes("alone"), "network vs alone comparison shown");
  ok(($("d3-map").innerHTML.match(/class="node /g) || []).length === 5, "network map shows five clinics");
  ok($("d3-table").innerHTML.includes("Oxytocin"), "days-of-stock table shown");
  // walk the month
  const D = app.sandbox.CG_DISTRICT;
  ok(/Chiweshe, Mazowe District/.test(D.area) && /fictional/.test(D.note), "district is a fictional network in Chiweshe, Mazowe District");
  ok(D.clinics.every((c) => c.lat < -16.7 && c.lat > -17.1 && c.lon > 30.9 && c.lon < 31.35), "every clinic site sits in the Chiweshe area");
  {
    // the map sites agree with the made-up road distances (road ~1.3 x straight line)
    let worst = 0;
    const R = 6371, rad = Math.PI / 180;
    D.clinics.forEach((a, i) => D.clinics.forEach((b, j) => {
      if (i >= j) return;
      const h = Math.sin((b.lat - a.lat) * rad / 2) ** 2 + Math.cos(a.lat * rad) * Math.cos(b.lat * rad) * Math.sin((b.lon - a.lon) * rad / 2) ** 2;
      const km = 2 * R * Math.asin(Math.sqrt(h)) * 1.3;
      worst = Math.max(worst, Math.abs(km - a.km[j]));
    }));
    ok(worst < 4, "map sites match the road distances within 4 km (worst " + worst.toFixed(1) + " km)");
  }
  {
    const d0 = C.districtDay(D, "with_network", 0), dl = C.districtDay(D, "without_network", D.days - 1);
    ok(d0.rows.length === 5 && d0.rows[0].cells.length === 3, "districtDay: 5 clinics x 3 medicines");
    ok(dl.turnedAway === D.without_network.summary.turned_away, "districtDay totals match the month summary");
    ok(C.districtDay(D, "with_network", 999).day === D.days - 1, "districtDay clamps the day");
  }
  let sawMove = false, sawOutbreak = false;
  for (let d = 0; d < D.days; d++) {
    $("d3-day").value = String(d);
    $("d3-day").listeners.input[0]();
    if ($("d3-moves").innerHTML.includes("Move ")) sawMove = true;
    if ($("d3-alerts").innerHTML.includes("Early warning")) sawOutbreak = true;
  }
  ok(sawMove, "the month shows transfers");
  ok(sawOutbreak, "the month shows the outbreak warning");
  const segs = app.dom.document.querySelectorAll(".seg button");
  segs.find((b) => b.dataset.run === "without_network").listeners.click[0]();
  ok($("d3-moves").innerHTML.includes("Alone"), "alone run has no transfers");
  segs.find((b) => b.dataset.run === "with_network").listeners.click[0]();
  $("d3-play").listeners.click[0]();
  ok($("d3-play").textContent === "❚❚", "month player plays");

  tab("latency").listeners.click[0]();
  ok($("l-body").innerHTML.includes("Measured on"), "latency panel says where it was measured");
  ok($("l-body").innerHTML.includes("worst case"), "latency panel shows worst case");

  // a QNX result file written by `cg-latency --js` (it sets window.CG_LATENCY again)
  const linux = app.sandbox.CG_LATENCY;
  const qnxScript = app.dom.document.body.children.find((c) => c.src === "data/latency-qnx.js");
  ok(!!qnxScript, "dashboard looks for data/latency-qnx.js");
  if (qnxScript) {
    const q = JSON.parse(JSON.stringify(linux));
    q.measured_on = "QNX 8.0 on QEMU (test stand-in)";
    app.sandbox.CG_LATENCY = q;
    qnxScript.onload();
    ok(app.sandbox.CG_LATENCY === linux, "QNX file does not replace the Linux results");
    ok(app.sandbox.CG_LATENCY_QNX === q, "QNX results picked up");
    ok($("l-sources").innerHTML.includes("QNX 8.0 on QEMU") || $("l-body").innerHTML.includes("QNX 8.0 on QEMU"),
       "latency panel shows the QNX results");
  }

  // live mode against a fake server that serves a recorded frame
  const frames = C.expandReplay(allReplays.hornbill);
  const live = JSON.parse(JSON.stringify(frames[120]));
  const acks = [];
  const timers = [];
  const fetch = (url, o) => {
    if (url.startsWith("api/ack")) { acks.push(url); return Promise.resolve({ ok: true, json: () => ({ ok: true }) }); }
    return Promise.resolve({ ok: true, json: () => JSON.parse(JSON.stringify(live)) });
  };
  const app2 = runApp({ search: "", protocol: "http:", fetch, timers });
  await new Promise((r) => setTimeout(r, 20));
  const $2 = (id) => app2.dom.byId[id];
  ok($2("mode-badge").textContent === "LIVE", "live mode when the status server answers");
  ok($2("n-lifelines").innerHTML.includes(live.lifelines.find((l) => l.level !== "green").message), "live nurse view shows the live message");
  const red = live.lifelines.find((l) => l.level !== "green" && !l.acked);
  if (red) {
    // press Acknowledge the way the click handler does
    const target = { closest: () => ({ dataset: { source: red.source, code: red.code } }) };
    $2("n-lifelines").listeners.click[0]({ target });
    ok(acks.length === 1 && acks[0].includes("source=" + encodeURIComponent(red.source)), "acknowledge posts to the server");
  }
  try {
    const tb = app2.dom.document.querySelectorAll(".tabs button");
    [1, 2, 3, 4, 0].forEach((i) => { tb[i].listeners.click[0](); app2.rafs.length && app2.rafs.shift()(1000 * (i + 1)); });
  } catch (e) { threw = e; }
  ok(!threw, "live run of every view throws nothing" + (threw ? ": " + threw.stack : ""));
  ok(($2("d-list").innerHTML.match(/LIVE/g) || []).length >= 1, "district view marks the live clinic");
}

smoke().then(() => {
  console.log("Dashboard tests\n" + checks + " checks, " + fails + " failures");
  process.exit(fails ? 1 : 0);
}).catch((e) => { console.log("FAIL: " + e.stack); process.exit(1); });
