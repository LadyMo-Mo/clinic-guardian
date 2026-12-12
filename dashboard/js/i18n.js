/* Clinic Guardian - English / Shona / isiNdebele switch.
 *
 * Each language lives in one file, with the English next to each line:
 * i18n/sn.json (Shona) and i18n/nd.json (isiNdebele), so a speaker can check
 * and correct it without touching the code. Both are DRAFTS until checked.
 * isiNdebele stays out of the switch until nd.json says "show": true; until
 * then it opens only with ?lang=nd, for checking.
 *
 * How it works: the dashboard is written in English. With another language
 * switched on, every piece of text on the page that matches an English line
 * is swapped for its line in that language, and again each time the page
 * changes. Lines with {n}, {m} or {x} match text with numbers or names in
 * those places ({x} and {y} are names or dates, other letters are numbers).
 * Text with no line in the file stays in English.
 *
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  var KEY = "cg-lang";
  var NAMES = { en: "English", sn: "Shona", nd: "isiNdebele" };

  function esc(s) { return s.replace(/[.*+?^$()|[\]\\]/g, "\\$&"); }

  /* {"strings":[{en, sn|nd}]} -> {exact: {en: line}, pats: [{re, names, sn}]}
     lang picks the field: "sn" (the default) or "nd" */
  function compile(data, lang) {
    var exact = {}, pats = [], f = lang || "sn";
    ((data && data.strings) || []).forEach(function (s) {
      if (!s || !s.en || !s[f]) return;
      if (!/\{[a-z]\}/.test(s.en)) { exact[s.en] = s[f]; return; }
      var names = [];
      var src = s.en.split(/(\{[a-z]\})/).map(function (part) {
        var m = /^\{([a-z])\}$/.exec(part);
        if (!m) return esc(part);
        names.push(m[1]);
        return m[1] === "x" || m[1] === "y" ? "(.+?)" : "(-?[\\d.,]+)";
      }).join("");
      pats.push({ re: new RegExp("^" + src + "$"), names: names, sn: s[f] });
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
    var q = /[?&]lang=(en|sn|nd)\b/.exec(root.location ? root.location.search : "");
    if (q) return q[1];
    try { var v = root.localStorage.getItem(KEY); return NAMES[v] ? v : "en"; } catch (e) { return "en"; }
  }

  /* the languages the switch offers: ND only once nd.json says show, or
     while it is the one being looked at */
  function offered(lang, ndShown) {
    return ndShown || lang === "nd" ? ["en", "sn", "nd"] : ["en", "sn"];
  }

  var api = { compile: compile, tr: tr, offered: offered, lang: "en", dict: null, ndShown: false };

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
    api.dict = compile(dict, api.lang);
    if (api.lang === "nd" && dict && dict.show) api.ndShown = true;
    var doc = root.document;
    doc.documentElement.lang = api.lang;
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
    var list = offered(api.lang, api.ndShown);
    var next = list[(list.indexOf(api.lang) + 1) % list.length];
    btn.innerHTML = list.map(function (l) {
      return '<span class="' + (api.lang === l ? "on" : "") + '">' + l.toUpperCase() + "</span>";
    }).join("");
    btn.setAttribute("aria-label", "Language: " + NAMES[api.lang] + ". Switch to " + NAMES[next]);
    btn.onclick = function () {
      try { root.localStorage.setItem(KEY, next); } catch (e) { /* private mode */ }
      var u = new URL(root.location.href);
      u.searchParams.set("lang", next);
      root.location.href = u.href;
    };
  }

  // in a browser: read the choice, load its file, switch the page
  if (root.document && root.document.getElementById) {
    api.lang = wanted();
    var go = function () {
      var btn = root.document.getElementById("lang-btn");
      setButton(btn);
      if (!root.fetch) return;
      if (api.lang === "en" || api.lang === "sn") {
        // ND joins the switch only once its file says it has been checked
        root.fetch("i18n/nd.json", { cache: "no-cache" }).then(function (r) { return r.json(); })
          .then(function (d) { if (d && d.show === true) { api.ndShown = true; setButton(btn); } })
          .catch(function () { /* stays hidden */ });
      }
      if (api.lang === "en") return;
      root.fetch("i18n/" + api.lang + ".json", { cache: "no-cache" }).then(function (r) { return r.json(); })
        .then(function (d) { start(d); setButton(btn); })
        .catch(function () { api.lang = "en"; setButton(btn); });
    };
    if (root.document.readyState === "loading") root.document.addEventListener("DOMContentLoaded", go);
    else go();
  }

  root.CGI18n = api;
  if (typeof module !== "undefined" && module.exports) module.exports = api;
})(typeof window !== "undefined" ? window : this);
