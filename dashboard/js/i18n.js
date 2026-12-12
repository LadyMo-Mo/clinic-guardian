/* Clinic Guardian - English / Shona switch.
 *
 * All the Shona lives in one file, i18n/sn.json, with the English next to
 * each line, so a Shona speaker can check and correct it without touching
 * the code. The Shona there is a DRAFT until it is checked.
 *
 * How it works: the dashboard is written in English. With Shona switched on,
 * every piece of text on the page that matches an English line in sn.json is
 * swapped for its Shona line, and again each time the page changes. Lines
 * with {n}, {m} or {x} match text with numbers or names in those places
 * ({x} and {y} are names or dates, other letters are numbers).
 * Text with no Shona line stays in English.
 *
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  var KEY = "cg-lang";

  function esc(s) { return s.replace(/[.*+?^$()|[\]\\]/g, "\\$&"); }

  /* {"strings":[{en,sn}]} -> {exact: {en: sn}, pats: [{re, names, sn}]} */
  function compile(data) {
    var exact = {}, pats = [];
    ((data && data.strings) || []).forEach(function (s) {
      if (!s || !s.en || !s.sn) return;
      if (!/\{[a-z]\}/.test(s.en)) { exact[s.en] = s.sn; return; }
      var names = [];
      var src = s.en.split(/(\{[a-z]\})/).map(function (part) {
        var m = /^\{([a-z])\}$/.exec(part);
        if (!m) return esc(part);
        names.push(m[1]);
        return m[1] === "x" || m[1] === "y" ? "(.+?)" : "(-?[\\d.,]+)";
      }).join("");
      pats.push({ re: new RegExp("^" + src + "$"), names: names, sn: s.sn });
    });
    return { exact: exact, pats: pats };
  }

  /* one piece of text -> its Shona, or null; keeps the spaces round it */
  function tr(D, text) {
    var t = text.trim();
    if (!t) return null;
    var out = Object.prototype.hasOwnProperty.call(D.exact, t) ? D.exact[t] : null;
    if (out === null) {
      for (var i = 0; i < D.pats.length && out === null; i++) {
        var m = D.pats[i].re.exec(t);
        if (!m) continue;
        var vals = {};
        D.pats[i].names.forEach(function (n, k) { vals[n] = m[k + 1]; });
        out = D.pats[i].sn.replace(/\{([a-z])\}/g, function (_, n) { return vals[n] != null ? vals[n] : ""; });
      }
    }
    if (out === null || out === t) return null;
    var lead = text.match(/^\s*/)[0], tail = text.match(/\s*$/)[0];
    return lead + out + tail;
  }

  function wanted() {
    var q = /[?&]lang=(en|sn)\b/.exec(root.location ? root.location.search : "");
    if (q) return q[1];
    try { return root.localStorage.getItem(KEY) || "en"; } catch (e) { return "en"; }
  }

  var api = { compile: compile, tr: tr, lang: "en", dict: null };

  function translateTree(node) {
    if (!api.dict || !node) return;
    var doc = node.ownerDocument || node;
    var w = doc.createTreeWalker(node, 4 /* text */, null), t, todo = [];
    while ((t = w.nextNode())) {
      var p = t.parentNode && t.parentNode.nodeName;
      if (p === "SCRIPT" || p === "STYLE" || p === "CODE") continue;
      var s = tr(api.dict, t.data);
      if (s !== null) todo.push([t, s]);
    }
    todo.forEach(function (x) { x[0].data = x[1]; });
  }

  function start(dict) {
    api.dict = compile(dict);
    var doc = root.document;
    doc.documentElement.lang = "sn";
    translateTree(doc.body);
    var queued = false;
    new root.MutationObserver(function () {
      if (queued) return;
      queued = true;
      (root.requestAnimationFrame || setTimeout)(function () { queued = false; translateTree(doc.body); });
    }).observe(doc.body, { childList: true, subtree: true, characterData: true });
  }

  function setButton(btn) {
    if (!btn) return;
    btn.innerHTML = '<span class="' + (api.lang === "en" ? "on" : "") + '">EN</span><span class="' + (api.lang === "sn" ? "on" : "") + '">SN</span>';
    btn.setAttribute("aria-label", api.lang === "sn" ? "Language: Shona. Switch to English" : "Language: English. Switch to Shona");
    btn.onclick = function () {
      var next = api.lang === "sn" ? "en" : "sn";
      try { root.localStorage.setItem(KEY, next); } catch (e) { /* private mode */ }
      var u = new URL(root.location.href);
      u.searchParams.set("lang", next);
      root.location.href = u.href;
    };
  }

  // in a browser: read the choice, load sn.json, switch the page
  if (root.document && root.document.getElementById) {
    api.lang = wanted();
    var go = function () {
      setButton(root.document.getElementById("lang-btn"));
      if (api.lang !== "sn" || !root.fetch) return;
      root.fetch("i18n/sn.json", { cache: "no-cache" }).then(function (r) { return r.json(); })
        .then(start).catch(function () { api.lang = "en"; setButton(root.document.getElementById("lang-btn")); });
    };
    if (root.document.readyState === "loading") root.document.addEventListener("DOMContentLoaded", go);
    else go();
  }

  root.CGI18n = api;
  if (typeof module !== "undefined" && module.exports) module.exports = api;
})(typeof window !== "undefined" ? window : this);
