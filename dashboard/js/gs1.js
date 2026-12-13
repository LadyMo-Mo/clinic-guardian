/*
 * Clinic Guardian - reading a medicine pack's GS1 DataMatrix and checking it,
 * in the browser. The same rules as src/cg_gs1.c and src/cg_verifier.c (the
 * tests run both on the same scans).
 *
 * parse(scan)  -> { ok, gtin, exp "YYYY-MM-DD", lot, serial, err }
 *   scan is what a scanner hands over: "]d2", the AIs, and the 0x1D (GS)
 *   separator after a variable-length field. "<GS>" typed in its place and
 *   the bracketed form "(01)...(17)...(10)...(21)..." are accepted too.
 * raw(pack)    -> the element string a DataMatrix holds (with 0x1D)
 * chain(vs, p, today) -> asks each verifier in order; the first that can
 *   answer decides. localList(text) is the list in data/medicine-list.txt;
 *   regulator(name) is the slot for a regulator API (MCAZ in Zimbabwe),
 *   which is not connected and says so - it never answers "OK".
 *
 * Everything on the list is SIMULATED.
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";
  var GS = "\x1d";
  /* AI: [fixed length or 0, max length, digits only] - GS1 General Specifications */
  var AIS = { "01": [14, 14, 1], "11": [6, 6, 1], "15": [6, 6, 1], "17": [6, 6, 1], "10": [0, 20, 0], "21": [0, 20, 0],
              "22": [0, 20, 0], "30": [0, 8, 1], "240": [0, 30, 0], "241": [0, 30, 0],
              "710": [0, 20, 0], "711": [0, 20, 0], "712": [0, 20, 0], "713": [0, 20, 0], "714": [0, 20, 0] };
  var CODES = ["01", "11", "15", "17", "10", "21", "22", "30", "240", "241", "710", "711", "712", "713", "714"];

  function dim(y, m) { return [31, (y % 4 === 0 && y % 100 !== 0) || y % 400 === 0 ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31][m - 1]; }
  function pad(n) { return (n < 10 ? "0" : "") + n; }
  function gs1Char(c) { var x = c.charCodeAt(0); return x >= 0x21 && x <= 0x7a && "#$@[\\]^`".indexOf(c) < 0; }

  function checkDigit(d13) {
    var s = 0;
    for (var i = 0; i < 13; i++) s += (+d13.charAt(12 - i)) * (i % 2 === 0 ? 3 : 1);
    return (10 - s % 10) % 10;
  }
  function gtinValid(g) { return /^\d{14}$/.test(g || "") && checkDigit(g) === +g.charAt(13); }

  function findAI(s) {
    for (var i = 0; i < CODES.length; i++) if (s.indexOf(CODES[i]) === 0) return CODES[i];
    return null;
  }

  function store(out, seen, ai, v) {
    var d = AIS[ai];
    if (!v.length) return "AI " + ai + " has no data";
    if ((d[0] && v.length !== d[0]) || v.length > d[1]) return "AI " + ai + " has the wrong length";
    if (d[2] && !/^\d+$/.test(v)) return "AI " + ai + " must be digits";
    for (var i = 0; i < v.length; i++) if (!gs1Char(v.charAt(i))) return "a character outside the GS1 character set";
    if (ai === "01" || ai === "17" || ai === "10" || ai === "21") {
      if (seen[ai]) return "AI " + ai + " appears twice";
      seen[ai] = 1;
    }
    if (ai === "01") out.gtin = v;
    else if (ai === "10") out.lot = v;
    else if (ai === "21") out.serial = v;
    else if (ai === "17") {
      var y = 2000 + +v.slice(0, 2), m = +v.slice(2, 4), dd = +v.slice(4, 6);
      if (m < 1 || m > 12) return "the expiry date has no such month";
      if (dd > dim(y, m)) return "the expiry date has no such day";
      if (dd === 0) dd = dim(y, m); /* GS1: day 00 = last day of the month */
      out.exp = y + "-" + pad(m) + "-" + pad(dd);
    }
    return null;
  }

  function finish(out, seen) {
    var need = [["01", "no product number (AI 01)"], ["17", "no expiry date (AI 17)"], ["10", "no batch number (AI 10)"], ["21", "no serial number (AI 21)"]];
    for (var i = 0; i < need.length; i++) if (!seen[need[i][0]]) { out.err = need[i][1]; return out; }
    out.ok = true;
    return out;
  }

  function parse(scan) {
    var out = { ok: false, gtin: "", exp: "", lot: "", serial: "", err: "" }, seen = {}, e;
    var s = String(scan == null ? "" : scan).replace(/[\r\n]+$/, "");
    if (!s) { out.err = "the scan is empty"; return out; }
    if (/^\](d2|C1|Q3)/.test(s)) s = s.slice(3);
    else if (s.charAt(0) === "]") { out.err = "not a GS1 code (another barcode type)"; return out; }
    if (s.charAt(0) === "(") {
      var re = /\((\d{2,4})\)([^(]*)/g, m, pos = 0;
      while ((m = re.exec(s))) {
        if (m.index !== pos) { out.err = "expected ( before an AI"; return out; }
        if (!AIS[m[1]]) { out.err = "an AI this reader does not know"; return out; }
        if ((e = store(out, seen, m[1], m[2]))) { out.err = e; return out; }
        pos = re.lastIndex;
      }
      if (pos !== s.length) { out.err = "an AI bracket is not closed"; return out; }
      return finish(out, seen);
    }
    s = s.replace(/<GS>|\{GS\}/g, GS);
    var i = s.charAt(0) === GS ? 1 : 0;
    while (i < s.length) {
      var ai = findAI(s.slice(i));
      if (!ai) { out.err = "an AI this reader does not know"; return out; }
      var d = AIS[ai], start = i + ai.length, end;
      if (d[0]) {
        end = start + d[0];
        if (end > s.length) { out.err = "AI " + ai + " is cut short"; return out; }
      } else {
        end = s.indexOf(GS, start);
        if (end < 0) end = s.length;
      }
      if ((e = store(out, seen, ai, s.slice(start, end)))) { out.err = e; return out; }
      i = end;
      if (s.charAt(i) === GS) i++;
    }
    return finish(out, seen);
  }

  function raw(p) {
    return "01" + p.gtin + "17" + p.exp.slice(2, 4) + p.exp.slice(5, 7) + p.exp.slice(8, 10) + "10" + p.lot + GS + "21" + p.serial;
  }
  function printable(s) { return String(s).split(GS).join("<GS>"); }

  var TEXT = {
    OK: "registered product, batch not recalled",
    BAD_CHECK_DIGIT: "the product number is not valid",
    UNKNOWN_PRODUCT: "not a registered product on the list",
    EXPIRED: "past its expiry date",
    RECALLED: "this batch has been recalled",
    SERIAL_UNKNOWN: "this serial number was never issued",
    SERIAL_USED: "this serial number was already dispensed - the code may be copied",
    UNAVAILABLE: "could not be checked"
  };

  function readList(text) {
    var l = { version: "", products: [], recalls: [], issued: [], used: [] };
    String(text || "").split(/\r?\n/).forEach(function (line) {
      if (!line || line.charAt(0) === "#") return;
      var f = line.split("|");
      if (f[0] === "VERSION") l.version = f[1];
      else if (f[0] === "PRODUCT" && f.length === 4) l.products.push({ gtin: f[1], name: f[2], reg: f[3] });
      else if (f[0] === "RECALL" && f.length === 4) l.recalls.push({ gtin: f[1], lot: f[2], reason: f[3] });
      else if (f[0] === "SERIAL" && f.length === 3) l.issued.push({ gtin: f[1], serial: f[2] });
    });
    return l;
  }

  function localList(text) {
    var l = readList(text);
    return {
      name: "local list", list: l,
      check: function (p, today) {
        var r = { verdict: "OK", product: "", detail: "" };
        var say = function (v, d) { r.verdict = v; r.detail = d || TEXT[v]; return r; };
        if (!gtinValid(p.gtin)) return say("BAD_CHECK_DIGIT");
        var prod = l.products.filter(function (x) { return x.gtin === p.gtin; })[0];
        if (!prod) return say("UNKNOWN_PRODUCT");
        r.product = prod.name;
        var rec = l.recalls.filter(function (x) { return x.gtin === p.gtin && x.lot === p.lot; })[0];
        if (rec) return say("RECALLED", "batch " + p.lot + " recalled: " + rec.reason);
        if (today && p.exp < today) return say("EXPIRED");
        if (l.used.some(function (x) { return x.gtin === p.gtin && x.serial === p.serial; })) return say("SERIAL_USED");
        if (l.issued.length && !l.issued.some(function (x) { return x.gtin === p.gtin && x.serial === p.serial; })) return say("SERIAL_UNKNOWN");
        return say("OK", "registered (" + prod.reg + "), batch " + p.lot + " not recalled");
      },
      dispensed: function (p) { l.used.push({ gtin: p.gtin, serial: p.serial }); }
    };
  }

  function regulator(name) {
    return { name: name, check: function () { return { verdict: "UNAVAILABLE", product: "", detail: "not connected - no regulator API is wired up yet" }; } };
  }

  function chain(vs, p, today) {
    var skipped = [];
    for (var i = 0; i < vs.length; i++) {
      var r = vs[i].check(p, today);
      if (r.verdict !== "UNAVAILABLE") { r.source = vs[i].name; r.skipped = skipped; return r; }
      skipped.push(vs[i].name);
    }
    return { verdict: "UNAVAILABLE", product: "", detail: "no verifier could answer", source: "none", skipped: skipped };
  }

  var api = { GS: GS, parse: parse, raw: raw, printable: printable, gtinValid: gtinValid, checkDigit: checkDigit,
              readList: readList, localList: localList, regulator: regulator, chain: chain, TEXT: TEXT };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGGS1 = api;
})(this);
