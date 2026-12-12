/*
 * Clinic Guardian - check a sealed ledger in the browser (no libraries).
 *
 * Each ledger line is  SEQ|UTC|SIM_MIN|KIND|SOURCE|MESSAGE|PREV|MAC  with
 * MAC = HMAC-SHA256(key, "SEQ|UTC|SIM_MIN|KIND|SOURCE|MESSAGE|PREV") and PREV
 * the MAC of the line before (64 zeros for the first). This is the same
 * check as tools/cg_verify.c, written again in plain JavaScript so a phone
 * that scans the QR code can re-check the whole record itself.
 *
 * Also reads the hourly READING lines back into numbers for the chart.
 *
 * Shared by the browser (window.CGSeal) and the tests (node: require()).
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  var K = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
  ];

  function utf8(str) {
    var out = [], i, c;
    for (i = 0; i < str.length; i++) {
      c = str.charCodeAt(i);
      if (c >= 0xd800 && c <= 0xdbff && i + 1 < str.length) {
        c = 0x10000 + ((c - 0xd800) << 10) + (str.charCodeAt(++i) - 0xdc00);
      }
      if (c < 0x80) out.push(c);
      else if (c < 0x800) out.push(0xc0 | (c >> 6), 0x80 | (c & 63));
      else if (c < 0x10000) out.push(0xe0 | (c >> 12), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
      else out.push(0xf0 | (c >> 18), 0x80 | ((c >> 12) & 63), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
    }
    return out;
  }

  /* SHA-256 of a byte array -> byte array */
  function sha256(bytes) {
    var H = [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19];
    var len = bytes.length, bitLenHi = Math.floor(len / 0x20000000), bitLenLo = (len * 8) >>> 0;
    var msg = bytes.slice();
    msg.push(0x80);
    while (msg.length % 64 !== 56) msg.push(0);
    msg.push((bitLenHi >>> 24) & 255, (bitLenHi >>> 16) & 255, (bitLenHi >>> 8) & 255, bitLenHi & 255,
             (bitLenLo >>> 24) & 255, (bitLenLo >>> 16) & 255, (bitLenLo >>> 8) & 255, bitLenLo & 255);
    var W = new Array(64), off, i, a, b, c, d, e, f, g, h, t1, t2, s0, s1;
    for (off = 0; off < msg.length; off += 64) {
      for (i = 0; i < 16; i++)
        W[i] = (msg[off + 4 * i] << 24) | (msg[off + 4 * i + 1] << 16) | (msg[off + 4 * i + 2] << 8) | msg[off + 4 * i + 3];
      for (i = 16; i < 64; i++) {
        s0 = ((W[i - 15] >>> 7) | (W[i - 15] << 25)) ^ ((W[i - 15] >>> 18) | (W[i - 15] << 14)) ^ (W[i - 15] >>> 3);
        s1 = ((W[i - 2] >>> 17) | (W[i - 2] << 15)) ^ ((W[i - 2] >>> 19) | (W[i - 2] << 13)) ^ (W[i - 2] >>> 10);
        W[i] = (W[i - 16] + s0 + W[i - 7] + s1) | 0;
      }
      a = H[0]; b = H[1]; c = H[2]; d = H[3]; e = H[4]; f = H[5]; g = H[6]; h = H[7];
      for (i = 0; i < 64; i++) {
        s1 = ((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7));
        t1 = (h + s1 + ((e & f) ^ (~e & g)) + K[i] + W[i]) | 0;
        s0 = ((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10));
        t2 = (s0 + ((a & b) ^ (a & c) ^ (b & c))) | 0;
        h = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
      }
      H[0] = (H[0] + a) | 0; H[1] = (H[1] + b) | 0; H[2] = (H[2] + c) | 0; H[3] = (H[3] + d) | 0;
      H[4] = (H[4] + e) | 0; H[5] = (H[5] + f) | 0; H[6] = (H[6] + g) | 0; H[7] = (H[7] + h) | 0;
    }
    var out = [];
    for (i = 0; i < 8; i++) out.push((H[i] >>> 24) & 255, (H[i] >>> 16) & 255, (H[i] >>> 8) & 255, H[i] & 255);
    return out;
  }

  function hex(bytes) {
    var s = "", i;
    for (i = 0; i < bytes.length; i++) s += (bytes[i] < 16 ? "0" : "") + bytes[i].toString(16);
    return s;
  }

  /* HMAC-SHA256 with a prepared key (see hmacKey) */
  function hmacKey(keyStr) {
    var key = utf8(keyStr);
    if (key.length > 64) key = sha256(key);
    while (key.length < 64) key.push(0);
    return {
      ipad: key.map(function (b) { return b ^ 0x36; }),
      opad: key.map(function (b) { return b ^ 0x5c; })
    };
  }
  function hmac(k, msgStr) {
    var inner = sha256(k.ipad.concat(utf8(msgStr)));
    return hex(sha256(k.opad.concat(inner)));
  }

  var ZERO = "0000000000000000000000000000000000000000000000000000000000000000";

  /* Check every line. Returns {ok, entries, head, bad_line, reason}. */
  function verifyLedger(lines, keyStr) {
    var k = hmacKey(keyStr), prev = ZERO, i, parts, body, mac, expectSeq;
    for (i = 0; i < lines.length; i++) {
      parts = String(lines[i]).split("|");
      if (parts.length !== 8)
        return { ok: false, entries: i, head: prev, bad_line: i + 1, reason: "line " + (i + 1) + " is not a ledger entry" };
      expectSeq = i + 1;
      if (parseInt(parts[0], 10) !== expectSeq)
        return { ok: false, entries: i, head: prev, bad_line: i + 1, reason: "line " + (i + 1) + " is out of order or a line is missing" };
      if (parts[6] !== prev)
        return { ok: false, entries: i, head: prev, bad_line: i + 1, reason: "line " + (i + 1) + " does not link to the line before it" };
      body = parts.slice(0, 7).join("|");
      mac = hmac(k, body);
      if (mac !== parts[7])
        return { ok: false, entries: i, head: prev, bad_line: i + 1, reason: "line " + (i + 1) + " was changed after it was sealed" };
      prev = mac;
    }
    return { ok: true, entries: lines.length, head: prev, bad_line: 0, reason: "" };
  }

  function num(s) {
    if (s === undefined || s === "--") return null;
    var v = parseFloat(s);
    return isNaN(v) ? null : v;
  }

  /* The cold chain record: hourly readings and the fridge's alarms. */
  function readRecord(P) {
    var readings = [], events = [], lo = P.fridge.safe_lo, hi = P.fridge.safe_hi;
    P.ledger.forEach(function (line) {
      var p = String(line).split("|"), minute = parseInt(p[2], 10);
      if (p[3] === "READING") {
        var kv = {};
        p[5].split(" ").forEach(function (x) { var q = x.split("="); kv[q[0]] = q[1]; });
        readings.push({ minute: minute, temp: num(kv.vaccine_fridge), low: num(kv.vaccine_low),
                        high: num(kv.vaccine_high), grid: kv.grid === "on" });
      } else if (p[4] === P.fridge.id || (p[3] === "SCENARIO" && /fridge/i.test(p[5]))) {
        events.push({ minute: minute, kind: p[3], source: p[4], text: p[5] });
      }
    });
    var inRange = readings.filter(function (r) {
      return r.low !== null && r.high !== null && r.low >= lo && r.high <= hi;
    }).length;
    // minutes outside the safe range, from the guardian's own CLEAR lines
    var outMin = 0, excursions = [];
    events.forEach(function (e, i) {
      var m = /^(TEMP_LOW|TEMP_HIGH) cleared after (\d+) min/.exec(e.text);
      if (e.kind === "CLEAR" && m) {
        outMin += parseInt(m[2], 10);
        var start = null, warned = null;
        for (var j = i - 1; j >= 0; j--) {
          if (!start && /^RAISE_/.test(events[j].kind) && events[j].text.indexOf(m[1]) === 0) start = events[j];
          if (start && /^RAISE_/.test(events[j].kind) && events[j].text.indexOf("TREND") === 0) { warned = events[j]; break; }
          if (start && events[j].kind === "SCENARIO") break;
        }
        excursions.push({ kind: m[1], minutes: parseInt(m[2], 10), cleared: e.minute,
                          left: start ? start.minute : e.minute - parseInt(m[2], 10),
                          warned: warned ? warned.minute : null });
      }
    });
    var temps = readings.filter(function (r) { return r.low !== null; });
    return {
      readings: readings, events: events, excursions: excursions,
      hoursInRange: inRange, hours: readings.length, minutesOut: outMin,
      minutesTotal: P.days * 1440,
      lowest: temps.length ? Math.min.apply(null, temps.map(function (r) { return r.low; })) : null,
      highest: temps.length ? Math.max.apply(null, temps.map(function (r) { return r.high; })) : null
    };
  }

  /* Calendar date and clock for a minute of the record. */
  var MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];
  function recordDate(P, minute, withYear) {
    var d = P.start_date.split("-").map(Number);
    var t = Date.UTC(d[0], d[1] - 1, d[2]) + ((P.start_of_day || 0) + minute) * 60000;
    var x = new Date(t);
    return x.getUTCDate() + " " + MONTHS[x.getUTCMonth()] + (withYear ? " " + x.getUTCFullYear() : "");
  }
  /* "2026-12-12" -> "12 Dec 2026" */
  function niceDate(iso) {
    var d = String(iso || "").split("-").map(Number);
    return d.length === 3 && d[1] ? d[2] + " " + MONTHS[d[1] - 1] + " " + d[0] : String(iso || "");
  }
  function recordClock(P, minute) {
    var m = ((P.start_of_day || 0) + minute) % 1440;
    var h = Math.floor(m / 60), mm = m % 60;
    return (h < 10 ? "0" : "") + h + ":" + (mm < 10 ? "0" : "") + mm;
  }

  var api = { sha256: function (s) { return hex(sha256(utf8(s))); }, hmacKey: hmacKey, hmac: hmac,
              verifyLedger: verifyLedger, readRecord: readRecord, recordDate: recordDate, recordClock: recordClock, niceDate: niceDate };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGSeal = api;
})(this);
