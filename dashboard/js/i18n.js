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
 * Text with no line in the file stays in English. The switch changes the
 * language in place, with no reload, so a replay keeps playing.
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

  /* Each text node we change remembers its English, so the page can switch
     language in place (no reload) and switch back. When the dashboard writes
     fresh English into a node, that new English wins. */
  var orig = typeof WeakMap === "function" ? new WeakMap() : null;
  var files = {};   // lang -> the loaded json

  /* leave code alone, and anything inside translate="no" (the labels on the
     clinic drawing, where longer words would spill over each other) */
  function skip(t) {
    var p = t.parentNode && t.parentNode.nodeName;
    if (p === "SCRIPT" || p === "STYLE" || p === "CODE") return true;
    for (var e = t.parentNode; e && e.getAttribute; e = e.parentNode) {
      if (e.getAttribute("translate") === "no") return true;
    }
    return false;
  }
  function translateText(t) {
    if (skip(t)) return;
    var rec = orig && orig.get(t);
    var en = rec && rec.out === t.data ? rec.en : t.data;
    var s = api.dict ? tr(api.dict, en) : null;
    if (s === null) {
      if (rec) { if (t.data !== en) t.data = en; orig.delete(t); }
      return;
    }
    if (t.data !== s) t.data = s;
    if (orig) orig.set(t, { en: en, out: s });
  }
  function translateTree(node) {
    if (!node) return;
    if (node.nodeType === 3) { translateText(node); return; }
    var doc = node.ownerDocument || node;
    var w = doc.createTreeWalker(node, 4 /* text */, null), t, all = [];
    while ((t = w.nextNode())) all.push(t);
    all.forEach(translateText);
  }

  /* Translate what changed straight away, inside the observer, so the
     English never reaches the screen, even for text the animation loop
     writes every frame. Only the changed nodes are looked at. */
  var watching = false;
  function watch(doc) {
    if (watching || !root.MutationObserver) return;
    watching = true;
    new root.MutationObserver(function (recs) {
      if (!api.dict) return;
      recs.forEach(function (r) {
        if (r.type === "characterData") translateText(r.target);
        else for (var i = 0; i < r.addedNodes.length; i++) translateTree(r.addedNodes[i]);
      });
    }).observe(doc.body, { childList: true, subtree: true, characterData: true });
  }

  function load(lang) {
    if (files[lang]) return Promise.resolve(files[lang]);
    return root.fetch("i18n/" + lang + ".json", { cache: "no-cache" })
      .then(function (r) { if (!r.ok) throw new Error("no " + lang); return r.json(); })
      .then(function (d) { files[lang] = d; if (lang === "nd" && d && d.show === true) api.ndShown = true; return d; });
  }

  function apply(lang, dict) {
    var doc = root.document;
    api.lang = lang;
    api.dict = lang === "en" ? null : compile(dict, lang);
    doc.documentElement.lang = lang;
    if (api.dict) watch(doc);
    translateTree(doc.body);
    setButton(doc.getElementById("lang-btn"));
  }

  function setLang(lang) {
    try { root.localStorage.setItem(KEY, lang); } catch (e) { /* private mode */ }
    try {
      var u = new URL(root.location.href);
      u.searchParams.set("lang", lang);
      root.history.replaceState(root.history.state, "", u.href);
    } catch (e) { /* old browser */ }
    if (lang === "en") { apply("en", null); return Promise.resolve(); }
    return load(lang).then(function (d) { apply(lang, d); })
      .catch(function () { apply("en", null); });
  }

  function setButton(btn) {
    if (!btn) return;
    var list = offered(api.lang, api.ndShown);
    var next = list[(list.indexOf(api.lang) + 1) % list.length];
    btn.innerHTML = list.map(function (l) {
      return '<span class="' + (api.lang === l ? "on" : "") + '">' + l.toUpperCase() + "</span>";
    }).join("");
    btn.setAttribute("aria-label", "Language: " + NAMES[api.lang] + ". Switch to " + NAMES[next]);
    btn.onclick = function () { setLang(next); };
  }

  api.setLang = setLang;
  api.load = load;
  api.translateTree = translateTree;

  // in a browser: read the choice, load its file, switch the page
  if (root.document && root.document.getElementById) {
    var go = function () {
      var want = wanted(), btn = root.document.getElementById("lang-btn");
      api.lang = "en";
      setButton(btn);
      if (!root.fetch) return;
      // ND joins the switch once its file says show
      load("nd").then(function () { setButton(btn); }).catch(function () { /* stays hidden */ });
      if (want !== "en") setLang(want);
    };
    if (root.document.readyState === "loading") root.document.addEventListener("DOMContentLoaded", go);
    else go();
  }

  root.CGI18n = api;
  if (typeof module !== "undefined" && module.exports) module.exports = api;
})(typeof window !== "undefined" ? window : this);
