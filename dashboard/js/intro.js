/* Clinic Guardian - the opening (the first 20 seconds are the story).
 *
 * Guardian's two eyes open, the clinic appears at night, the grid fails,
 * the rooms go dark while the oxygen and the fridges stay lit, and Guardian
 * says how many life-critical machines it is protecting.
 *
 * Nothing in it is typed in by hand: the time the grid fails, which rooms go
 * dark and which machines stay powered all come from the recorded full-night
 * replay (SIMULATED), read with the same rules as the Power screen.
 *
 * It plays once per visit (sessionStorage), has a Skip button (and Esc), and
 * ?intro=1 plays it again, ?intro=0 never. With "reduce motion" switched on it
 * keeps the same steps without the zoom and the flicker.
 *
 *   CGIntro.plan(frames)            -> the story read from the replay (tested in node)
 *   CGIntro.maybePlay(frames, opts) -> shows it when it should (opts.force: always), returns true if it did
 *
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";
  var KEY = "cg-intro-seen";
  var W = 1672, H = 941;
  // when each step starts, in ms from the start
  var STEPS = [["eyes", 250], ["clinic", 3000], ["gridlost", 6000], ["dim", 7800], ["protect", 10800], ["out", 18600], ["done", 20000]];

  function protectedLoad(l) { return l.tier === "life-support" || l.tier === "cold-chain"; }

  /* The story, from the frames of a recorded night. machines and rooms are
     CGScene.MACHINES / CGScene.ROOMS (positions on the render). */
  function plan(frames, machines, rooms) {
    machines = machines || (root.CGScene && root.CGScene.MACHINES) || {};
    rooms = rooms || (root.CGScene && root.CGScene.ROOMS) || [];
    if (!frames || !frames.length) return null;
    var gi = -1;
    for (var i = 1; i < frames.length; i++) {
      var p = frames[i].power || {}, q = frames[i - 1].power || {};
      if (!p.grid_ok && q.grid_ok) { gi = i; break; }
    }
    if (gi < 0) return null;
    var before = frames[gi - 1], after = frames[gi];
    var lit = {}, prot = [];
    (after.loads || []).forEach(function (l) {
      var m = machines[l.id];
      if (!m) return;                       // the guardian itself is not a machine on the picture
      if (l.on && protectedLoad(l)) prot.push(l.id);
      else if (l.on) lit[m.room] = true;
    });
    var dark = rooms.filter(function (r) { return !lit[r.id]; }).map(function (r) { return r.id; });
    var cut = (after.loads || []).filter(function (l) {
      var b = (before.loads || []).filter(function (x) { return x.id === l.id; })[0];
      return b && b.on && !l.on;
    }).map(function (l) { return l.id; });
    return {
      clock: after.clock, minute: after.sim_minute, index: gi,
      clinic: (after.clinic && after.clinic.name) || "",
      protect: prot, count: prot.length, dark: dark, cut: cut,
      battery: Math.round(((after.power || {}).battery_soc || 0) * 100)
    };
  }

  function storage() {
    try { return root.sessionStorage || null; } catch (e) { return null; }
  }
  function seen() {
    var s = storage();
    try { return !!(s && s.getItem(KEY)); } catch (e) { return false; }
  }
  function markSeen() {
    var s = storage();
    try { if (s) s.setItem(KEY, "1"); } catch (e) { /* private mode: plays again next time, that's fine */ }
  }
  function wanted() {
    var q = "";
    try { q = new URLSearchParams(root.location.search).get("intro") || ""; } catch (e) { q = ""; }
    if (q === "0") return false;
    if (q === "1") return true;
    return !seen();
  }

  var NS = "http://www.w3.org/2000/svg";
  function svgEl(tag, attrs, parent) {
    var e = root.document.createElementNS(NS, tag);
    Object.keys(attrs).forEach(function (k) { e.setAttribute(k, attrs[k]); });
    if (parent) parent.appendChild(e);
    return e;
  }
  function pts(p) { return p.map(function (q) { return q[0] + "," + q[1]; }).join(" "); }

  var run = null;

  function build(box, P) {
    var machines = (root.CGScene && root.CGScene.MACHINES) || {};
    var rooms = (root.CGScene && root.CGScene.ROOMS) || [];
    var svg = root.document.getElementById("in-svg");
    if (svg && !svg.__built) {
      svg.__built = true;
      svg.setAttribute("viewBox", "0 0 " + W + " " + H);
      rooms.forEach(function (r) {
        var g = svgEl("g", { "class": "in-room" + (P.dark.indexOf(r.id) >= 0 ? " goes-dark" : " stays-lit") }, svg);
        r.polys.forEach(function (p) { svgEl("polygon", { points: pts(p) }, g); });
      });
      P.protect.forEach(function (id) {
        var m = machines[id];
        if (!m) return;
        var g = svgEl("g", { "class": "in-mach", transform: "translate(" + m.x + " " + m.y + ")" }, svg);
        svgEl("circle", { r: "120", "class": "in-halo" }, g);
        svgEl("circle", { r: "16", "class": "in-dot" }, g);
      });
    }
    var tags = root.document.getElementById("in-tags");
    if (tags && !tags.__built) {
      tags.__built = true;
      tags.innerHTML = P.protect.map(function (id) {
        var m = machines[id];
        return m ? '<span class="in-tag" style="left:' + (m.x / W * 100).toFixed(2) + "%;top:" + (m.y / H * 100).toFixed(2) + '%">' + m.label + "</span>" : "";
      }).join("");
    }
    var c1 = root.document.getElementById("in-cap1");
    if (c1) c1.textContent = P.clock + " - Grid power lost";
    var c2 = root.document.getElementById("in-cap2");
    if (c2) c2.textContent = "Guardian is protecting " + P.count + " life-critical machine" + (P.count === 1 ? "" : "s");
    var c3 = root.document.getElementById("in-foot");
    if (c3) c3.textContent = P.clinic + " (simulated) · all clinic data is SIMULATED";
  }

  /* keep the protected machines in view: the picture covers the screen, and
     the crop is centred on the machines Guardian keeps on */
  function fit(P) {
    var stage = root.document.getElementById("in-stage"), pic = root.document.getElementById("in-pic");
    if (!stage || !pic || !stage.clientWidth) return;
    var sw = stage.clientWidth, sh = stage.clientHeight;
    var machines = (root.CGScene && root.CGScene.MACHINES) || {};
    var xs = P.protect.map(function (id) { return machines[id] ? machines[id].x : W / 2; });
    var ys = P.protect.map(function (id) { return machines[id] ? machines[id].y : H / 2; });
    var fx = xs.length ? (Math.min.apply(null, xs) + Math.max.apply(null, xs)) / 2 : W / 2;
    var fy = ys.length ? (Math.min.apply(null, ys) + Math.max.apply(null, ys)) / 2 : H / 2;
    var s = Math.max(sw / W, sh / H);
    var pw = W * s, ph = H * s;
    var left = Math.min(0, Math.max(sw - pw, sw / 2 - fx * s));
    var top = Math.min(0, Math.max(sh - ph, sh / 2 - fy * s));
    pic.style.width = pw.toFixed(1) + "px";
    pic.style.height = ph.toFixed(1) + "px";
    pic.style.left = left.toFixed(1) + "px";
    pic.style.top = top.toFixed(1) + "px";
    pic.style.transformOrigin = (fx * s).toFixed(0) + "px " + (fy * s).toFixed(0) + "px";
  }

  function finish() {
    if (!run) return;
    var r = run;
    run = null;
    r.timers.forEach(function (t) { root.clearTimeout(t); });
    markSeen();
    r.box.classList.add("out");
    root.setTimeout(function () {
      r.box.hidden = true;
      r.box.classList.remove("on");
      root.document.body.classList.remove("intro-on");
      if (r.onDone) r.onDone();
    }, 450);
    if (r.keys && root.document.removeEventListener) root.document.removeEventListener("keydown", r.keys);
  }

  function maybePlay(frames, opts) {
    opts = opts || {};
    var box = root.document.getElementById("intro");
    if (!box || run || (!opts.force && !wanted())) return false;
    var P = plan(frames);
    if (!P) return false;
    build(box, P);
    STEPS.forEach(function (s) { box.classList.remove("s-" + s[0]); });
    box.classList.remove("out");
    box.hidden = false;
    box.classList.add("on");
    root.document.body.classList.add("intro-on");
    var reduce = false;
    try { reduce = root.matchMedia("(prefers-reduced-motion: reduce)").matches; } catch (e) { reduce = false; }
    if (reduce) box.classList.add("calm");
    run = { box: box, plan: P, timers: [], onDone: opts.onDone, step: "" };
    fit(P);
    var skip = root.document.getElementById("in-skip");
    if (skip && !skip.__wired) { skip.__wired = true; skip.addEventListener("click", function () { finish(); }); }
    run.keys = function (e) { if (e.key === "Escape") finish(); };
    root.document.addEventListener("keydown", run.keys);
    if (root.addEventListener && !box.__resize) { box.__resize = true; root.addEventListener("resize", function () { if (run) fit(run.plan); }); }
    STEPS.forEach(function (s) {
      run.timers.push(root.setTimeout(function () {
        if (!run) return;
        if (s[0] === "done") { finish(); return; }
        run.step = s[0];
        box.classList.add("s-" + s[0]);
        if (s[0] === "clinic") fit(P);
      }, s[1]));
    });
    return true;
  }

  var api = { plan: plan, maybePlay: maybePlay, skip: finish, STEPS: STEPS, KEY: KEY,
              state: function () { return run ? { step: run.step, plan: run.plan } : null; } };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGIntro = api;
})(this);
