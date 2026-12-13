/*
 * Clinic Guardian - Medicine Bridge (layer 4, step 6). SIMULATED.
 *
 * When the clinic runs short of a medicine, the guardian posts an anonymous
 * need: which medicine, how much, which clinic. No patient name, no patient
 * details, no prices. A donor (simulated) funds it; the clinic dispenses a
 * pack, scanning its GS1 code (product, lot, expiry, serial); and the four
 * steps are sealed in a short chain, each line carrying an HMAC-SHA256 of
 * itself and of the line before - the same method as the cold chain record.
 *
 * The proof card's QR code carries the record's fields and its last seal.
 * bridge.html rebuilds the four lines from the fields, re-computes every
 * seal on the phone, and compares the last one: change one field and the
 * check fails. No server needed.
 *
 * The demo key is published so anyone can re-check it (and so anyone could
 * re-seal a changed copy): it proves the method, not who made the record.
 *
 * Pure functions; used by the dashboard, bridge.html and the tests.
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  var DEMO_KEY = "clinic-guardian-medicine-bridge-demo-key (published, SIMULATED)";
  var DONOR = "a donor (simulated)";
  var STEPS = ["NEED", "FUNDED", "DISPENSED", "SEALED"];
  /* the only fields a record may have: nothing about a patient */
  var FIELDS = ["v", "id", "clinic", "date", "med", "gtin", "packs", "units", "unit", "donor", "lot", "exp", "serial", "t"];

  function seal() {
    if (root.CGSeal) return root.CGSeal;
    if (typeof require === "function") return require("./seal.js");
    return null;
  }

  function initials(name) {
    return String(name || "").split(/\s+/).filter(function (w) { return /^[A-Za-z]/.test(w); }).slice(0, 2)
      .map(function (w) { return w.charAt(0).toUpperCase(); }).join("") || "CG";
  }

  /* anonymous needs from tonight's stock: every medicine at or below its
     reorder level. practice: one more for the medicine with the lowest share,
     clearly marked, so the steps can be shown on a night with no shortage */
  function needs(st, practice) {
    if (!st || !st.medicine) return [];
    var date = (st.store && st.store.date) || "";
    var mk = function (m, why) {
      return { id: "MB-" + initials(st.clinic.name) + "-" + String(m.gtin || "").slice(-4) + "-" + date.replace(/-/g, "").slice(2),
               clinic: st.clinic.name, date: date, med: m.name, gtin: m.gtin, packs: 1, units: m.pack_size || 1, unit: m.unit || "units",
               stock: m.stock, reorder: m.reorder_at, why: why, practice: why === "practice" };
    };
    var out = st.medicine.filter(function (m) { return m.stock <= m.reorder_at; })
      .map(function (m) { return mk(m, m.stock === 0 ? "out" : "low"); });
    if (!out.length && practice) {
      var low = st.medicine.slice().sort(function (a, b) { return a.stock / (a.full_at || 1) - b.stock / (b.full_at || 1); })[0];
      if (low) out.push(mk(low, "practice"));
    }
    return out;
  }

  /* the pack the clinic dispenses: the batch that expires first and is
     still in date; the serial is made from the need, so it repeats */
  function pickPack(st, need) {
    var m = (st.medicine || []).filter(function (x) { return x.name === need.med; })[0];
    if (!m) return null;
    var lots = (m.lots || []).filter(function (l) { return l.qty > 0 && l.days_left > 0; })
      .sort(function (a, b) { return a.days_left - b.days_left; });
    if (!lots.length) return null;
    var S = seal();
    var serial = "MB" + parseInt(S.sha256(need.id).slice(0, 8), 16).toString().slice(-7);
    return { gtin: m.gtin, lot: lots[0].lot, exp: lots[0].expires, serial: serial };
  }

  /* GS1 element string (AI 01 GTIN, 17 expiry YYMMDD, 10 lot, 21 serial),
     as printed under a DataMatrix code */
  function gs1(pack) {
    if (!pack) return "";
    return "(01)" + pack.gtin + "(17)" + pack.exp.slice(2, 4) + pack.exp.slice(5, 7) + pack.exp.slice(8, 10) + "(10)" + pack.lot + "(21)" + pack.serial;
  }

  /* the record's lines, built only from its fields (one more line per step) */
  function lines(r) {
    var out = [];
    var t = r.t || [];
    if (t.length > 0) out.push("NEED|" + r.id + "|Anonymous need: " + r.packs + " pack (" + r.units + " " + r.unit + ") of " + r.med + " (GTIN " + r.gtin + ") at " + r.clinic + " (simulated), " + r.date + ". No patient details.");
    if (t.length > 1) out.push("FUNDED|" + r.id + "|Funded by " + r.donor + ". No prices recorded.");
    if (t.length > 2) out.push("DISPENSED|" + r.id + "|Dispensed one pack: GTIN " + r.gtin + " lot " + r.lot + " exp " + r.exp + " serial " + r.serial + " - product matches, in date.");
    if (t.length > 3) out.push("SEALED|" + r.id + "|Record closed by Clinic Guardian.");
    return out.map(function (l, i) { return (i + 1) + "|" + t[i] + "|" + l; });
  }

  /* chain the lines: MAC = HMAC(key, line + "|" + previous MAC) */
  function chain(r, key) {
    var S = seal(), k = S.hmacKey(key || DEMO_KEY), prev = new Array(65).join("0");
    return lines(r).map(function (l) {
      var mac = S.hmac(k, l + "|" + prev);
      var row = { line: l, prev: prev, mac: mac };
      prev = mac;
      return row;
    });
  }
  function head(r, key) { var c = chain(r, key); return c.length ? c[c.length - 1].mac : null; }

  /* what the record holds: only the allowed fields */
  function clean(r) {
    var o = {};
    FIELDS.forEach(function (f) { if (r[f] !== undefined) o[f] = r[f]; });
    return o;
  }

  /* one step forward; returns a new record (or the same one with .error) */
  function step(r, st, clock) {
    var n = (r.t || []).length;
    var out = clean(r);
    out.t = (r.t || []).slice();
    if (n >= 4) return out;
    if (n === 2) {
      var pack = pickPack(st, r);
      if (!pack) { out.error = "No pack of " + r.med + " in date to dispense"; return out; }
      if (pack.gtin !== r.gtin) { out.error = "The pack is not the product that was asked for"; return out; }
      out.lot = pack.lot; out.exp = pack.exp; out.serial = pack.serial;
    }
    if (n === 1) out.donor = DONOR;
    out.t.push(clock);
    return out;
  }
  function start(need, clock) {
    return { v: 1, id: need.id, clinic: need.clinic, date: need.date, med: need.med, gtin: need.gtin,
             packs: need.packs, units: need.units, unit: need.unit, t: [clock] };
  }
  function stage(r) { return STEPS[Math.max(0, Math.min(4, (r && r.t ? r.t.length : 0)) - 1)] || null; }

  /* ---- carry the record in a link (base64url JSON) ---- */
  function b64u(str) {
    var b = typeof Buffer !== "undefined" ? Buffer.from(str, "utf8").toString("base64")
      : root.btoa(unescape(encodeURIComponent(str)));
    return b.replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
  }
  function unb64u(s) {
    var b = String(s).replace(/-/g, "+").replace(/_/g, "/");
    while (b.length % 4) b += "=";
    return typeof Buffer !== "undefined" ? Buffer.from(b, "base64").toString("utf8")
      : decodeURIComponent(escape(root.atob(b)));
  }
  function link(r, base) {
    var q = "bridge.html?d=" + b64u(JSON.stringify(clean(r))) + "&h=" + head(r);
    return base ? new URL(q, base).href : q;
  }
  /* what bridge.html does: read the link, rebuild, re-check */
  function check(search) {
    var p = new URLSearchParams(search || "");
    var d = p.get("d"), h = p.get("h");
    if (!d || !h) return { ok: false, reason: "No record in this link. Open it from the QR code on a Medicine Bridge proof card." };
    var r;
    try { r = JSON.parse(unb64u(d)); } catch (e) { return { ok: false, reason: "The record in this link cannot be read." }; }
    var extra = Object.keys(r).filter(function (k) { return FIELDS.indexOf(k) < 0; });
    if (extra.length) return { ok: false, record: r, reason: "The record holds fields a Medicine Bridge record never has (" + extra.join(", ") + ")." };
    if (!r.t || r.t.length !== 4) return { ok: false, record: r, reason: "The record is not sealed yet." };
    var c = chain(r);
    var got = c[c.length - 1].mac;
    if (got !== String(h).toLowerCase()) return { ok: false, record: r, chain: c, reason: "The seal does not match - a field in this record has been changed." };
    return { ok: true, record: r, chain: c, head: got };
  }

  var api = { DEMO_KEY: DEMO_KEY, DONOR: DONOR, STEPS: STEPS, FIELDS: FIELDS, needs: needs, pickPack: pickPack, gs1: gs1,
              lines: lines, chain: chain, head: head, step: step, start: start, stage: stage, clean: clean,
              b64u: b64u, unb64u: unb64u, link: link, check: check };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  root.CGBridge = api;
})(typeof window !== "undefined" ? window : this);
