/*
 * Clinic Guardian - the Power screen scene, drawn over Mo's clinic render
 * (design/08-clinic-base-render.png, served as img/clinic-night.jpg).
 *
 * The picture is only the base art. Everything on top of it comes from the
 * guardian's status: which loads are on, cut or resting, where the power
 * comes from, the battery level and each machine's reading. A room goes dark
 * (an overlay drawn in code) when the clinic is off the grid and nothing in
 * that room that triage could cut is still on. Protected machines keep a soft
 * glow and a shield, and teal power lines run to them from the battery.
 *
 *   var h = CGScene.make(containerElement, { small: true });
 *   h.update(status, { cut: { sterilizer: true } });   // cut = flash red now
 *
 * Positions are pixels on the 1672 x 941 render.
 *
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";
  var NS = "http://www.w3.org/2000/svg";
  var W = 1672, H = 941;

  // rooms as outlines on the render (walls and floor seen from above)
  var ROOMS = [
    { id: "waiting", name: "Waiting area", tag: [300, 228], polys: [
      [[228, 190], [745, 205], [748, 240], [690, 400], [220, 362], [215, 300]],
      [[120, 370], [470, 398], [335, 592], [68, 548], [60, 430]]] },
    { id: "office", name: "Office", tag: [490, 428], polys: [
      [[470, 398], [790, 425], [760, 520], [735, 672], [665, 668], [335, 592]]] },
    { id: "incubator_room", name: "Incubator room", tag: [820, 452], polys: [
      [[800, 425], [1082, 448], [1062, 745], [735, 672], [760, 520]]] },
    { id: "oxygen_room", name: "Oxygen room", tag: [790, 240], polys: [
      [[772, 218], [990, 240], [988, 385], [940, 435], [775, 420]]] },
    { id: "ward", name: "Ward", tag: [1010, 262], polys: [
      [[992, 238], [1322, 262], [1345, 470], [985, 442]]] },
    { id: "cold_room", name: "Cold room", tag: [1112, 474], polys: [
      [[1095, 448], [1345, 468], [1398, 800], [1068, 742]]] }
  ];

  // machines: where they sit on the render, their room, and where the label goes
  var MACH = {
    incubator:       { x: 940, y: 585, top: 545, room: "incubator_room", label: "Incubator", dev: "incubator", lx: 940, ly: 668, dir: "down" },
    delivery_lights: { x: 960, y: 478, top: 470, room: "incubator_room", label: "Delivery lights", lx: 850, ly: 470, dir: "up" },
    oxygen:          { x: 880, y: 350, top: 318, room: "oxygen_room", label: "Oxygen", dev: "oxygen", lx: 880, ly: 312, dir: "up" },
    vaccine_fridge:  { x: 1232, y: 615, top: 530, room: "cold_room", label: "Vaccine fridge", dev: "vaccine_fridge", lx: 1232, ly: 690, dir: "down" },
    blood_fridge:    { x: 1075, y: 350, top: 290, room: "ward", label: "Blood fridge", dev: "blood_fridge", lx: 1075, ly: 412, dir: "down" },
    sterilizer:      { x: 690, y: 505, top: 480, room: "office", label: "Sterilizer", lx: 690, ly: 470, dir: "up" },
    office:          { x: 538, y: 545, top: 520, room: "office", label: "Office computer", lx: 520, ly: 598, dir: "down" },
    cooling:         { x: 1225, y: 285, top: 278, room: "ward", label: "Fans", lx: 1290, ly: 272, dir: "up" }
  };
  var SOLAR = { x: 1268, y: 236 };
  var BATT = { x: 1400, y: 302 };
  // battery to each protected machine (cubic curves over the roof and floors)
  var ROUTES = {
    incubator: "M1400 302C1360 430 1120 470 945 560",
    oxygen: "M1400 302C1250 220 1000 250 885 330",
    vaccine_fridge: "M1400 302C1420 420 1330 520 1236 585",
    blood_fridge: "M1400 302C1300 270 1160 280 1080 325"
  };

  function el(tag, attrs, parent) {
    var e = root.document.createElementNS(NS, tag);
    Object.keys(attrs || {}).forEach(function (k) { e.setAttribute(k, attrs[k]); });
    if (parent) parent.appendChild(e);
    return e;
  }
  function div(cls, parent, html) {
    var e = root.document.createElement("div");
    e.className = cls;
    if (html !== undefined) e.innerHTML = html;
    if (parent) parent.appendChild(e);
    return e;
  }
  function polyPts(p) { return p.map(function (q) { return q[0] + "," + q[1]; }).join(" "); }
  function pctX(x) { return (x / W * 100).toFixed(3) + "%"; }
  function pctY(y) { return (y / H * 100).toFixed(3) + "%"; }
  function setCls(e, cls, on) { if (e) e.classList.toggle(cls, !!on); }
  function setText(e, t) { if (e && e.__en !== t) { e.__en = t; e.textContent = t; } }

  var SHIELD = "M0 -13 -10 -9v6c0 6.5 4.3 11.6 10 13 5.7-1.4 10-6.5 10-13v-6z";

  function make(box, opts) {
    opts = opts || {};
    while (box.firstChild) box.removeChild(box.firstChild);
    box.classList.add("scene");
    var view = div("scene-view", box);
    var inner = div("scene-in", view);
    var img = root.document.createElement("img");
    img.src = opts.src || "img/clinic-night.jpg";
    img.alt = "";
    img.draggable = false;
    img.className = "scene-img";
    inner.appendChild(img);

    var svg = el("svg", { viewBox: "0 0 " + W + " " + H, "class": "scene-svg", "aria-hidden": "true" }, inner);
    var defs = el("defs", {}, svg);
    var rg = el("radialGradient", { id: "sc-glow" }, defs);
    el("stop", { offset: "0", "stop-color": "#2ee6b0", "stop-opacity": "0.55" }, rg);
    el("stop", { offset: "0.45", "stop-color": "#2ee6b0", "stop-opacity": "0.18" }, rg);
    el("stop", { offset: "1", "stop-color": "#2ee6b0", "stop-opacity": "0" }, rg);
    var f = el("filter", { id: "sc-blur", x: "-50%", y: "-50%", width: "200%", height: "200%" }, defs);
    el("feGaussianBlur", { stdDeviation: "4" }, f);

    var S = { box: box, view: view, inner: inner, rooms: {}, mach: {}, lines: {}, labels: {} };

    // darkening overlays, one per room
    var shade = el("g", { "class": "sc-shade" }, svg);
    ROOMS.forEach(function (r) {
      var g = el("g", { "class": "sc-room" }, shade);
      r.polys.forEach(function (p) { el("polygon", { points: polyPts(p) }, g); });
      S.rooms[r.id] = g;
    });

    // glows under the protected machines (drawn above the shade)
    var glows = el("g", {}, svg);
    Object.keys(MACH).forEach(function (id) {
      var m = MACH[id];
      S.mach[id] = { glow: el("ellipse", { cx: m.x, cy: m.y, rx: 120, ry: 95, fill: "url(#sc-glow)", "class": "sc-glow" }, glows) };
    });

    // power lines: solar to battery, battery to each protected machine
    var lines = el("g", { "class": "sc-lines" }, svg);
    function line(id, d) {
      var g = el("g", { "class": "sc-w" }, lines);
      el("path", { d: d, "class": "sc-wire" }, g);
      el("path", { d: d, "class": "sc-halo", filter: "url(#sc-blur)" }, g);
      el("path", { d: d, "class": "sc-flow" }, g);
      S.lines[id] = g;
    }
    line("solar", "M" + SOLAR.x + " " + SOLAR.y + "C1320 270 1360 290 " + BATT.x + " " + BATT.y);
    Object.keys(ROUTES).forEach(function (id) { line(id, ROUTES[id]); });

    // the battery and guardian box (not in the render, drawn here)
    var bg = el("g", { "class": "sc-batt", transform: "translate(" + BATT.x + " " + BATT.y + ")" }, svg);
    el("rect", { x: -26, y: -34, width: 52, height: 68, rx: 9, "class": "sc-batt-body" }, bg);
    el("rect", { x: -18, y: -26, width: 36, height: 52, rx: 4, "class": "sc-batt-bg" }, bg);
    S.battFill = el("rect", { x: -18, y: -26, width: 36, height: 52, rx: 4, "class": "sc-batt-fill" }, bg);
    el("rect", { x: -9, y: -40, width: 18, height: 6, rx: 2, "class": "sc-batt-body" }, bg);

    // shields over protected machines
    var shields = el("g", {}, svg);
    Object.keys(MACH).forEach(function (id) {
      var m = MACH[id];
      var g = el("g", { "class": "sc-shield", transform: "translate(" + m.x + " " + (m.top - 22) + ") scale(1.7)" }, shields);
      el("path", { d: SHIELD, "class": "sh-body" }, g);
      el("path", { d: "M0 -6v9M-4.5 -1.5h9", "class": "sh-plus" }, g);
      S.mach[id].shield = g;
    });

    // HTML labels, so they stay readable at any zoom
    var layer = div("scene-labels", inner);
    // the labels sit close together on the picture, so they stay in English:
    // longer Shona or isiNdebele words would spill over each other
    layer.setAttribute("translate", "no");
    ROOMS.forEach(function (r) {
      var t = div("sc-tag", layer);
      t.textContent = r.name;
      t.style.left = pctX(r.tag[0]); t.style.top = pctY(r.tag[1]);
    });
    Object.keys(MACH).forEach(function (id) {
      var m = MACH[id];
      var l = div("sc-lbl " + m.dir, layer);
      l.style.left = pctX(m.lx); l.style.top = pctY(m.ly);
      var name = div("sc-name", l); name.textContent = m.label;
      var val = div("sc-val", l);
      S.labels[id] = { el: l, val: val };
    });
    var solarL = div("sc-lbl src up", layer);
    solarL.style.left = pctX(SOLAR.x); solarL.style.top = pctY(178);
    div("sc-name", solarL).textContent = "Solar";
    S.solarVal = div("sc-val", solarL);
    var battL = div("sc-lbl src down batt", layer);
    battL.style.left = pctX(BATT.x); battL.style.top = pctY(BATT.y + 46);
    div("sc-name", battL).textContent = "Battery + Guardian";
    S.battVal = div("sc-val", battL);

    // zoom controls
    var ctl = div("scene-ctl", box,
      '<button type="button" data-z="in" aria-label="Zoom in">+</button>' +
      '<button type="button" data-z="out" aria-label="Zoom out">&minus;</button>' +
      '<button type="button" data-z="fit" aria-label="Fit the whole clinic">Fit</button>');
    div("scene-hint", box, "Pinch or use + to zoom, drag to look around");

    /* ---- pan and zoom: the view scrolls natively; zoom sets the inner width ---- */
    var Z = 1, ZMIN = 1, ZMAX = 4;
    function narrow() { return (view.clientWidth || box.clientWidth || 0) < 700; }
    function sizeView() {
      var cw = view.clientWidth || 1;
      var h = cw * H / W * (narrow() ? 1.75 : 1);
      var cap = (root.innerHeight || 800) * (narrow() ? 0.62 : 0.78);
      view.style.height = Math.round(Math.min(h, cap)) + "px";
    }
    function setZoom(z, cx, cy) {
      var cw = view.clientWidth || 1, ch = view.clientHeight || 1;
      z = Math.max(ZMIN, Math.min(ZMAX, z));
      if (cx === undefined) { cx = cw / 2; cy = ch / 2; }
      var fx = (view.scrollLeft + cx) / (cw * Z), fy = (view.scrollTop + cy) / (cw * Z * H / W);
      Z = z;
      inner.style.width = (Z * 100) + "%";
      var ih = cw * Z * H / W;
      inner.style.marginTop = ih < ch ? Math.round((ch - ih) / 2) + "px" : "0";
      view.scrollLeft = fx * cw * Z - cx;
      view.scrollTop = fy * ih - cy;
      box.classList.toggle("zoomed", Z > 1.01);
      // too small for every label: keep the protected and alarming ones, names only
      box.classList.toggle("tiny", cw * Z < 640);
      if (layer.style.setProperty) layer.style.setProperty("--z", Z.toFixed(2));
    }
    function focus(x, y) {
      var cw = view.clientWidth, ch = view.clientHeight;
      view.scrollLeft = x / W * cw * Z - cw / 2;
      view.scrollTop = y / H * cw * Z * H / W - ch / 2;
    }
    S.fit = function () {
      sizeView();
      if (narrow()) { setZoom(1.75); focus(1010, 470); }
      else setZoom(1);
    };
    ctl.addEventListener("click", function (e) {
      var b = e.target && e.target.closest ? e.target.closest("button") : null;
      if (!b) return;
      var k = b.getAttribute("data-z");
      if (k === "in") setZoom(Z * 1.4);
      else if (k === "out") setZoom(Z / 1.4);
      else { setZoom(1); view.scrollLeft = 0; view.scrollTop = 0; }
    });
    // ctrl/cmd + wheel or a trackpad pinch
    view.addEventListener("wheel", function (e) {
      if (!e.ctrlKey && !e.metaKey) return;
      e.preventDefault();
      var r = view.getBoundingClientRect();
      setZoom(Z * Math.exp(-e.deltaY * 0.0022), e.clientX - r.left, e.clientY - r.top);
    }, { passive: false });
    // two-finger pinch on phones (one finger scrolls natively)
    var pinch = null;
    function dist(t) { var dx = t[0].clientX - t[1].clientX, dy = t[0].clientY - t[1].clientY; return Math.sqrt(dx * dx + dy * dy); }
    view.addEventListener("touchstart", function (e) {
      if (e.touches.length === 2) {
        var r = view.getBoundingClientRect();
        pinch = { d: dist(e.touches), z: Z, cx: (e.touches[0].clientX + e.touches[1].clientX) / 2 - r.left, cy: (e.touches[0].clientY + e.touches[1].clientY) / 2 - r.top };
      }
    }, { passive: true });
    view.addEventListener("touchmove", function (e) {
      if (!pinch || e.touches.length !== 2) return;
      e.preventDefault();
      setZoom(pinch.z * dist(e.touches) / pinch.d, pinch.cx, pinch.cy);
    }, { passive: false });
    view.addEventListener("touchend", function (e) { if (e.touches.length < 2) pinch = null; }, { passive: true });
    // drag with a mouse when zoomed in
    var drag = null;
    view.addEventListener("mousedown", function (e) {
      if (e.button !== 0) return;
      drag = { x: e.clientX, y: e.clientY, l: view.scrollLeft, t: view.scrollTop };
      box.classList.add("dragging");
    });
    var on = root.addEventListener ? root.addEventListener.bind(root) : function () {};
    on("mousemove", function (e) {
      if (!drag) return;
      view.scrollLeft = drag.l - (e.clientX - drag.x);
      view.scrollTop = drag.t - (e.clientY - drag.y);
    });
    on("mouseup", function () { drag = null; box.classList.remove("dragging"); });
    var lastW = 0;
    on("resize", function () {
      var w = view.clientWidth;
      if (!w || Math.abs(w - lastW) < 2) return;
      lastW = w; S.fit();
    });
    S.ensureSized = function () {
      var w = view.clientWidth;
      if (w && Math.abs(w - lastW) >= 2) { lastW = w; S.fit(); }
    };

    /* ---- the status drives everything on top of the picture ---- */
    S.update = function (st, o) {
      o = o || {};
      S.ensureSized();
      var p = st.power || {}, onBattery = p.source === "battery";
      var gridLive = !!(p.grid_ok && p.grid_connected && p.source === "grid");
      var devs = {};
      (st.devices || []).forEach(function (d) { devs[d.id] = d; });
      var lit = {}, anyProt = false;
      (st.loads || []).forEach(function (l) {
        var m = MACH[l.id];
        if (!m) return;
        var prot = l.tier === "life-support" || l.tier === "cold-chain";
        if (l.on && !prot) lit[m.room] = true;
      });
      ROOMS.forEach(function (r) { setCls(S.rooms[r.id], "dark", !gridLive && !lit[r.id]); });

      (st.loads || []).forEach(function (l) {
        var m = MACH[l.id], h = S.mach[l.id], lb = S.labels[l.id];
        if (!m || !h || !lb) return;
        var protTier = l.tier === "life-support" || l.tier === "cold-chain";
        var prio = l.on && !gridLive && protTier;
        if (prio) anyProt = true;
        var cut = !l.on && o.cut && o.cut[l.id];
        setCls(h.glow, "show", prio);
        setCls(h.shield, "show", prio);
        if (S.lines[l.id]) {
          setCls(S.lines[l.id], "live", l.on && onBattery);
          setCls(S.lines[l.id], "coast", !l.on && l.coasting);
        }
        var dv = m.dev ? devs[m.dev] : null, bad = false, reading = "";
        if (dv) {
          if (dv.o2_purity !== undefined && dv.o2_purity !== null) { reading = Math.round(dv.o2_purity) + "% O₂"; bad = dv.o2_purity < dv.safe_lo; }
          else if (dv.temp_c !== null && dv.temp_c !== undefined) { reading = dv.temp_c.toFixed(1) + " °C"; bad = dv.temp_c < dv.safe_lo || dv.temp_c > dv.safe_hi; }
          if (dv.sensor_ok === false) { reading = "sensor fault"; bad = true; }
        }
        var state = l.on ? (prio ? "protected" : "on") : l.coasting ? "resting" : "cut";
        var fa = window.CGCore && st.alarms ? window.CGCore.fridgeAlert(st, l.id) : null;
        if (fa) { state = fa.warm ? "too warm" : "too cold"; bad = true; }
        setText(lb.val, reading ? reading + " · " + state : state.toUpperCase());
        setCls(lb.el, "prio", prio); setCls(lb.el, "bad", bad);
        setCls(lb.el, "cut", !l.on && !l.coasting); setCls(lb.el, "coast", !l.on && l.coasting);
        setCls(lb.el, "flash", cut);
        if (cut && S.rooms[m.room]) {
          var g = S.rooms[m.room];
          g.classList.remove("flash"); if (g.getBoundingClientRect) g.getBoundingClientRect(); g.classList.add("flash");
        }
      });
      var solarW = Math.round(p.solar_w || 0);
      setCls(S.lines.solar, "live", solarW > 1);
      setText(S.solarVal, solarW + " W");
      var soc = Math.max(0, Math.min(1, p.battery_soc || 0));
      S.battFill.setAttribute("height", (52 * soc).toFixed(1));
      S.battFill.setAttribute("y", (-26 + 52 * (1 - soc)).toFixed(1));
      S.battFill.setAttribute("class", "sc-batt-fill" + (soc < 0.25 ? " red" : soc < 0.5 ? " amber" : ""));
      setText(S.battVal, Math.round(soc * 100) + "% · " + (onBattery ? "supplying" : gridLive ? (soc < 0.999 ? "charging" : "standing by") : "-"));
      setCls(box, "off-grid", !gridLive);
      setCls(box, "protecting", anyProt);
    };
    S.fit();
    return S;
  }

  var api = { make: make, MACHINES: MACH, ROOMS: ROOMS, ROUTES: ROUTES, SIZE: [W, H] };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGScene = api;
})(this);
