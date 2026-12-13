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
  ok(C.fmtUs(2978703.04) === "2.98 s" && C.fmtUs(94369585.66) === "94.4 s", "seconds for the emulated QNX worst cases (2.98 s, 94.4 s)");
  ok(C.isEmulated({ measured_on: "QNX 8.0 on QEMU (no KVM)" }) && !C.isEmulated({ measured_on: "Linux 6.18 (cloud virtual machine, x86_64, 4 CPUs)" }), "a QEMU run with no KVM counts as emulated, the Linux VM does not");

  const st = { clinic: { id: "c" }, lifelines: [{ level: "red", source: "s", code: "K", acked: false }] };
  const acked = C.lifelinesWithAcks(st, { "c/s/K": true });
  ok(acked[0].acked === true && st.lifelines[0].acked === false, "dashboard acknowledgement marks a copy");

  const prev = { loads: [{ id: "a", on: true }, { id: "b", on: false }] };
  const next = { loads: [{ id: "a", on: false }, { id: "b", on: true }] };
  const ch = C.loadChanges(prev, next);
  ok(ch.cut.join() === "a" && ch.back.join() === "b", "map sees a load cut and a load restored");
}

/* ---------- QNX results from Mo's laptop ---------- */
{
  const sb = { window: {} };
  sb.window = sb;
  loadScript(path.join(ROOT, "data", "latency-qnx.js"), sb);
  const q = sb.CG_LATENCY_QNX;
  const json = JSON.parse(fs.readFileSync(path.join(__dirname, "..", "results", "latency-qnx.json"), "utf8"));
  ok(q && JSON.stringify(q) === JSON.stringify(json), "latency-qnx.js and results/latency-qnx.json are the same QNX run");
  ok(/QNX 8\.0/.test(q.measured_on) && q.host.sysname === "QNX" && q.ipc === "QNX native message passing", "QNX latency run says it ran on QNX 8.0 with native message passing");
  const s = C.latencySummary(q);
  ok(s.realtime.rt_granted && s.realtime.policy === "SCHED_FIFO", "QNX granted SCHED_FIFO");
  ok(Math.round(s.ratio) === 32, "QNX worst case: real-time 32x better than normal (" + s.ratio.toFixed(1) + ")");
  ok(C.isEmulated(q), "QNX latency run is marked emulated");
  loadScript(path.join(ROOT, "data", "qnx-run.js"), sb);
  const r = sb.CG_QNX_RUN;
  const rj = JSON.parse(fs.readFileSync(path.join(__dirname, "..", "results", "qnx-run.json"), "utf8"));
  ok(r && JSON.stringify(r) === JSON.stringify(rj), "qnx-run.js and results/qnx-run.json say the same");
  ok(r.uname === "QNX 8.0.0 x86_64" && r.full_night === "ran OK" && r.alarm_service_kill.back_ms === 310.1 && r.alarm_service_kill.alarms_lost === 0 &&
     r.ledger.result === "INTACT" && r.ledger.entries === 127, "Mo's QNX findings are kept as she reported them");
  ok(/no KVM/.test(r.measured_on) && /Mo/.test(r.source), "QNX run says it was emulated and who reported it");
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

/* ---------- measured kill test + sealed cold chain record ---------- */
const SEAL = require("../dashboard/js/seal.js");
{
  const sb = { window: {} };
  loadScript(path.join(ROOT, "data", "restart.js"), sb);
  const R = sb.window.CG_RESTART;
  ok(R && R.schema === "clinic-guardian.restart.v1", "restart.js holds the kill test");
  const json = JSON.parse(fs.readFileSync(path.join(__dirname, "..", "results", "restart.json"), "utf8"));
  ok(JSON.stringify(json) === JSON.stringify(R), "restart.js and results/restart.json are the same run");
  ok(typeof R.measured_on === "string" && R.measured_on.length > 3, "kill test says where it was measured");
  ok(R.alarms_lost === 0 && R.alarms_delivered === R.alarms_sent && R.alarms_sent > 0, "kill test: every alarm delivered, none lost");
  ok(R.samples.length === R.rounds && R.samples.every((s) => s.restart_ms > 0 && s.new_pid !== s.killed_pid), "every kill has a measured restart and a new process");
  const ms = R.samples.map((s) => s.restart_ms);
  ok(Math.abs(Math.max(...ms) - R.restart_ms.max) < 1e-6 && Math.abs(Math.min(...ms) - R.restart_ms.min) < 1e-6, "restart min and max come from the samples");
}
const PROOF = (() => { const sb = { window: {} }; loadScript(path.join(ROOT, "data", "proof.js"), sb); return sb.window.CG_PROOF; })();
{
  const P = PROOF;
  ok(P && P.schema === "clinic-guardian.proof.v1" && P.simulated === true, "proof.js holds a simulated record");
  ok(SEAL.sha256("abc") === "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 of abc");
  const v = SEAL.verifyLedger(P.ledger, P.demo_key);
  ok(v.ok && v.entries === P.entries && v.head === P.head, "the sealed record checks out in JavaScript");
  const bad = P.ledger.slice();
  const i = bad.findIndex((l) => l.includes("|READING|"));
  bad[i] = bad[i].replace(/(\d)\.(\d)/, (m, a, b) => a + "." + ((+b + 1) % 10));
  const vb = SEAL.verifyLedger(bad, P.demo_key);
  ok(!vb.ok && vb.bad_line === i + 1, "changing one reading breaks the seal at that line");
  ok(!SEAL.verifyLedger(P.ledger, "wrong-key").ok, "the wrong key fails the check");
  ok(!SEAL.verifyLedger(P.ledger.slice(0, -1), P.demo_key).ok || SEAL.verifyLedger(P.ledger.slice(0, -1), P.demo_key).head !== P.head,
     "a record with its last line cut no longer matches the printed seal");
  const rec = SEAL.readRecord(P);
  ok(rec.hours === P.days * 24 && rec.readings.length === P.readings, "one reading per hour for the whole month");
  ok(rec.hoursInRange <= rec.hours && rec.hoursInRange > 0, "hours in range counted from the readings");
  ok(rec.excursions.length >= 1 && rec.excursions.every((e) => e.cleared > e.left), "the record shows a caught and corrected excursion");
  ok(SEAL.recordDate(P, 0, true) === SEAL.niceDate(P.start_date) && P.start_date < P.sealed_date, "record dates follow the record's own calendar");
  ok(P.contents.every((c) => c.lot && c.expires), "fridge contents have lots and expiry dates");
}

/* ---------- 3. app.js smoke run on a stand-in DOM ---------- */
function fakeDom() {
  const byId = {};
  function el(tag, id) {
    const e = {
      tagName: tag, children: [], attrs: {}, style: {}, dataset: {}, hidden: false,
      _text: "", _html: "", listeners: {}, value: "", max: 0, clientWidth: 0,
      classList: {
        set: new Set(),
        add(c) { this.set.add(c); }, remove(c) { this.set.delete(c); },
        toggle(c, on) { if (on === undefined ? !this.set.has(c) : on) this.set.add(c); else this.set.delete(c); },
        contains(c) { return this.set.has(c); }
      },
      set textContent(v) { this._text = String(v); },
      get textContent() { return this._text; },
      set innerHTML(v) { this._html = String(v); },
      get innerHTML() { return this._html; },
      set className(v) { this._cls = v; }, get className() { return this._cls || ""; },
      setAttribute(k, v) { this.attrs[k] = String(v); if (k === "id") this.id = v; if (k === "class") this._cls = String(v); },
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
  const btns = (attr, key) => [...html.matchAll(new RegExp(attr + '="([^"]+)"', "g"))].map((m) => { const b = el("button"); b.dataset[key] = m[1]; return b; });
  const tabs = btns("data-view", "view"), runs = btns("data-run", "run"), proofs = btns("data-proof", "proof");
  const document = {
    body: el("body"),
    activeElement: null,
    getElementById: (id) => byId[id] || null,
    querySelectorAll: (sel) => (sel === ".tabs button" ? tabs : sel === ".dist-controls .seg button" ? runs : sel === ".proof-seg button" ? proofs : []),
    createElement: (t) => el(t),
    createElementNS: (ns, t) => el(t),
    addEventListener() {}
  };
  return { document, byId, html };
}

function runApp(opts) {
  const dom = fakeDom();
  const rafs = [];
  let now = 0;
  const sandbox = {
    console, Date, Math, JSON, String, Number, Object, Array, Set, isNaN, parseFloat, parseInt, encodeURIComponent,
    setTimeout: (fn) => { if (opts.timers) opts.timers.push(fn); return 0; }, clearTimeout() {},
    URLSearchParams, URL,
    btoa: (x) => Buffer.from(x, "binary").toString("base64"), atob: (x) => Buffer.from(x, "base64").toString("binary"),
    location: { search: opts.search || "", protocol: opts.protocol || "https:", href: "https://clinic-guardian.vercel.app/index.html" + (opts.search || "") },
    document: dom.document,
    performance: { now: () => now },
    matchMedia: () => ({ matches: !!opts.wide, addEventListener() {} }),
    scrollTo() {},
    requestAnimationFrame: (fn) => rafs.push(fn),
    fetch: opts.fetch || (() => Promise.reject(new Error("no server"))),
    AbortController: undefined,
    sessionStorage: opts.storage || { getItem: () => "1", setItem() {} },
    Promise
  };
  sandbox.window = sandbox;
  ["vendor/qrcode-generator/qrcode.js", "js/core.js", "js/seal.js", "js/iso.js", "js/scene.js", "data/latency.js", "data/qnx-run.js", "data/restart.js", "data/audit.js", "data/district.js", "data/proof.js", "js/intro.js", "js/predict.js", "js/ops.js", "js/bridge.js", "data/medicine-list.js", "js/gs1.js", "js/zee.js"]
    .forEach((f) => loadScript(path.join(ROOT, f), sandbox));
  replayFiles.forEach((f) => loadScript(path.join(replayDir, f), sandbox));
  loadScript(path.join(ROOT, "js", "app.js"), sandbox);
  return { dom, rafs, sandbox, setNow: (t) => { now = t; } };
}

// what the screens say must agree with itself
function C_esc(t) { return String(t).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;"); }
function checkConsistent($, where) {
  const head = $("h-head").textContent, eye = $("h-eye").innerHTML;
  const anyBad = /eye-arc (amber|red)/.test(eye);
  if (head === "All lifelines safe" && anyBad) return where + ": headline says safe while an arc is amber or red";
  if (head !== "All lifelines safe" && !anyBad) return where + ": headline says a problem while every arc is green";
  const tiles = [...$("h-tiles").innerHTML.matchAll(/class="tile (\w+)"/g)].map((m) => m[1]);
  const arcs = {};
  for (const m of eye.matchAll(/eye-arc (\w+)[^"]*"[^>]*>(?:<use[^>]*class="eye-ic \w+"\/>)?<text[^>]*>([^<]+)</g)) arcs[m[2]] = m[1];
  const want = [arcs.Power, arcs.Oxygen, arcs["Cold chain"], arcs.Medicine];
  // tiles: battery(power), oxygen, vaccine fridge(cold chain), medicines
  if (tiles.length === 4 && want.every(Boolean) && tiles.join() !== want.join()) return where + ": tiles " + tiles + " disagree with the eye " + want;
  return null;
}
function checkBadges(html, where) {
  for (const m of html.matchAll(/<span class="badge-d (\w+)">(\d+)d<\/span>.*?<span>(\d+) days?(?: to the earliest expiry|: the earliest batch expires today)/g)) {
    const lvl = m[1], d = +m[2], d2 = +m[3];
    const want = d <= 30 ? "red" : d <= 90 ? "amber" : "green";
    if (d !== d2) return where + ": badge says " + d + " days, text says " + d2;
    if (lvl !== want) return where + ": " + d + " days shown as " + lvl;
  }
  return null;
}

async function smoke() {
  // index.html loads what it needs
  const html = fs.readFileSync(path.join(ROOT, "index.html"), "utf8");
  ok(/SIMULATED/.test(html), "page says SIMULATED");
  replayFiles.forEach((f) => ok(html.includes('src="replay/' + f + '"'), "page loads replay/" + f));
  ok(html.includes('name="viewport"'), "page is set up for phones");
  const noCdn = (h) => !/<script[^>]+src="https?:/.test(h) && !/<link[^>]+href="https?:/.test(h);
  ok(noCdn(html), "no outside frameworks or CDNs");
  ok(/Clinic Guardian/.test(html) && /a Zeesoo system/.test(html) && /<title>Clinic Guardian - a Zeesoo system/.test(html), "page carries the Zeesoo brand");
  ok(/Powered by <b>Zeesoo<\/b> - (<span>)?Land\. People\. Health\./.test(html), "footer: Powered by Zeesoo - Land. People. Health.");
  ok(/not a certified medical device/.test(html), "footer says not a certified medical device");
  ok(html.includes("#10b981") && html.includes("#f59e0b"), "logo has an emerald eye and an amber eye");
  ok(html.includes('src="vendor/maplibre-gl/maplibre-gl.js"') && fs.existsSync(path.join(ROOT, "vendor", "maplibre-gl", "maplibre-gl.js")),
     "MapLibre is loaded from the repo");
  ok(html.includes('src="vendor/qrcode-generator/qrcode.js"') && fs.existsSync(path.join(ROOT, "vendor", "qrcode-generator", "qrcode.js")),
     "QR code library is loaded from the repo");
  ok(!/mapbox/i.test(html) && !/mapbox\.com|api\.mapbox/i.test(fs.readFileSync(path.join(ROOT, "js", "satmap.js"), "utf8")), "no Mapbox");
  ok(html.includes('src="js/satmap.js"') && html.includes('src="js/iso.js"') && fs.existsSync(path.join(ROOT, "favicon.svg")), "map, 3D clinic and icon scripts present");
  ["home", "power", "district", "medicine", "proof"].forEach((v) => ok(html.includes('data-view="' + v + '"'), "tab for " + v));
  ok(fs.readdirSync(path.join(ROOT, "..", "design")).filter((f) => /^0[1-7]-.*\.png$/.test(f)).length === 7, "the seven design pictures are in design/");
  {
    const sb = { window: {} };
    sb.window.window = sb.window;
    vm.runInNewContext(fs.readFileSync(path.join(ROOT, "js", "satmap.js"), "utf8"), sb.window);
    const M = sb.window.CGSatMap;
    ok(M && M.make({}) === null && M.makeStill(null) === null, "with no MapLibre and no page the satellite map steps aside for the plain drawing");
    ok(/EOX/.test(M.imagery.attribution) && /Copernicus Sentinel/.test(M.imagery.attribution), "imagery credit names EOX and Copernicus Sentinel");
    // district map on a phone: the five clinics fit, and no label covers another label or a dot
    const dsb = { window: {} }; dsb.window.window = dsb.window;
    vm.runInNewContext(fs.readFileSync(path.join(ROOT, "data", "district.js"), "utf8"), dsb.window);
    const DC = dsb.window.CG_DISTRICT.clinics;
    const bb = M.boundsOf(DC);
    ok(DC.length === 5 && DC.every((c) => c.lon >= bb[0][0] && c.lon <= bb[1][0] && c.lat >= bb[0][1] && c.lat <= bb[1][1]), "map bounds hold all five clinics");
    const W = 340, Hh = 340, pad = 64;
    const mx = (lon) => (lon + 180) / 360, my = (lat) => { const r = lat * Math.PI / 180; return (1 - Math.log(Math.tan(r) + 1 / Math.cos(r)) / Math.PI) / 2; };
    const sx = (W - 2 * pad) / (mx(bb[1][0]) - mx(bb[0][0])), sy = (Hh - 2 * pad) / (my(bb[0][1]) - my(bb[1][1])), sc = Math.min(sx, sy);
    const cx = (mx(bb[0][0]) + mx(bb[1][0])) / 2, cy = (my(bb[0][1]) + my(bb[1][1])) / 2;
    const items = DC.map((c) => ({ x: W / 2 + (mx(c.lon) - cx) * sc, y: Hh / 2 + (my(c.lat) - cy) * sc, w: 112, h: 32 }));
    ok(items.every((it) => it.x >= 0 && it.x <= W && it.y >= 0 && it.y <= Hh), "all five clinics are in view on a 340 px phone map");
    const placed = M.place(items, [], W, Hh, { top: 0, bottom: 18 });
    const hit = (a, b) => a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
    let clash = 0;
    placed.forEach((p, i) => {
      placed.forEach((q, j) => { if (j > i && hit(p.r, q.r)) clash++; });
      items.forEach((it, j) => { if (hit(p.r, { x: it.x - 8, y: it.y - 8, w: 16, h: 16 })) clash++; });
    });
    ok(clash === 0, "no clinic label covers another label or a clinic dot on a phone (" + clash + " clashes)");
    const g = M.groupMoves([{ from: [1, 2], to: [3, 4], qty: 32, what: "tablets Amoxicillin" }, { from: [1, 2], to: [3, 4], qty: 3, what: "sachets ORS + zinc" }, { from: [3, 4], to: [1, 2], qty: 5, what: "doses Oxytocin" }]);
    ok(g.length === 2 && g[0].lines.length === 2 && g[1].lines.length === 1, "two transfers on the same road share one arc and one label");
    const arc = Array.from({ length: 19 }, (_, i) => [i * 10, 100]);
    const sp = M.spotOnArc(arc, 40, 20, [{ x: 80, y: 90, w: 30, h: 20 }]);
    ok(sp.i !== 9 && !hit(sp.r, { x: 80, y: 90, w: 30, h: 20 }), "a transfer label slides along its arc off a clinic dot");
    ok(placed.every((p) => p.r.x >= 0 && p.r.x + p.r.w <= W && p.r.y >= 0 && p.r.y + p.r.h <= Hh - 18), "every clinic label stays inside the phone map");
  }

  // replay mode: walk the whole night on every view
  const app = runApp({ search: "?mode=replay&clinic=hornbill&speed=30" });
  await new Promise((r) => setImmediate(r));
  const $ = (id) => app.dom.byId[id];
  ok($("mode-badge").textContent === "REPLAY", "replay mode with no backend");
  const tabsBtns = app.dom.document.querySelectorAll(".tabs button");
  const tab = (v) => tabsBtns.find((b) => b.dataset.view === v);
  let t = 1;
  let sawRed = false, sawCut = false, sawSafe = false, sawAct = false, threw = null, incons = null, badgeErr = null;
  try {
    for (let v = 0; v < tabsBtns.length; v++) {
      tabsBtns[v].listeners.click[0]();
      $("p-time").value = "0";
      $("p-time").listeners.input[0]();
      for (let step = 0; step < 120 && app.rafs.length; step++) {
        t += 600;   // ticks are capped at 0.25 s -> 7.5 sim minutes at 30 min/s
        app.setNow(t);
        app.rafs.shift()(t);
        const view = tabsBtns[v].dataset.view;
        if (view === "home") {
          if ($("n-lifelines").innerHTML.includes("life red")) sawRed = true;
          if ($("h-head").textContent === "All lifelines safe") sawSafe = true;
          if ($("h-head").textContent.startsWith("Act now")) sawAct = true;
          incons = incons || checkConsistent($, "minute " + Math.round(app.sandbox.CGApp.state.t));
        }
        if (view === "power" && ($("m-caption").innerHTML || "").includes("Cut by triage")) sawCut = true;
        if (view === "medicine") badgeErr = badgeErr || checkBadges($("s-items").innerHTML, "minute " + Math.round(app.sandbox.CGApp.state.t));
      }
      if ($("p-play").listeners.click) $("p-play").listeners.click[0]();
    }
  } catch (e) { threw = e; }
  ok(!threw, "replay run of every view throws nothing" + (threw ? ": " + threw.stack : ""));
  ok($("n-name").textContent === "Hornbill Health Post", "home view names the clinic");
  ok(sawRed && sawAct, "home showed a red lifeline and an Act now headline during the night");
  ok(sawSafe, "home showed All lifelines safe when everything was green");
  ok(!incons, "headline, eye and tiles always agree" + (incons ? ": " + incons : ""));
  ok(!badgeErr, "medicine badges always match their days left" + (badgeErr ? ": " + badgeErr : ""));
  ok(sawCut, "power view announced a triage cut");

  // every frame of every replay: the headline is only "safe" when all four lifelines are green
  {
    const CS = app.sandbox.CGApp.clinicState;
    let bad = null;
    Object.keys(allReplays).forEach((id) => C.expandReplay(allReplays[id]).forEach((f) => {
      const cs = CS(f);
      const allGreen = f.lifelines.every((l) => l.level === "green");
      if ((cs.head === "All lifelines safe") !== allGreen) bad = bad || id + " minute " + f.sim_minute;
    }));
    ok(!bad, "every recorded frame: headline safe exactly when all lifelines are green" + (bad ? " (" + bad + ")" : ""));
    const ME = app.sandbox.CGApp.medExpiry;
    let mbad = null;
    Object.keys(allReplays).forEach((id) => C.expandReplay(allReplays[id]).forEach((f) => (f.medicine || []).forEach((m) => {
      const e = ME(m);
      if (e.days !== undefined && (e.badge !== e.days + "d" || e.level !== app.sandbox.CGApp.expiryLevel(e.days) || !e.text.startsWith(e.days + " day"))) mbad = mbad || id + " " + m.name;
      if (m.expired_units && e.badge !== "Expired") mbad = mbad || id + " " + m.name + " expired";
    })));
    ok(!mbad, "every recorded medicine: badge, colour and sentence come from the same days left" + (mbad ? " (" + mbad + ")" : ""));
  }

  // one severity everywhere: a too-warm vaccine fridge is red from its first minute,
  // and Home, Power and Medicine say it in the same words
  {
    let seen = 0, bad = null, risk = null;
    Object.keys(allReplays).forEach((id) => C.expandReplay(allReplays[id]).forEach((f) => {
      const fa = C.fridgeAlert(f, "vaccine_fridge");
      if (!fa || !fa.warm) return;
      seen++;
      const cc = f.lifelines.find((l) => l.key === "cold_chain");
      if (fa.level !== "red" || cc.level !== "red") bad = bad || id + " " + f.clock + " not red";
      const ml = f.lifelines.find((l) => l.key === "medicine");
      if (ml.level !== "red" || ml.message !== "Medicines at risk - vaccine fridge too warm") bad = bad || id + " " + f.clock + " medicine lifeline says " + ml.level + " " + ml.message;
      if (!f.alarms.some((a) => a.source === "vaccine_fridge" && a.message === fa.message)) bad = bad || id + " " + f.clock + " wording";
      (f.medicine || []).forEach((m) => {
        const r = C.medAtRisk(f, m);
        if (m.store === "vaccine_fridge" && (!r || r.text !== "AT RISK - fridge too warm since " + fa.since || r.level !== "red")) risk = risk || id + " " + m.name;
        if (m.store === "shelf" && r) risk = risk || id + " shelf " + m.name;
      });
    }));
    ok(seen > 10, "replays include a too-warm vaccine fridge (" + seen + " frames)");
    ok(!bad, "too-warm vaccine fridge: red on the ring with the guardian's own words, and the medicine lifeline red too" + (bad ? " (" + bad + ")" : ""));
    ok(!risk, "fridge medicines show AT RISK - fridge too warm since HH:MM, shelf medicines don't" + (risk ? " (" + risk + ")" : ""));
    const kf = C.expandReplay(allReplays.kingfisher).find((f) => { const a = C.fridgeAlert(f, "vaccine_fridge"); return a && a.warm; });
    ok(C.fridgeAlert(kf, "vaccine_fridge").since === "11:37", "the AT RISK time is when the fridge left its range (11:37 in the cooling-fault day)");
    const SC = app.sandbox.CGScene, sc = SC.make(app.dom.document.createElement("div"));
    sc.update(kf, {});
    ok(/too warm$/.test(sc.labels.vaccine_fridge.val.textContent) && sc.labels.vaccine_fridge.el.classList.contains("bad"), "power scene: the vaccine fridge label says too warm, in red");
  }

  // power view: the 3D clinic was drawn and lit
  tab("power").listeners.click[0]();
  ok(app.dom.byId["p-scene"].children.length >= 3, "power view draws the clinic scene on the render");
  ok(fs.existsSync(path.join(ROOT, "img", "clinic-night.jpg")), "the clinic render is served with the site");
  ok(html.includes('src="js/scene.js"'), "scene script present");
  {
    const SC = app.sandbox.CGScene, sc = SC.make(app.dom.document.createElement("div"));
    const night = C.expandReplay(allReplays.hornbill);
    const late = night.find((f) => f.power.source === "battery" && f.loads.some((l) => l.id === "cooling" && !l.on));
    ok(late && late.clock === "22:41", "full night: the grid goes at 22:41");
    sc.update(late, {});
    const dark = (r) => sc.rooms[r].classList.contains("dark");
    const on = (id) => late.loads.find((l) => l.id === id).on;
    ok(dark("waiting") && dark("ward") && dark("oxygen_room") && dark("cold_room"), "scene: rooms go dark once triage has cut everything in them");
    ok(dark("incubator_room") === !on("delivery_lights") && dark("office") === !(on("office") || on("sterilizer")), "scene: a room stays lit while a cuttable load in it is on");
    ok(sc.mach.incubator.shield.classList.contains("show") && sc.mach.oxygen.glow.classList.contains("show") && !sc.mach.cooling.shield.classList.contains("show"), "scene: shields and glow only on protected machines");
    ok(sc.lines.incubator.classList.contains("live") && !sc.lines.solar.classList.contains("live"), "scene: battery lines flow, solar line idle at night (0 W)");
    const inc = late.devices.find((d) => d.id === "incubator");
    ok(sc.labels.incubator.val.textContent === inc.temp_c.toFixed(1) + " °C · protected" && sc.labels.sterilizer.val.textContent === "CUT", "scene: labels read the simulation");
    sc.update(night[0], {});
    ok(SC.ROOMS.every((r) => !sc.rooms[r.id].classList.contains("dark")), "scene: every room lit on mains power");
  }
  ok(/hours protected|charged, standing by/.test($("p-battery").innerHTML), "power view shows the battery promise");
  ok(($("p-prio").innerHTML.match(/<li/g) || []).length === 8, "power view lists the eight machines by priority");
  {
    // walk the night: an X only beside a load that triage has really cut
    const night = C.expandReplay(allReplays.hornbill);
    let xbad = null, xseen = false;
    [5, 300].forEach((t) => {
      $("p-time").value = String(t);
      $("p-time").listeners.input[0]();
      const f = night.filter((g) => g.sim_minute <= t).pop();
      $("p-prio").innerHTML.split("<li").slice(1).forEach((li) => {
        const lab = (/<b>([^<]+)<\/b>/.exec(li) || [])[1];
        const l = f.loads.find((x) => x.label === lab);
        const isX = /class="pn">×</.test(li);
        if (isX) xseen = true;
        if (l && isX !== (!l.on && !l.coasting)) xbad = xbad || t + " " + lab;
      });
    });
    ok(!xbad && xseen, "power list: × only for cut loads, a neutral dot for the rest" + (xbad ? " (" + xbad + ")" : ""));
  }

  // medicines view after the full night
  tab("medicine").listeners.click[0]();
  $("p-time").value = "720";
  $("p-time").listeners.input[0]();
  ok($("s-items").innerHTML.includes("Amoxicillin") && $("s-items").innerHTML.includes("earliest expiry"), "store lists medicines with their earliest expiry");
  ok($("s-items").innerHTML.includes("Batch not recognised - do not dispense") && /med alarm"/.test($("s-items").innerHTML), "the trader's pack raises a red alarm card");
  {
    const oxy = $("s-items").innerHTML.split('<article').find((a) => a.includes("Oxytocin"));
    ok(/of 30</.test(oxy) && /width:13%/.test(oxy), "Oxytocin bar: 4 doses against a full level of 30, not full at 6");
  }
  ok($("s-items").innerHTML.includes("9731970"), "the alarm card shows the failed pack's code from the simulation");
  ok($("s-scans").innerHTML.includes("not on any delivery note") && $("s-scans").innerHTML.includes("genuine"), "scan list shows failed and genuine packs");
  ok($("s-scan-sum").textContent.includes("5 packs scanned"), "scan counts shown");
  ok($("s-items").innerHTML.includes("Low - reorder at 5"), "Oxytocin shows as low, from the simulation's reorder level");
  ok($("s-name").innerHTML.includes("(simulated)"), "medicine store marks the clinic simulated");

  // district
  tab("district").listeners.click[0]();
  ok(($("d-list").innerHTML.match(/clinic-card/g) || []).length === 5, "district view shows five clinics");
  ok(($("d-list").innerHTML.match(/\(simulated\)/g) || []).length === 5, "every district clinic is marked (simulated)");
  ok($("d-overview").innerHTML.includes("d3-cmp") && $("d-overview").innerHTML.includes("alone"), "network vs alone comparison shown");
  ok(($("d3-map").innerHTML.match(/class="node /g) || []).length === 5, "plain map shows five clinics when there is no satellite map");
  ok($("d3-table").innerHTML.includes("Oxytocin"), "days-of-stock table shown");
  ok($("d-strip").innerHTML.includes("Chiweshe, Mazowe District"), "district strip names the real area");
  ok(($("d-tonight").innerHTML.match(/night-card/g) || []).length === 5, "tonight's state of the five recorded clinics");
  const D = app.sandbox.CG_DISTRICT;
  ok(/Chiweshe, Mazowe District/.test(D.area) && /fictional/.test(D.note), "district is a fictional network in Chiweshe, Mazowe District");
  // Nzvimbo, the growth point in the middle of Chiweshe communal land, is at about 17.08 S, 31.05 E
  ok(D.clinics.every((c) => c.lat < -16.95 && c.lat > -17.22 && c.lon > 30.95 && c.lon < 31.2), "every clinic site sits in the Chiweshe area");
  ok(D.clinics.every((c) => Math.hypot((c.lat + 17.0804) * 110.6, (c.lon - 31.0475) * 106.4) < 15), "every clinic site is within 15 km of Nzvimbo");
  ok($("d-list").innerHTML.includes("° S, ") && $("d-list").innerHTML.includes("° E"), "district cards show each site's coordinates");
  {
    const real = /Domboshava|Ruwa|Mabvuku|Seke|Howard|Concession|Glendale|Mvurwi|Parirenyatwa|Harare Central|Hospital/i;
    const names = D.clinics.map((c) => c.name).concat(Object.keys(allReplays).map((id) => allReplays[id].meta.clinic_name || ""));
    ok(names.every((n) => !real.test(n)), "no clinic is named after a real place or hospital");
    ok(!/Domboshava|Ruwa|Mabvuku|Seke/.test(html), "the place names from the district picture are not used");
  }
  {
    let worst = 0;
    const Rr = 6371, rad = Math.PI / 180;
    D.clinics.forEach((a, i) => D.clinics.forEach((b, j) => {
      if (i >= j) return;
      const h = Math.sin((b.lat - a.lat) * rad / 2) ** 2 + Math.cos(a.lat * rad) * Math.cos(b.lat * rad) * Math.sin((b.lon - a.lon) * rad / 2) ** 2;
      const km = 2 * Rr * Math.asin(Math.sqrt(h)) * 1.3;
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
  let sawMove = false, sawOutbreak = false, sawRise = false;
  for (let d = 0; d < D.days; d++) {
    $("d3-day").value = String(d);
    $("d3-day").listeners.input[0]();
    if ($("d3-moves").innerHTML.includes("move-card\"")) sawMove = true;
    if ($("d3-alerts").innerHTML.includes("Early warning")) sawOutbreak = true;
    if ($("d-rise").innerHTML.includes("Unusual rise")) sawRise = true;
  }
  ok(sawMove, "the month shows transfers");
  ok(sawOutbreak && sawRise, "the month shows the outbreak warning and the unusual rise");
  const segs = app.dom.document.querySelectorAll(".dist-controls .seg button");
  segs.find((b) => b.dataset.run === "without_network").listeners.click[0]();
  ok($("d3-moves").innerHTML.includes("Alone"), "alone run has no transfers");
  segs.find((b) => b.dataset.run === "with_network").listeners.click[0]();
  $("d3-play").listeners.click[0]();
  ok($("d3-play").textContent === "❚❚", "month player plays");

  // proof: the cold chain record
  tab("proof").listeners.click[0]();
  ok($("c-verified").innerHTML.includes("chain verified"), "proof page re-checks the seal and says verified");
  ok($("c-inrange").innerHTML.includes("of 720 hours"), "in-range hours counted from the record");
  ok($("c-qr").innerHTML.includes("<svg") && $("c-qr").innerHTML.includes("verify.html?r=" + PROOF.record_id), "QR code drawn, link opens the check page for this record");
  ok(!/sign(ed|ature) by (a |the )?(nurse|pharmacist|officer)/i.test($("c-seal").innerHTML) && $("c-seal").innerHTML.includes("not signed by a person"), "no signatures: sealed by the guardian, not a person");
  {
    const SL = SEAL, ex = SL.readRecord(PROOF).excursions[0];
    ok($("c-chart").innerHTML.includes(SL.recordDate(PROOF, ex.left)) && $("c-chart").innerHTML.includes("02:24"), "chart callout uses the record's real date and time");
    ok($("c-period").innerHTML.includes(SL.recordDate(PROOF, 0, true)), "record period from the record's own calendar");
    ok(PROOF.end_date < PROOF.sealed_date && PROOF.sealed_date === PROOF.made_utc.slice(0, 10) && PROOF.days === 30, "the 30-day record ends before the day it was sealed");
    ok(SL.recordDate(PROOF, PROOF.days * 1440 - 1, true) === SL.niceDate(PROOF.end_date), "the last reading falls on the record's end date");
    ok(/secret key/.test($("c-seal").innerHTML) && /published/.test($("c-seal").innerHTML), "seal wording: HMAC needs a secret key, the demo key is published");
  }
  ok($("c-clinic").innerHTML.includes("(simulated)"), "proof clinic marked simulated");
  {
    // the QR really encodes that link: rebuild it with the same library and compare the modules
    const qr = app.sandbox.qrcode(0, "M");
    const url = new URL("verify.html?r=" + PROOF.record_id, "https://clinic-guardian.vercel.app/index.html").href;
    qr.addData(url); qr.make();
    ok(qr.getModuleCount() >= 21 && $("c-qr").innerHTML.includes(url), "QR holds the full verify link");
  }

  // proof: never crashes
  const pseg = app.dom.document.querySelectorAll(".proof-seg button");
  pseg.find((b) => b.dataset.proof === "crash").listeners.click[0]();
  const R = app.sandbox.CG_RESTART;
  ok($("r-kill").innerHTML.includes("KILLED") && $("r-kill").innerHTML.includes("RESTARTED"), "kill and restart shown");
  ok($("r-kill").innerHTML.includes('<span class="zero">0</span> alarms lost'), "zero alarms lost, from the kill test");
  ok($("r-kill").innerHTML.includes("Measured on " + R.measured_on), "kill test says where it was measured");
  ok($("r-kill").innerHTML.includes(R.restart_ms.avg.toFixed(2) + " ms") && $("r-kill").innerHTML.includes(R.restart_ms.max.toFixed(2) + " ms"), "restart times are the measured ones");
  ok($("l-body").innerHTML.includes("Measured on") && $("l-body").innerHTML.includes("worst case"), "speed race says where it was measured and shows the worst case");
  {
    const s = C.latencySummary(app.sandbox.CG_LATENCY);
    ok($("l-body").innerHTML.includes(C.fmtUs(s.realtime.latency.max_us)) && $("l-body").innerHTML.includes(C.fmtUs(s.normal.latency.max_us)), "race uses the measured worst cases");
  }
  app.setNow(t + 5000);
  app.rafs.length && app.rafs.shift()(t + 5000);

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
    ok($("l-sources").innerHTML.includes("QNX 8.0 on QEMU") || $("l-body").innerHTML.includes("QNX 8.0 on QEMU"), "speed race shows the QNX results");
  }
  {
    const qa = runApp({ search: "?mode=replay&view=proof&proof=crash" });
    await new Promise((r) => setImmediate(r));
    const $q = (id) => qa.dom.byId[id];
    const sc = qa.dom.document.body.children.find((c) => c.src === "data/latency-qnx.js");
    loadScript(path.join(ROOT, "data", "latency-qnx.js"), qa.sandbox);
    sc.onload();
    const src = $q("l-sources").innerHTML, body = $q("l-body").innerHTML;
    const lin = C.latencySummary(qa.sandbox.CG_LATENCY), qs = C.latencySummary(qa.sandbox.CG_LATENCY_QNX);
    ok(src.includes("QNX 8.0") && src.includes("Linux") && src.includes(">32x<") && src.includes(">" + Math.round(lin.ratio) + "x<"), "QNX sits beside Linux, each with its worst-case gap");
    ok((src.match(/Emulated, no hardware acceleration/g) || []).length === 1, "only the QNX tile says emulated, no hardware acceleration");
    ok(src.indexOf("QNX 8.0") < src.indexOf("Linux"), "QNX shows first");
    ok(body.includes("Emulated, no hardware acceleration.") && body.includes("not clinic-grade figures") && body.includes("(emulated)") && body.includes("emulator time, not clinic-grade"),
       "the QNX race says its times are emulator times, not clinic-grade");
    ok(body.includes(C.fmtUs(qs.realtime.latency.max_us)) && body.includes(C.fmtUs(qs.normal.latency.max_us)) && body.includes("2.98 s") && body.includes("94.4 s"), "QNX race uses the measured worst cases");
    ok(/>(1|10|100) s</.test(body), "the race chart's scale reaches seconds for QNX");
    // switch to Linux: no emulated note, and it says QNX sits beside it
    $q("view-proof").listeners.click[0]({ target: { closest: (sel) => (sel === "button[data-lat]" ? { dataset: { lat: "a" } } : null) } });
    const lb = $q("l-body").innerHTML;
    ok(!lb.includes("Emulated, no hardware acceleration.") && lb.includes(C.fmtUs(lin.realtime.latency.max_us)) && lb.includes("QNX numbers from the same test sit beside them"), "Linux race has no emulated note and points to QNX");
    const qr = $q("q-run");
    ok(qr && qr.hidden === false, "Seen on QNX 8.0 card shows");
    const qh = qr.innerHTML;
    ["Seen on QNX 8.0", "QNX 8.0.0 x86_64", "Ran OK", "Alarm service killed (SIGKILL)", "Back in 310.1 ms, 0 alarms lost", "Intact, 127 entries", "Real-time 32x faster in the worst case",
     "Emulated, no hardware acceleration", "not clinic-grade figures"].forEach((t) => ok(qh.includes(t), "QNX card: " + t));
    for (const lg of ["sn", "nd"]) {
      const lines = new Set(JSON.parse(fs.readFileSync(path.join(ROOT, "i18n", lg + ".json"), "utf8")).strings.filter((x) => x[lg]).map((x) => x.en));
      const need = ["Emulated, no hardware acceleration", "Emulated, no hardware acceleration.", "faster in the worst case at real-time priority", "(emulated)", "emulator time, not clinic-grade",
        "Seen on QNX 8.0", "The same code, run on QNX", "Ran OK", "Back in {n} ms, {m} alarms lost", "Intact, {n} entries", "Real-time {n}x faster in the worst case"];
      ok(need.every((t) => lines.has(t)), "QNX labels have a " + lg + " line");
    }
    ok($q("r-kill").innerHTML.includes("see Seen on QNX 8.0 below") && !$q("r-kill").innerHTML.includes("QNX numbers come later"), "kill test points to what was seen on QNX");
  }
  const rq = app.dom.document.body.children.find((c) => c.src === "data/restart-qnx.js");
  ok(!!rq, "dashboard looks for data/restart-qnx.js");
  if (rq) {
    const q = JSON.parse(JSON.stringify(app.sandbox.CG_RESTART));
    q.measured_on = "QNX 8.0 on QEMU (test stand-in)";
    const lin = app.sandbox.CG_RESTART;
    app.sandbox.CG_RESTART = q;
    rq.onload();
    ok(app.sandbox.CG_RESTART === lin && $("r-kill").innerHTML.includes("QNX 8.0 on QEMU"), "kill test shows the QNX results when they exist");
  }

  // Night Audit (layer 4): the results, their seals, the home card and the proof tab
  {
    const A = app.sandbox.CG_AUDIT;
    ok(A && A.schema === "clinic-guardian.audit.v1", "audit.js holds the Night Audit results");
    const json = JSON.parse(fs.readFileSync(path.join(__dirname, "..", "results", "audit.json"), "utf8"));
    ok(JSON.stringify(json) === JSON.stringify(JSON.parse(JSON.stringify(A, (k, v) => (k === "__check" ? undefined : v)))), "audit.js and results/audit.json are the same run");
    ok(typeof A.measured_on === "string" && A.measured_on.length > 3, "audit says where it was measured");
    ok(A.tests.length === A.total && A.passed + A.failed + A.skipped === A.total && A.total >= 12, "audit counts add up (" + A.total + " tests)");
    ok(A.tests.filter((t) => t.status === "pass").length === A.passed, "passed count matches the tests");
    const svc = A.tests.filter((t) => t.group === "service");
    ok(svc.length === 5, "five ways of attacking the alarm service");
    ok(svc.reduce((a, t) => a + t.measured.alarms_lost, 0) === A.alarms_lost, "alarms lost = sum over the service tests");
    ok(svc.reduce((a, t) => a + t.measured.alarms_sent, 0) === A.alarms_sent, "alarms sent = sum over the service tests");
    ["sensor-stuck", "sensor-unplugged", "power-surge", "ledger-edit", "ledger-delete", "ledger-cut", "latency-flood"]
      .forEach((id) => ok(A.tests.some((t) => t.id === id && t.result.length > 10), "audit has a result for " + id));
    const chk = app.sandbox.CGSeal.verifyLedger(A.sealed.lines, A.sealed.demo_key);
    ok(chk.ok && chk.head === A.sealed.head && chk.entries === A.total + 2, "audit results are sealed: start, one line per test, done");
    A.tests.forEach((t, i) => ok(A.sealed.lines[i + 1].includes(t.id + ": " + t.result.slice(0, 40)), "sealed line says the same as test " + t.id));
    const bad = A.sealed.lines.slice();
    bad[3] = bad[3].replace("PASS", "PASZ").replace("FAIL", "FAIZ");
    ok(!app.sandbox.CGSeal.verifyLedger(bad, A.sealed.demo_key).ok, "a changed audit line fails its seal");
    // home card
    const head = A.passed + " of " + A.total + " self-tests passed, " + A.alarms_lost + " alarm" + (A.alarms_lost === 1 ? "" : "s") + " lost";
    const hc = $("h-audit").innerHTML;
    const hh = new Date(Date.parse(A.timestamp_utc) + 7200000);
    const clock = String(hh.getUTCHours()).padStart(2, "0") + ":" + String(hh.getUTCMinutes()).padStart(2, "0");
    ok(hc.includes(clock + " - " + head), "home card: Harare time and the real counts (" + clock + " - " + head + ")");
    ok(hc.includes("every night at " + A.schedule), "home card names the nightly schedule");
    ok(A.failed ? hc.includes(A.failed + " failed") : hc.includes("All passed"), "home card says when a test failed");
    $("h-audit").listeners.click[0]();
    ok(app.sandbox.CGApp.state.view === "proof" && app.sandbox.CGApp.state.proofTab === "audit", "home card opens the Night Audit");
    ok(!$("proof-audit").hidden && $("proof-crash").hidden && $("proof-chain").hidden, "only the Night Audit tab shows");
    ok($("a-sum").innerHTML.includes(head) && $("a-sum").innerHTML.includes(A.measured_on), "audit summary: counts and where measured");
    ok($("a-sealed").innerHTML.includes("chain verified"), "audit seal re-checked in the browser");
    A.tests.forEach((t) => ok($("a-list").innerHTML.includes(C_esc(t.name)), "audit list shows " + t.id));
    ok(($("a-list").innerHTML.match(/<details class="audit-test/g) || []).length === A.total, "every test can be opened");
    ok($("a-list").innerHTML.includes("SIMULATED") && $("a-list").innerHTML.includes("Measured on " + A.measured_on), "each test says what was simulated and where it was measured");
    const surge = A.tests.find((t) => t.id === "power-surge");
    ok($("a-list").innerHTML.includes(C.fmtUs(surge.measured.decision_us.max)), "surge decision time is the measured one");
    const aq = app.dom.document.body.children.find((c) => c.src === "data/audit-qnx.js");
    ok(!!aq, "dashboard looks for data/audit-qnx.js");
    if (aq) {
      const q = JSON.parse(JSON.stringify(json));
      q.measured_on = "QNX 8.0 on QEMU (test stand-in)";
      const lin = app.sandbox.CG_AUDIT;
      app.sandbox.CG_AUDIT = q;
      aq.onload();
      ok(app.sandbox.CG_AUDIT === lin && $("a-sum").innerHTML.includes("QNX 8.0 on QEMU"), "Night Audit shows the QNX results when they exist");
    }
  }

  // the opening: its story comes from the recorded full night, plays once per visit
  {
    const sb = { window: {} };
    sb.window = sb;
    ["js/scene.js", "js/intro.js"].forEach((f) => loadScript(path.join(ROOT, f), sb));
    const frames = C.expandReplay(allReplays.hornbill);
    const P = sb.CGIntro.plan(frames);
    const gl = frames.find((f, i) => i && !f.power.grid_ok && frames[i - 1].power.grid_ok);
    ok(P && P.clock === gl.clock && P.clock === "22:41", "opening: the grid fails at " + (P && P.clock) + ", as in the replay");
    const life = gl.loads.filter((l) => l.on && (l.tier === "life-support" || l.tier === "cold-chain") && sb.CGScene.MACHINES[l.id]).map((l) => l.id);
    ok(P.count === life.length && P.count === 4, "opening: protecting " + P.count + " life-critical machines, counted from the replay");
    ["oxygen", "incubator", "vaccine_fridge", "blood_fridge"].forEach((id) => ok(P.protect.includes(id), "opening keeps " + id + " lit"));
    ok(P.dark.includes("waiting") && P.dark.includes("cold_room") && !P.dark.includes("office"), "opening darkens the rooms triage left with nothing on");
    ok(P.cut.includes("sterilizer") && P.cut.includes("cooling"), "opening: triage cut the sterilizer and the fans at 22:41");
    ok(sb.CGIntro.STEPS[sb.CGIntro.STEPS.length - 1][1] <= 20000, "opening lasts 20 seconds or less");
    ok(sb.CGIntro.plan([]) === null, "no replay, no opening");

    const store = {};
    const storage = { getItem: (k) => store[k] || null, setItem: (k, v) => { store[k] = v; } };
    const timers = [];
    const a = runApp({ storage, timers });
    const $a = (id) => a.dom.byId[id];
    ok(!$a("intro").hidden && a.dom.document.body.classList.contains("intro-on"), "first visit: the opening plays");
    ok($a("in-cap1").textContent === "22:41 - Grid power lost", "opening says when the grid failed");
    ok($a("in-cap2").textContent === "Guardian is protecting 4 life-critical machines", "opening says what Guardian protects");
    ok($a("in-foot").textContent.includes("SIMULATED") && $a("in-foot").textContent.includes("(simulated)"), "opening says the data is SIMULATED");
    ok($a("in-tags").innerHTML.includes("Vaccine fridge") && $a("in-tags").innerHTML.includes("Oxygen"), "opening labels the protected machines");
    timers.splice(0).forEach((fn) => fn());
    ok(["eyes", "clinic", "gridlost", "dim", "protect"].every((s) => $a("intro").classList.contains("s-" + s)), "opening runs every step");
    timers.splice(0).forEach((fn) => fn());
    ok($a("intro").hidden && store[a.sandbox.CGIntro.KEY] === "1", "opening ends by itself and is marked as seen");
    const b = runApp({ storage, timers: [] });
    ok(!b.dom.document.body.classList.contains("intro-on") && !b.dom.byId.intro.classList.contains("on"), "same visit: the opening does not play again");
    const c = runApp({ storage, timers: [], search: "?intro=1" });
    ok(!c.dom.byId.intro.hidden, "?intro=1 plays it again");
    const t2 = [];
    const d = runApp({ storage: { getItem: () => null, setItem() {} }, timers: t2 });
    ok(!d.dom.byId.intro.hidden, "a new visit plays it");
    d.dom.byId["in-skip"].listeners.click[0]();
    ok(d.dom.byId.intro.classList.contains("out"), "Skip fades it out at once");
    t2.splice(0).forEach((fn) => fn());
    ok(d.dom.byId.intro.hidden, "after Skip the dashboard is there");
    const e = runApp({ storage: { getItem: () => null, setItem() {} }, timers: [], search: "?intro=0" });
    ok(!e.dom.document.body.classList.contains("intro-on"), "?intro=0 never plays it");
  }

  // About: the why on screen is the why in CLAUDE.md, word for word
  {
    const md = fs.readFileSync(path.join(__dirname, "..", "CLAUDE.md"), "utf8").replace(/\s+/g, " ");
    const html = fs.readFileSync(path.join(ROOT, "index.html"), "utf8");
    const about = (html.match(/<div id="about"[\s\S]*?<\/ul>/) || [""])[0].replace(/<[^>]+>/g, " ").replace(/&amp;/g, "&").replace(/\s+/g, " ");
    ["At night a rural clinic has one nurse and machines that keep people alive.",
     "When the power fails or a fridge quietly freezes, nobody notices until vaccines are ruined or a baby is at risk.",
     "Clinic Guardian is the colleague that never sleeps: it watches every machine, decides in milliseconds what gets power, warns the nurse in her language, and keeps proof nobody can fake."]
      .forEach((t) => ok(md.includes(t) && about.includes(t), "About and CLAUDE.md both say: " + t.slice(0, 40)));
    ["the nurse on duty", "the district health officer", "donors and the ministry", "the patient who never sees it but lives because of it"]
      .forEach((w) => ok(md.toLowerCase().includes(w) && about.toLowerCase().includes(w), "About names who it is for: " + w));
    const a = runApp({});
    a.dom.byId.about.hidden = true;
    a.dom.byId["about-open"].listeners.click[0]();
    ok(!a.dom.byId.about.hidden, "the i button opens About");
    a.dom.byId["about-close"].listeners.click[0]();
    ok(a.dom.byId.about.hidden, "About closes");
    const b = runApp({ search: "?about=1" });
    ok(b.dom.byId.about.hidden === false, "?about=1 opens About");
    const t = [];
    const c = runApp({ timers: t });
    c.dom.byId["about-replay"].listeners.click[0]();
    ok(c.dom.document.body.classList.contains("intro-on"), "About can play the opening again, even after it was seen");
  }

  // Zee, the guide: the tour and every answer come from the recorded state, never typed in
  {
    const Z = require("../dashboard/js/zee.js");
    const I = require("../dashboard/js/i18n.js");
    const dsb = { window: {} }; dsb.window = dsb;
    ["data/audit.js", "data/restart.js", "data/district.js", "data/proof.js"].forEach((f) => loadScript(path.join(ROOT, f), dsb));
    const frames = C.expandReplay(allReplays.hornbill);
    const rec = SEAL.readRecord(dsb.CG_PROOF);
    const base = { frames, audit: dsb.CG_AUDIT, restart: dsb.CG_RESTART, district: dsb.CG_DISTRICT, proof: dsb.CG_PROOF, proofRec: rec };
    const at = (i) => Object.assign({}, base, { status: frames[i], events: C.eventsUpTo(frames, i) });
    const text = (a) => a.lines.map((l) => l.t).join("\n");
    const r1 = (x) => (Math.round(x * 10) / 10).toFixed(1);

    // the tour: the seven moments Mo named, in her order, each moving the replay
    const T = Z.tour(base);
    ok(T.map((s) => s.id).join() === "powercut,triage,freeze,kill,audit,district,proof", "Zee's tour: power cut, triage, freeze alarm, kill the service, Night Audit, district transfer, cold chain proof");
    const gi = frames.findIndex((f, i) => i && !f.power.grid_ok && frames[i - 1].power.grid_ok);
    ok(T[0].go.t === frames[gi].sim_minute && T[0].lines[0].t === "At " + frames[gi].clock + " the grid fails." && frames[gi].clock === "22:41", "tour: the power cut is the replay's own 22:41");
    ok(T[0].lines[1].t.includes(Math.round(frames[gi].power.battery_soc * 100) + "% full"), "tour: battery level at the cut comes from the replay");
    const cut = frames[gi].loads.filter((l, k) => !l.on && frames[gi - 1].loads[k].on).map((l) => Z.NAMES[l.id]);
    ok(cut.length && cut.every((n) => T[1].lines.some((l) => l.t === n)), "tour: triage lists what the replay cut (" + cut.join(", ") + ")");
    ok(T[1].lines.some((l) => l.t === "At this load the battery lasts about " + r1(frames[gi].power.runtime_h) + " hours."), "tour: battery time is the replay's estimate");
    const fi = frames.findIndex((f) => f.alarms.some((a) => a.source === "vaccine_fridge" && a.code === "TEMP_LOW"));
    const vd = frames[fi].devices.find((d) => d.id === "vaccine_fridge");
    ok(T[2].go.t === frames[fi].sim_minute && T[2].go.view === "home" && T[2].hi === "n-lifelines", "tour: the freeze alarm moves the replay to " + frames[fi].clock);
    ok(T[2].lines.some((l) => l.t === r1(vd.temp_c) + " °C now, safe 2-8 °C"), "tour: the freeze reading and safe range come from the replay");
    ok(T[2].lines.some((l) => /^Guardian warned \d+ min before, from the trend\.$/.test(l.t)), "tour: says how early the trend warning came");
    const ki = frames.findIndex((f) => f.alarm_service && f.alarm_service.restarts >= 1);
    ok(T[3].go.t === frames[ki].sim_minute && T[3].go.proofTab === "crash" && T[3].lines[0].t.includes("signal 9"), "tour: the alarm service is killed at " + frames[ki].clock + " (signal 9)");
    ok(T[3].lines.some((l) => l.t === "Kill test: killed " + dsb.CG_RESTART.rounds + " times, " + dsb.CG_RESTART.alarms_lost + " alarms lost."), "tour: kill test numbers come from restart.js");
    ok(T[4].lines.some((l) => l.t.includes(dsb.CG_AUDIT.passed + " of " + dsb.CG_AUDIT.total + " self-tests passed")), "tour: Night Audit result comes from audit.js");
    dsb.CG_AUDIT.tests.filter((t) => t.status === "fail").forEach((t) => ok(T[4].lines.some((l) => l.t === "Failed: " + t.name), "tour names the failed test honestly: " + t.name));
    const tr0 = dsb.CG_DISTRICT.with_network.transfers[0], sm = dsb.CG_DISTRICT.with_network.summary;
    ok(T[5].go.view === "district" && T[5].go.day === tr0.day && T[5].lines.some((l) => l.t === "In " + dsb.CG_DISTRICT.days + " simulated days: " + sm.transfers + " transfers, " + sm.stockout_days + " days without medicine."), "tour: district numbers come from district.js");
    ok(T[5].lines.some((l) => l.t === "Medicine sent: " + dsb.CG_DISTRICT.items[tr0.item].name + ", " + tr0.qty + " " + dsb.CG_DISTRICT.items[tr0.item].unit), "tour: the first transfer is the simulation's first transfer");
    ok(T[6].lines.some((l) => l.t === "In range " + rec.hoursInRange + " of " + rec.hours + " hours") && T[6].go.proofTab === "chain", "tour: cold chain hours come from the sealed record");
    ok(T.every((s) => s.hi && s.go.view), "every tour step moves a view and lights up a part of the screen");
    const html = fs.readFileSync(path.join(ROOT, "index.html"), "utf8");
    ok(T.every((s) => html.includes('id="' + s.hi + '"')), "every part Zee lights up is on the page");
    ok(Z.tour({}).length === 0, "no recorded night, no tour");

    // Ask Zee: Mo's example, from the live state
    const a1 = Z.answer("Why is the vaccine fridge red?", at(fi));
    ok(a1.kind === "vaccine_fridge" && text(a1).includes("Reading now: " + r1(vd.temp_c) + " °C") && text(a1).includes("Safe range: 2-8 °C"), "Ask Zee: the vaccine fridge reading and safe range");
    ok(text(a1).includes("Since " + frames[fi].clock) && text(a1).includes("Vaccine fridge too cold - check the thermostat now"), "Ask Zee: since when, and what to do, from Guardian's own alert");
    const later = fi + 6;
    ok(text(Z.answer("vaccine fridge", at(later))).includes("(" + (frames[later].sim_minute - frames[fi].sim_minute) + " min)"), "Ask Zee: how long it has been, counted from the state");
    const a2 = Z.answer("Is the power on?", at(gi + 1));
    ok(text(a2).includes("Mains power is off - running on battery") && text(a2).includes("Battery: " + Math.round(frames[gi + 1].power.battery_soc * 100) + "%"), "Ask Zee: power and battery from the state");
    ok(text(Z.answer("Is the power on?", at(0))).includes("Mains power is on."), "Ask Zee: mains on at the start of the night");
    ok(text(Z.answer("What is Guardian protecting?", at(gi))).includes("Guardian is protecting 4 life-critical machines"), "Ask Zee: what Guardian protects matches the opening");
    const bad = frames[fi].lifelines.filter((l) => l.level !== "green").length;
    ok(text(Z.answer("What needs me right now?", at(fi))).includes(bad + " of 4 lifelines need you"), "Ask Zee: what needs the nurse, from the lifelines");
    ok(text(Z.answer("What happened tonight?", at(gi))).includes("Mains power is off - running on battery"), "Ask Zee: tonight's events from the replay");
    ok(text(Z.answer("Did the Night Audit pass?", at(0))).includes(dsb.CG_AUDIT.passed + " of " + dsb.CG_AUDIT.total), "Ask Zee: Night Audit from audit.js");
    ok(text(Z.answer("oxygen", at(0))).includes("Purity now: " + Math.round(frames[0].devices.find((d) => d.id === "oxygen").o2_purity) + "%"), "Ask Zee: oxygen purity from the state");
    ok(Z.answer("Magetsi aripo here?", at(gi)).kind === "power" && Z.answer("Kungani ifriji yemigomo ibomvu?", at(fi)).kind === "vaccine_fridge", "Ask Zee understands a few Shona and isiNdebele questions");

    // never medical advice; anything outside the system goes to a clinician
    ["What dose of oxytocin should I give?", "My baby has a fever, what do I do?", "Can you diagnose this rash?", "Which antibiotic should I give?", "How much paracetamol for a child? 500 mg?"]
      .forEach((q) => { const a = Z.answer(q, at(fi)); ok(a.kind === "medical" && text(a).includes("Please ask a clinician.") && !/\d/.test(text(a)), "no medical advice for: " + q); });
    const use = Z.answer("Can I still use the vaccines?", at(fi + 10));
    ok(use.kind === "use" && text(use).includes("Please ask a clinician.") && text(use).includes("What Guardian says:"), "can I still use it: Guardian's own alerts, then a clinician decides");
    ok(Z.answer("alarm service crash", at(ki)).kind === "crash", "'crash' and 'still' are not read as medical words");
    const unk = Z.answer("What is the weather in Harare?", at(0));
    ok(unk.kind === "unknown" && text(unk).includes("please ask a clinician"), "outside the system: Zee says so and points to a clinician");
    ok(Z.answer("Is the power on?", {}).kind === "nostate", "no state, no answer made up");

    // every number Zee says is in the state it was given
    for (let i = 0; i < frames.length; i += 7) {
      const st = frames[i];
      const nums = new Set(JSON.stringify(st).match(/-?\d+(\.\d+)?/g).flatMap((n) => [n, String(Math.round(+n)), r1(+n), String(Math.round(+n * 100))]));
      for (const q of Z.QUICK.slice(0, 4).concat(["oxygen", "incubator", "blood fridge"])) {
        for (const l of Z.answer(q, at(i)).lines) {
          for (const n of (l.t.replace(/\d\d:\d\d/g, "").replace(/(\d)-/g, "$1 ").match(/-?\d+(\.\d+)?/g) || [])) {
            if (n === "4" || nums.has(n)) continue;
            // minutes since an alarm: a difference of two minutes in the state
            if (/\(\d+ min\)/.test(l.t)) continue;
            ok(false, "Zee said " + n + " at " + st.clock + " (" + q + ") but the state has no such number: " + l.t);
          }
        }
      }
    }

    // no keys, no model, nothing leaves the browser
    const zsrc = fs.readFileSync(path.join(ROOT, "js", "zee.js"), "utf8");
    ok(!/fetch\(|XMLHttpRequest|api[_-]?key|sk-|Authorization|anthropic|openai/i.test(zsrc), "zee.js has no API key and calls no server: fully rules-based");

    // voice: only where the device has one for the language, and honest when not
    const vsb = (voices, lang) => {
      const sb = { window: {} }; sb.window = sb;
      if (voices) { sb.speechSynthesis = { getVoices: () => voices }; sb.SpeechSynthesisUtterance = function () {}; }
      vm.runInNewContext(zsrc, sb);
      return sb.CGZee.voiceNote(lang);
    };
    ok(vsb(null, "en") === "This browser can't speak, so Zee shows text only.", "no speech in the browser: Zee says it shows text only");
    ok(vsb([{ lang: "en-GB" }], "en") === "", "an English voice speaks English");
    ok(vsb([{ lang: "en-GB" }], "sn") === "No Shona voice on this device, so Zee shows text only.", "no Shona voice: Zee says so, and never reads Shona with an English voice");
    ok(vsb([{ lang: "en-US" }, { lang: "zu-ZA" }], "nd") === "No isiNdebele voice on this device, so Zee shows text only.", "isiNdebele is never read with another language's voice");
    ok(vsb([{ lang: "sn-ZW" }], "sn") === "", "a Shona voice, where the device has one, speaks Shona");

    // every line Zee can say has a Shona and an isiNdebele line (results text from a test run stays as measured)
    const SN = I.compile(JSON.parse(fs.readFileSync(path.join(ROOT, "i18n", "sn.json"), "utf8")));
    const NDc = I.compile(JSON.parse(fs.readFileSync(path.join(ROOT, "i18n", "nd.json"), "utf8")), "nd");
    const said = new Set();
    T.forEach((s) => { said.add(s.title); s.lines.forEach((l) => said.add(l.t)); });
    const qs = Z.QUICK.concat(["oxygen", "incubator", "blood fridge", "fridge", "medicine", "alarm service", "proof", "who are you", "dose", "weather", "can I still use the vaccines", ""]);
    Object.keys(allReplays).forEach((id) => {
      const F = C.expandReplay(allReplays[id]);
      for (let i = 0; i < F.length; i += 4) qs.forEach((q) => Z.answer(q, Object.assign({}, base, { status: F[i], events: [] })).lines.forEach((l) => said.add(l.t)));
    });
    Z.answer("x", {}).lines.forEach((l) => said.add(l.t));
    Z.QUICK.forEach((q) => said.add(q));
    const measured = new Set(dsb.CG_AUDIT.tests.map((t) => t.result));
    const noSn = [...said].filter((t) => !measured.has(t) && I.tr(SN, t) === null), noNd = [...said].filter((t) => !measured.has(t) && I.tr(NDc, t) === null);
    ok(noSn.length === 0, "every line Zee says has a Shona line" + (noSn.length ? " (missing: " + noSn.slice(0, 3).join(" | ") + ")" : ""));
    ok(noNd.length === 0, "every line Zee says has an isiNdebele line" + (noNd.length ? " (missing: " + noNd.slice(0, 3).join(" | ") + ")" : ""));

    // the fridge forecast (step 4): Zee answers from the estimate, in all three languages
    {
      const PR = require("../dashboard/js/predict.js");
      const fsay = new Set();
      [["kingfisher", 150], ["hornbill", 172], ["hornbill", 300], ["fish-eagle", 1100], ["sunbird", 300]].forEach(([k, m]) => {
        const F = C.expandReplay(allReplays[k]), i = C.frameIndexAt(F, m);
        const fc = ["vaccine_fridge", "blood_fridge"].map((id) => PR.forecast(F, i, id)).filter(Boolean);
        const a = Z.answer("How long has the vaccine fridge got?", { status: F[i], forecasts: fc, forecastCheck: { held: 62, crossed: 67 } });
        ok(a.kind === "forecast", "Zee: 'how long has the fridge got' is a forecast question (" + k + ")");
        a.lines.forEach((l) => fsay.add(l.t));
      });
      ok([...fsay].some((t) => /^Vaccine fridge: may pass 8 °C in about /.test(t)) && fsay.has("Confidence high"), "Zee gives the time to 8 °C and the confidence");
      ok([...fsay].some((t) => /may fall below 2 °C/.test(t)), "Zee warns of freezing too");
      ok(fsay.has("This is an estimate from a straight line, if nothing changes - not a promise."), "Zee says it is an estimate, not a promise");
      ok(Z.answer("how long does the battery last", { status: frames[0], forecasts: [] }).kind === "power", "'how long' about the battery stays a power question");
      const nS = [...fsay].filter((t) => I.tr(SN, t) === null), nN = [...fsay].filter((t) => I.tr(NDc, t) === null);
      ok(!nS.length && !nN.length, "every forecast line has Shona and isiNdebele" + (nS.length + nN.length ? " (missing: " + nS.concat(nN).slice(0, 3).join(" | ") + ")" : ""));
    }

    // on the page: open, ask, take the tour
    const app = runApp({ search: "?mode=replay&clinic=hornbill&paused=1" });
    await new Promise((r) => setImmediate(r));
    const $z = (id) => app.dom.byId[id];
    const S = app.sandbox.CGApp.state;
    ok(html.includes('src="js/zee.js"') && html.includes('id="zee-open"'), "page loads zee.js and has the Zee button");
    $z("zee").hidden = true;
    $z("zee-open").listeners.click[0]();
    ok(!$z("zee").hidden && $z("zee-open").hidden, "the Zee button opens Zee");
    ok($z("zee-vnote").textContent === "This browser can't speak, so Zee shows text only." && !$z("zee-vnote").hidden, "Zee says plainly when it can only show text");
    ok($z("zee-body").innerHTML.includes("Hello, I'm Zee.") && $z("zee-body").innerHTML.includes("Why is the vaccine fridge red?"), "Zee starts with a hello and question chips");
    S.t = frames[fi].sim_minute;
    $z("zee-q").value = "Why is the vaccine fridge red?";
    $z("zee-send").listeners.click[0]();
    ok($z("zee-body").innerHTML.includes("Reading now: " + r1(vd.temp_c) + " °C") && $z("zee-q").value === "", "asking on the page answers from the replay at that moment");
    $z("zee-body").listeners.click[0]({ target: { dataset: { q: "What dose should I give?" } } });
    ok($z("zee-body").innerHTML.includes("Please ask a clinician."), "a chip or typed medical question gets the clinician answer");
    $z("zee-tour").listeners.click[0]();
    ok(S.view === "power" && S.t === frames[gi].sim_minute && S.playing === false && $z("p-banner").classList.contains("zee-hi"), "tour step 1 moves the replay to the power cut and lights up the banner");
    ok($z("zee-body").innerHTML.includes("Step 1 of 7"), "tour shows Step 1 of 7");
    $z("zee-body").listeners.click[0]({ target: { dataset: { zt: "next" } } });
    $z("zee-body").listeners.click[0]({ target: { dataset: { zt: "next" } } });
    ok(S.view === "home" && S.t === frames[fi].sim_minute && $z("n-lifelines").classList.contains("zee-hi") && !$z("p-banner").classList.contains("zee-hi"), "tour step 3 goes back to the freeze alarm and moves the highlight");
    $z("zee-body").listeners.click[0]({ target: { dataset: { zt: "next" } } });
    ok(S.view === "proof" && S.proofTab === "crash", "tour step 4 opens the kill test");
    $z("zee-body").listeners.click[0]({ target: { dataset: { zt: "back" } } });
    ok(S.view === "home", "Back goes back a step");
    $z("zee-body").listeners.click[0]({ target: { dataset: { zt: "stop" } } });
    ok(!$z("n-lifelines").classList.contains("zee-hi") && $z("zee-body").innerHTML.includes('class="zchips"'), "End tour clears the highlight and goes back to Ask Zee");
    $z("zee-close").listeners.click[0]();
    ok($z("zee").hidden && !$z("zee-open").hidden, "Zee closes");
    const tz = runApp({ search: "?mode=replay&zee=tour" });
    await new Promise((r) => setImmediate(r));
    ok(!tz.dom.byId.zee.hidden && tz.sandbox.CGApp.state.view === "power", "?zee=tour opens the tour");
  }

  // wide screen: the overview layout draws the live clinic too
  const appW = runApp({ search: "?mode=replay&clinic=hornbill&t=200&paused=1", wide: true });
  await new Promise((r) => setImmediate(r));
  ok(appW.dom.byId["h-iso"].children.length > 5, "wide screen: overview shows the clinic in real time");
  ok(appW.dom.byId["h-stats"].innerHTML.includes("Clinic status") && appW.dom.byId["h-levels"].innerHTML.includes("Battery"), "wide screen: stat row and levels drawn");

  // step 4: the fridge forecast on Home and in the medicine store (Kingfisher: compressor running, not cooling)
  {
    const af = runApp({ search: "?mode=replay&clinic=kingfisher&t=150&paused=1" });
    await new Promise((r) => setImmediate(r));
    const hf = af.dom.byId["h-forecast"].innerHTML;
    ok(/Fridge forecast/.test(hf) && /class="est-tag">Estimate</.test(hf), "Home shows the fridge forecast, labelled Estimate");
    ok(/until 8 °C/.test(hf) && /Confidence (high|medium|low)/.test(hf) && /Range: /.test(hf), "the forecast gives the time to 8 °C, a range and a confidence");
    ok(/compressor running but not cooling/.test(hf) && /not a promise/.test(hf), "the forecast names the cause and says it is not a promise");
    ok(/Checked on the 5 recorded nights \(simulated\): \d+ of \d+ estimates landed inside their range/.test(hf), "the forecast says how often it held on the recorded nights (measured, not typed in)");
    const tiles = af.dom.byId["h-tiles"].innerHTML.split("<article").slice(1);
    const vfTile = tiles.filter((t) => t.includes("Vaccine fridge"))[0] || "";
    const stK = af.sandbox.CGApp.state, frK = stK.clinics.kingfisher.frames[C.frameIndexAt(stK.clinics.kingfisher.frames, 150)];
    const ccLevel = frK.lifelines.filter((l) => l.key === "cold_chain")[0].level;
    ok(vfTile.startsWith(' class="tile ' + ccLevel + '"'), "an estimate never changes a level: the vaccine fridge tile shows the guardian's own cold chain level (" + ccLevel + ")");
    const bad = checkConsistent((id) => af.dom.byId[id], "kingfisher t=150");
    ok(!bad, bad || "screens agree with the forecast showing");
    af.sandbox.CGApp.show("medicine");
    ok(/Passes 8 °C in about/.test(af.dom.byId["s-cold"].innerHTML), "Medicine: cold storage shows the estimate under the fridge");
    const aw = runApp({ search: "?mode=replay&clinic=weaverbird&t=300&paused=1" });
    await new Promise((r) => setImmediate(r));
    ok(/Cooling normally|Resting - its thermostat/.test(aw.dom.byId["h-forecast"].innerHTML) && !/until 8 °C/.test(aw.dom.byId["h-forecast"].innerHTML), "a normal night: the forecast says the fridges are fine, with no estimate");
  }

  // step 5: Guardian Operations - the approvals inbox and the SMS log (simulated)
  {
    const ao = runApp({ search: "?mode=replay&clinic=kingfisher&t=150&paused=1" });
    await new Promise((r) => setImmediate(r));
    const $o = (id) => ao.dom.byId[id], SO = ao.sandbox.CGApp.state;
    ok(!$o("tab-badge").hidden && $o("tab-badge").textContent === "1", "the Inbox tab shows how many suggestions wait (1)");
    ao.sandbox.CGApp.show("inbox");
    ok(!$o("view-inbox").hidden && SO.view === "inbox", "the Inbox screen opens");
    const wv = $o("o-waiting").innerHTML;
    ok(/Call the fridge technician/.test(wv) && /<span>Fridge technician<\/span>/.test(wv) && /\(fictional\)/.test(wv) && /Approve and send/.test(wv) && /Dismiss/.test(wv), "the suggestion: what, to whom (fictional), approve or dismiss");
    ok(/translate="no">Clinic Guardian - Kingfisher Maternity Unit: the vaccine fridge is running but not cooling/.test(wv), "the message that would go out is shown in full before anyone approves");
    ok(/SIMULATED - no real SMS leaves this page/.test(ao.dom.html) && /Guardian suggests; a person approves/.test(ao.dom.html), "the screen says it is simulated and that a person decides");
    ok(/CHECK: Vaccine fridge is not cooling - call the fridge technician/.test($o("o-log").innerHTML) && /<span class="tag ok">Sent<\/span>/.test($o("o-log").innerHTML), "the nurse got a text for the alarm");
    const click = (sel, data) => $o("view-inbox").listeners.click[0]({ target: { closest: (s) => (s === sel ? { dataset: data || {} } : null) } });
    click("button[data-act]", { act: "approve", id: "vaccine_fridge:fix" });
    ok($o("tab-badge").hidden && /Nothing waiting/.test($o("o-waiting").innerHTML), "approved: nothing left waiting, the badge goes");
    ok(/Call the fridge technician<\/span><span class="tag ok">Sent/.test($o("o-done").innerHTML), "approved: listed as decided and sent");
    ok(/<span>Fridge technician<\/span><\/span><span class="tag ok">Sent/.test($o("o-log").innerHTML), "approved: the text to the technician is in the log");
    SO.t = 160; ao.sandbox.CGApp.show("inbox");
    click("#o-signal");
    ok(SO.gaps.length === 1 && /No phone signal/.test($o("o-signal").innerHTML) && $o("o-signal").attrs["aria-pressed"] === "false", "phone signal off");
    const alarmAt = SO.clinics.kingfisher.frames.find((f) => (f.alarms || []).some((a) => a.code === "TEMP_HIGH")).sim_minute;
    const kfr = SO.clinics.kingfisher.frames, nowM = kfr[C.frameIndexAt(kfr, alarmAt + 5)].sim_minute;
    SO.t = nowM; ao.sandbox.CGApp.show("inbox");
    const queued = C.eventsUpTo(SO.clinics.kingfisher.frames, C.frameIndexAt(SO.clinics.kingfisher.frames, SO.t)).filter((e) => (e.kind === "alarm" || e.kind === "escalate") && e.minute >= 160);
    const worst = nowM - Math.min(...queued.map((e) => e.minute));
    ok(queued.length >= 1 && /Waiting for signal/.test($o("o-log").innerHTML) && new RegExp(queued.length + " waiting for signal").test($o("o-sum").innerHTML), "new alarms with no signal wait in the queue (" + queued.length + ")");
    ok(/Tell the immunisation officer/.test($o("o-waiting").innerHTML), "the fridge too warm: a new suggestion to tell the immunisation officer");
    click("#o-signal");
    ok(new RegExp("Sent " + (nowM - alarmAt) + " min late").test($o("o-log").innerHTML) && new RegExp(queued.length + " sent late, worst " + worst + " min").test($o("o-sum").innerHTML), "signal back: the queue goes out, each text marked how late (" + (nowM - alarmAt) + " min, worst " + worst + " min)");
    SO.t = 100; ao.sandbox.CGApp.show("inbox");
    ok(/Call the fridge technician/.test($o("o-waiting").innerHTML) && !/Fridge technician<\/span><\/span>/.test($o("o-log").innerHTML), "rewound before the approval: the suggestion waits again, nothing sent yet");
    ao.sandbox.CGApp.show("home");
    const bad5 = checkConsistent((id) => ao.dom.byId[id], "kingfisher with the inbox");
    ok(!bad5, bad5 || "screens still agree with the inbox in use");
    const ow = runApp({ search: "?mode=replay&clinic=weaverbird&t=300&paused=1&view=inbox" });
    await new Promise((r) => setImmediate(r));
    ok(ow.dom.byId["tab-badge"].hidden && /Nothing waiting/.test(ow.dom.byId["o-waiting"].innerHTML) && /No texts yet tonight/.test(ow.dom.byId["o-log"].innerHTML), "a normal night: empty inbox, no texts");
  }

  // step 6: Medicine Bridge - anonymous need, simulated donor, dispense, seal, proof with QR
  {
    const hf = C.expandReplay(allReplays.hornbill);
    const lowAt = hf.find((f) => (f.medicine || []).some((m) => m.name === "Oxytocin" && m.stock <= m.reorder_at)).sim_minute;
    const ab = runApp({ search: "?mode=replay&clinic=hornbill&t=" + (lowAt + 10) + "&paused=1&view=medicine&med=bridge" });
    await new Promise((r) => setImmediate(r));
    const $b = (id) => ab.dom.byId[id], SB = ab.sandbox.CGApp.state;
    ok(SB.medTab === "bridge" && !$b("med-bridge").hidden && $b("med-store").hidden, "?med=bridge opens the Medicine Bridge pane, the store pane hides");
    ok(/Oxytocin/.test($b("b-needs").innerHTML) && /Post the need/.test($b("b-needs").innerHTML) && /translate="no">MB-HH-/.test($b("b-needs").innerHTML), "Hornbill: an oxytocin need waits to be posted, with its id");
    ok(/Low: \d+ left, reorder at \d+|Out of stock/.test($b("b-needs").innerHTML), "the need says why: how many are left");
    ok(/once a need has been funded, dispensed and sealed/.test($b("b-proof").innerHTML), "no proof card before the record is sealed");
    ok(/SIMULATED - no real money, donors or medicine/.test(ab.dom.html) && /no patient name or details are kept, and no prices/.test(ab.dom.html), "the screen says it is simulated, anonymous and has no prices");
    const oxId = (/data-bridge="(MB-HH-[^"]+)"/.exec($b("b-needs").innerHTML) || [])[1];
    const bclick = (sel, data) => $b("view-medicine").listeners.click.forEach((fn) => fn({ target: { closest: (s) => (s === sel ? { dataset: data || {} } : null) } }));
    bclick("button[data-bridge]", { bridge: oxId });
    ok(/Fund \(simulated donor\)/.test($b("b-needs").innerHTML) && /<li class="done"><i><\/i><b>Need posted<\/b>/.test($b("b-needs").innerHTML), "posted: the track shows step 1 done and offers the simulated donor");
    bclick("button[data-bridge]", { bridge: oxId });
    ok(/Dispense and scan the pack/.test($b("b-needs").innerHTML), "funded: next, dispense and scan");
    bclick("button[data-bridge]", { bridge: oxId });
    ok(/Scanned<\/span> <code translate="no">\(01\)\d{14}\(17\)\d{6}\(10\)[^(]+\(21\)MB\d{7}<\/code>/.test($b("b-needs").innerHTML), "dispensed: the GS1 code of the scanned pack is shown");
    bclick("button[data-bridge]", { bridge: oxId });
    const pf = $b("b-proof").innerHTML;
    ok(/class="need[^"]* sealed"/.test($b("b-needs").innerHTML) && /Show the proof/.test($b("b-needs").innerHTML), "sealed: the need card is marked sealed");
    ok(/Sealed - 4 steps chained/.test(pf) && /<svg/.test(pf) && /href="https:\/\/clinic-guardian\.vercel\.app\/bridge\.html\?d=[A-Za-z0-9_-]+&amp;h=[0-9a-f]{64}"/.test(pf), "proof card: verified badge, a QR code and the bridge.html check link");
    ok(/a donor \(simulated\)/.test(pf) && /No patient name or details/.test(pf) && !/price:|\$\d/.test(pf), "proof card: simulated donor, no patient details, no prices");
    const href = (/href="([^"]+bridge\.html[^"]+)"/.exec(pf) || [])[1].replace(/&amp;/g, "&");
    const page = runBridgePage(href.slice(href.indexOf("?")));
    ok(page.result.className.includes("green") && /Seal verified/.test(page.result.innerHTML) && /Oxytocin/.test(page.rows.innerHTML), "the QR link opens a check page that verifies this record");
    ok(SB.decisions && Object.keys(SB.bridge).length === 1, "one record kept in the page, none sent anywhere");
    ab.sandbox.CGApp.medTab("store");
    ok(!$b("med-store").hidden && $b("med-bridge").hidden, "the Store tab brings the store back");
    ab.sandbox.CGApp.show("home");
    const bad6 = checkConsistent((id) => ab.dom.byId[id], "hornbill with the bridge");
    ok(!bad6, bad6 || "screens still agree with the bridge in use");
    const wb = runApp({ search: "?mode=replay&clinic=weaverbird&t=300&paused=1&view=medicine&med=bridge" });
    await new Promise((r) => setImmediate(r));
    const wbn = wb.dom.byId["b-needs"];
    ok(/No medicine is short at this clinic right now/.test(wbn.innerHTML) && /Post a practice need/.test(wbn.innerHTML), "a normal night: nothing short, a practice need can be posted");
    wb.dom.byId["view-medicine"].listeners.click.forEach((fn) => fn({ target: { closest: (s) => (s === "button[data-bpractice]" ? { dataset: { bpractice: "1" } } : null) } }));
    ok(/Practice need - not from tonight&#39;s stock|Practice need - not from tonight's stock/.test(wbn.innerHTML) && /class="need practice"/.test(wbn.innerHTML), "the practice need is clearly marked");
  }

  // fix 2: Pack check - a real GS1 DataMatrix scan read and checked against the local list
  {
    const ak = runApp({ search: "?mode=replay&clinic=hornbill&t=700&paused=1&view=medicine&med=scan" });
    await new Promise((r) => setImmediate(r));
    const $k = (id) => ak.dom.byId[id], SK = ak.sandbox.CGApp.state;
    ok(SK.medTab === "scan" && !$k("med-scan").hidden && $k("med-store").hidden && $k("med-bridge").hidden, "?med=scan opens the Pack check pane, the others hide");
    ok(/data-kscan="0">Genuine pack/.test($k("k-samples").innerHTML) && /Recalled batch/.test($k("k-samples").innerHTML) && /Impossible date/.test($k("k-samples").innerHTML), "sample scans offered");
    ok(/Pick a sample scan/.test($k("k-result").innerHTML), "no result before a scan");
    ok(/SIMULATED - made-up products, batches and recalls/.test(ak.dom.html) && /MCAZ in Zimbabwe/.test(ak.dom.html) && /Not connected yet/.test(ak.dom.html), "the pane says simulated, and that the regulator is not connected yet");
    const kclick = (i) => $k("view-medicine").listeners.click.forEach((fn) => fn({ target: { closest: (s) => (s === "button[data-kscan]" ? { dataset: { kscan: String(i) } } : null) } }));
    kclick(0);
    let kr = $k("k-result").innerHTML;
    ok(/vbadge green/.test(kr) && /<b>Pass<\/b>/.test(kr) && /registered product, batch not recalled/.test(kr), "genuine pack: Pass");
    ok(/translate="no">\]d201\d{14}17\d{6}10[^<]+&lt;GS&gt;21PK40117</.test(kr), "the raw scan is shown with <GS> for the separator");
    ok(/Checked by: local list/.test(kr) && /Regulator \(MCAZ\): not connected yet/.test(kr), "says who checked it and that MCAZ was not reachable");
    ok(/^\]d2/.test($k("k-input").value) && $k("k-input").value.includes("<GS>"), "the scan is put in the box, typeable");
    kclick(1);
    kr = $k("k-result").innerHTML;
    ok(/vbadge red/.test(kr) && /already dispensed - the code may be copied/.test(kr) && /Set it aside for the pharmacist/.test(kr), "the same code again: copied code, set aside");
    kclick(2);
    kr = $k("k-result").innerHTML;
    ok(/vbadge red/.test(kr) && /batch AMX2511 recalled: failed a dissolution test \(SIMULATED\)/.test(kr), "recalled batch: stopped, with the reason");
    kclick(3);
    ok(/the product number is not valid/.test($k("k-result").innerHTML), "made-up product number: check digit fails");
    kclick(4);
    ok(/not a registered product on the list/.test($k("k-result").innerHTML) && /not on the list<\/span>/.test($k("k-result").innerHTML), "valid number not on the list: unknown product");
    kclick(5);
    ok(/<b>Not read<\/b><small>the expiry date has no such day/.test($k("k-result").innerHTML), "31 February: not read, says why");
    $k("k-input").value = "";
    $k("k-form").listeners.submit.forEach((fn) => fn({ preventDefault() {} }));
    ok(/the scan is empty/.test($k("k-result").innerHTML), "an empty box: says the scan is empty");
    $k("k-input").value = "(01)02900001000116(17)270331(10)OXY2603(21)TYPED1";
    $k("k-form").listeners.submit.forEach((fn) => fn({ preventDefault() {} }));
    ok(/<b>Pass<\/b>/.test($k("k-result").innerHTML) && /Oxytocin/.test($k("k-result").innerHTML), "a typed bracketed code is checked too");
    ak.sandbox.CGApp.show("home");
    const bad7 = checkConsistent((id) => ak.dom.byId[id], "hornbill with pack check");
    ok(!bad7, bad7 || "screens still agree with the pack check in use");
  }

  // live mode against a fake server that serves a recorded frame
  const frames = C.expandReplay(allReplays.hornbill);
  const live = JSON.parse(JSON.stringify(frames[120]));
  const acks = [];
  const timers = [];
  const fetch = (url) => {
    if (url.startsWith("api/ack")) { acks.push(url); return Promise.resolve({ ok: true, json: () => ({ ok: true }) }); }
    return Promise.resolve({ ok: true, json: () => JSON.parse(JSON.stringify(live)) });
  };
  const app2 = runApp({ search: "", protocol: "http:", fetch, timers });
  await new Promise((r) => setTimeout(r, 20));
  const $2 = (id) => app2.dom.byId[id];
  ok($2("mode-badge").textContent === "LIVE", "live mode when the status server answers");
  ok($2("n-lifelines").innerHTML.includes(live.lifelines.find((l) => l.level !== "green").message), "live home view shows the live message");
  const red = live.lifelines.find((l) => l.level !== "green" && !l.acked);
  if (red) {
    const target = { closest: () => ({ dataset: { source: red.source, code: red.code } }) };
    $2("n-lifelines").listeners.click[0]({ target });
    ok(acks.length === 1 && acks[0].includes("source=" + encodeURIComponent(red.source)), "acknowledge posts to the server");
  }
  threw = null;
  try {
    const tb = app2.dom.document.querySelectorAll(".tabs button");
    [1, 2, 3, 4, 5, 0].forEach((i) => { tb[i].listeners.click[0](); app2.rafs.length && app2.rafs.shift()(1000 * (i + 1)); });
  } catch (e) { threw = e; }
  ok(!threw, "live run of every view throws nothing" + (threw ? ": " + threw.stack : ""));
  ok(($2("d-tonight").innerHTML.match(/LIVE/g) || []).length >= 1, "district view marks the live clinic");
}

/* ---------- verify.html: the page the QR code opens ---------- */
function runVerify(search, ledger) {
  const vhtml = fs.readFileSync(path.join(ROOT, "verify.html"), "utf8");
  const els = {};
  const mk = () => ({ className: "", innerHTML: "" });
  const sb = { window: {}, URLSearchParams, location: { search }, performance: { now: () => 0 }, Math, String, JSON, Date };
  sb.document = { getElementById: (id) => (els[id] = els[id] || mk()) };
  sb.window = sb;
  loadScript(path.join(ROOT, "data", "proof.js"), sb);
  if (ledger) sb.CG_PROOF.ledger = ledger;
  loadScript(path.join(ROOT, "js", "seal.js"), sb);
  const inline = vhtml.match(/<script>([\s\S]*?)<\/script>/)[1];
  vm.runInNewContext(inline, sb);
  return { result: els["v-result"], rows: els["v-rows"], html: vhtml };
}
/* ---------- bridge.html: the page the Medicine Bridge QR code opens ---------- */
function runBridgePage(search) {
  const html = fs.readFileSync(path.join(ROOT, "bridge.html"), "utf8");
  const els = {};
  const mk = () => ({ className: "", innerHTML: "" });
  const sb = { URLSearchParams, location: { search }, Math, String, JSON, Date, Object, Array };
  sb.document = { getElementById: (id) => (els[id] = els[id] || mk()) };
  sb.btoa = (x) => Buffer.from(x, "binary").toString("base64");
  sb.atob = (x) => Buffer.from(x, "base64").toString("binary");
  sb.window = sb;
  loadScript(path.join(ROOT, "js", "seal.js"), sb);
  loadScript(path.join(ROOT, "js", "bridge.js"), sb);
  const inline = html.match(/<script>([\s\S]*?)<\/script>/)[1];
  vm.runInNewContext(inline, sb);
  return { result: els["v-result"], rows: els["v-rows"], steps: els["v-steps"], html };
}
function bridgePage() {
  const B = require("../dashboard/js/bridge.js");
  const hf = C.expandReplay(allReplays.hornbill), late = hf[hf.length - 1];
  const n = B.needs(late, false)[0];
  let r = B.start(n, "04:10");
  ["04:15", "04:20", "04:25"].forEach((t) => { r = B.step(r, late, t); });
  const q = B.link(r).replace(/^bridge\.html/, "");
  const good = runBridgePage(q);
  ok(good.result.className.includes("green") && /Seal verified/.test(good.result.innerHTML), "bridge check page: a sealed record verifies");
  ok(good.rows.innerHTML.includes(B.head(r)) && /\(simulated\)/.test(good.rows.innerHTML) && /No patient name or details are kept/.test(good.rows.innerHTML), "bridge check page: the last seal, the clinic marked simulated, no patient details");
  ok((good.steps.innerHTML.match(/<li>/g) || []).length === 4 && /Need posted/.test(good.steps.innerHTML) && /Sealed/.test(good.steps.innerHTML), "bridge check page lists the four sealed lines");
  const p = new URLSearchParams(q), rec = JSON.parse(B.unb64u(p.get("d")));
  rec.packs = 5;
  const bad = runBridgePage("?d=" + B.b64u(JSON.stringify(rec)) + "&h=" + p.get("h"));
  ok(bad.result.className.includes("red") && /changed/.test(bad.result.innerHTML), "bridge check page: a changed record fails");
  ok(runBridgePage("").result.className.includes("red"), "bridge check page: no record, no green");
  ok(/SIMULATED/.test(good.html) && /Powered by <b>Zeesoo<\/b>/.test(good.html) && /not a certified medical device/.test(good.html) && /demo the key is published/.test(good.html), "bridge check page: brand, footer, SIMULATED and honest about the demo key");
  ok(!/<script[^>]+src="https?:/.test(good.html) && !/<link[^>]+href="https?:/.test(good.html), "bridge check page uses no CDNs");
}
function verifyPage() {
  const good = runVerify("?r=" + PROOF.record_id);
  ok(good.result.className.includes("green") && good.result.innerHTML.includes("Seal verified"), "check page: the published record verifies");
  ok(good.rows.innerHTML.includes(PROOF.head) && good.rows.innerHTML.includes("(simulated)"), "check page shows the seal and marks the clinic simulated");
  const tampered = PROOF.ledger.slice();
  const i = tampered.findIndex((l) => l.includes("|READING|"));
  tampered[i] = tampered[i].replace(/(\d)\.(\d)/, (m, a, b) => a + "." + ((+b + 1) % 10));
  const bad = runVerify("?r=" + PROOF.record_id, tampered);
  ok(bad.result.className.includes("red") && bad.result.innerHTML.includes("changed"), "check page: a changed record fails");
  ok(runVerify("?r=CG-NOT-A-RECORD").result.innerHTML.includes("Unknown record"), "check page: an unknown record id is refused");
  ok(/SIMULATED/.test(good.html) && /Powered by <b>Zeesoo<\/b> - Land\. People\. Health\./.test(good.html) && /a Zeesoo system/.test(good.html), "check page carries the brand, footer and SIMULATED");
  ok(/not a certified medical device/.test(good.html) && /demo key|public key/.test(good.html), "check page is honest about the demo key and the device");
  ok(!/<script[^>]+src="https?:/.test(good.html) && !/<link[^>]+href="https?:/.test(good.html), "check page uses no CDNs");
}

// ---- English / Shona switch: all Shona in one file, English next to each line
function shonaTests() {
  const I = require("../dashboard/js/i18n.js");
  const snPath = path.join(ROOT, "i18n", "sn.json");
  const SN = JSON.parse(fs.readFileSync(snPath, "utf8"));
  ok(Array.isArray(SN.strings) && SN.strings.length > 100 && /draft/i.test(SN.status), "sn.json holds the Shona lines, marked as a draft");
  ok(SN.strings.every((s) => typeof s.en === "string" && typeof s.sn === "string" && typeof s.checked === "boolean"), "every Shona line sits next to its English");
  ok(new Set(SN.strings.map((s) => s.en)).size === SN.strings.length, "no English line appears twice in sn.json");
  const holes = (t) => (t.match(/\{[a-z]\}/g) || []).sort().join();
  ok(SN.strings.every((s) => !s.sn || holes(s.sn) === holes(s.en)), "Shona lines keep the same {n}/{x} places as the English");
  const D = I.compile(SN);
  ok(I.tr(D, " Medicine ") === " Mishonga ", "an exact line is swapped and keeps its spaces");
  ok(I.tr(D, "Running low: Oxytocin (4 left) - order more") === "Oxytocin yave shoma (4 yasara) - odha imwe", "a line with a name and a number is swapped");
  ok(I.tr(D, "Not in the file") === null, "text with no Shona line stays in English");
  const msgs = new Set();
  for (const f of replayFiles) for (const m of fs.readFileSync(path.join(replayDir, f), "utf8").matchAll(/"message":"([^"]*)"/g)) msgs.add(JSON.parse('"' + m[1] + '"'));
  const missing = [...msgs].filter((m) => I.tr(D, m) === null);
  ok(missing.length === 0, "every alarm message in the replays has a Shona line" + (missing.length ? " (missing: " + missing.slice(0, 3).join(" | ") + ")" : ""));
  const html = fs.readFileSync(path.join(ROOT, "index.html"), "utf8");
  ok(html.includes('src="js/i18n.js"') && html.includes('id="lang-btn"'), "the EN/SN switch is on the page");

  // isiNdebele: same format, its own file, hidden from the switch until checked
  const ND = JSON.parse(fs.readFileSync(path.join(ROOT, "i18n", "nd.json"), "utf8"));
  ok(Array.isArray(ND.strings) && /draft/i.test(ND.status) && typeof ND.show === "boolean", "nd.json holds the isiNdebele lines, marked as a draft, with a show switch");
  ok(ND.strings.every((s) => typeof s.en === "string" && typeof s.nd === "string" && typeof s.checked === "boolean"), "every isiNdebele line sits next to its English");
  ok(ND.strings.map((s) => s.en).join("\n") === SN.strings.map((s) => s.en).join("\n"), "nd.json has the same English lines as sn.json, in the same order");
  ok(ND.strings.every((s) => !s.nd || holes(s.nd) === holes(s.en)), "isiNdebele lines keep the same {n}/{x} places as the English");
  const DN = I.compile(ND, "nd");
  ok(I.tr(DN, " Medicine ") === " Imithi ", "an isiNdebele line is swapped and keeps its spaces");
  ok(I.tr(DN, "Running low: Oxytocin (4 left) - order more") === "Oxytocin isincane (4 esele) - oda eminye", "an isiNdebele line with a name and a number is swapped");
  const missingNd = [...msgs].filter((m) => I.tr(DN, m) === null);
  ok(missingNd.length === 0, "every alarm message in the replays has an isiNdebele line" + (missingNd.length ? " (missing: " + missingNd.slice(0, 3).join(" | ") + ")" : ""));
  ok(I.offered("en", false).join() === "en,sn" && I.offered("sn", false).join() === "en,sn", "ND is hidden from the switch until it is checked");
  ok(I.offered("nd", false).join() === "en,sn,nd" && I.offered("en", true).join() === "en,sn,nd", "ND shows with ?lang=nd, or once nd.json says show");
  ok(ND.show === true, "ND is in the switch for everyone");

  // switching in place: each text node keeps its English, fresh English wins
  const node = { nodeType: 3, data: "Medicine", parentNode: { nodeName: "DIV" } };
  I.dict = D; I.translateTree(node);
  ok(node.data === "Mishonga", "switching to Shona swaps the text in place");
  I.translateTree(node);
  ok(node.data === "Mishonga", "translating twice changes nothing (no loop)");
  node.data = "Power"; I.translateTree(node);
  ok(node.data === "Magetsi", "new English written by the dashboard is translated");
  I.dict = DN; I.translateTree(node);
  ok(node.data === "Ugesi", "switching Shona to isiNdebele starts from the English");
  I.dict = null; I.translateTree(node);
  ok(node.data === "Power", "switching back to English restores the English");
  const js = ["scene.js", "iso.js", "app.js", "satmap.js"].map((f) => fs.readFileSync(path.join(ROOT, "js", f), "utf8")).join("\n");
  const kept = { nodeType: 3, data: "ON", parentNode: { nodeName: "DIV", getAttribute: () => null, parentNode: { nodeName: "DIV", getAttribute: (a) => (a === "translate" ? "no" : null) } } };
  I.dict = D; I.translateTree(kept); I.dict = null;
  ok(kept.data === "ON", "text inside translate=no stays as it is");
  ok(/scene-labels[\s\S]{0,200}setAttribute\("translate", "no"\)/.test(js), "labels on the clinic drawing stay short (not translated), so they never spill over");
  ok(!/if \([\w.]+\.textContent !== /.test(js), "no code compares translated text with English (that made the page flicker)");
}

smoke().then(() => {
  verifyPage();
  bridgePage();
  shonaTests();
  console.log("Dashboard tests\n" + checks + " checks, " + fails + " failures");
  process.exit(fails ? 1 : 0);
}).catch((e) => { 
console.log("FAIL: " + e.stack); process.exit(1); });
