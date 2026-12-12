/*
 * Clinic Guardian - the clinic drawn in 3D (isometric SVG), at night.
 *
 * Six rooms seen from above with the front walls cut away. Each machine is a
 * small box; the power lines run from the guardian cabinet along the floor.
 * Everything it shows comes from the guardian's status: which loads are on,
 * cut or resting, where the power comes from, and each fridge's reading.
 *
 *   var h = CGIso.make(svgElement, { compact: false });
 *   h.update(status, { cut: { sterilizer: true } });   // cut = flash red now
 *
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";
  var NS = "http://www.w3.org/2000/svg";
  var A = 38, B = 21, Z = 30, OX = 470, OY = 105;   // projection

  function P(x, y, z) { return [OX + (x - y) * A, OY + (x + y) * B - (z || 0) * Z]; }
  function pts(list) { return list.map(function (p) { var q = P(p[0], p[1], p[2]); return q[0].toFixed(1) + "," + q[1].toFixed(1); }).join(" "); }
  function path(list) { return "M" + list.map(function (p) { var q = P(p[0], p[1], p[2]); return q[0].toFixed(1) + " " + q[1].toFixed(1); }).join("L"); }
  function el(tag, attrs, parent) {
    var e = root.document.createElementNS(NS, tag);
    Object.keys(attrs || {}).forEach(function (k) { e.setAttribute(k, attrs[k]); });
    if (parent) parent.appendChild(e);
    return e;
  }

  var ROOMS = [
    { id: "delivery", name: "Delivery room", x: 0, y: 0, w: 4, d: 3.5 },
    { id: "oxygen", name: "Oxygen", x: 4, y: 0, w: 4, d: 3.5 },
    { id: "cold", name: "Cold room", x: 8, y: 0, w: 4, d: 3.5 },
    { id: "sterile", name: "Sterilizing", x: 0, y: 3.5, w: 4, d: 3.5 },
    { id: "office", name: "Office", x: 4, y: 3.5, w: 4, d: 3.5 },
    { id: "ward", name: "Ward", x: 8, y: 3.5, w: 4, d: 3.5 }
  ];
  // machines: floor position, box size (w along x, d along y, h up), room
  var MACH = {
    incubator:       { x: 1.4, y: 1.7, w: 1.2, d: 0.7, h: 0.75, room: "delivery", label: "Incubator", dev: "incubator" },
    delivery_lights: { x: 3.1, y: 1.0, w: 0.5, d: 0.5, h: 1.25, room: "delivery", label: "Delivery lights", lamp: true },
    oxygen:          { x: 6.0, y: 1.5, w: 0.8, d: 0.7, h: 1.05, room: "oxygen", label: "Oxygen", dev: "oxygen" },
    vaccine_fridge:  { x: 9.3, y: 1.1, w: 0.9, d: 0.7, h: 1.45, room: "cold", label: "Vaccine fridge", dev: "vaccine_fridge" },
    blood_fridge:    { x: 10.9, y: 1.1, w: 0.9, d: 0.7, h: 1.45, room: "cold", label: "Blood fridge", dev: "blood_fridge" },
    sterilizer:      { x: 2.0, y: 5.3, w: 1.0, d: 0.7, h: 0.8, room: "sterile", label: "Sterilizer" },
    office:          { x: 6.0, y: 5.3, w: 1.1, d: 0.6, h: 0.55, room: "office", label: "Office computer" },
    cooling:         { x: 10.0, y: 5.4, w: 0.6, d: 0.6, h: 0.95, room: "ward", label: "Fans" }
  };
  var CAB = { x: -1.6, y: 3.5 };          // guardian + battery cabinet
  var SOLAR = { x: -2.3, y: 0.6 };
  var POLE = { x: -2.6, y: 6.6 };

  function box(g, m, cls) {
    var x0 = m.x - m.w / 2, x1 = m.x + m.w / 2, y0 = m.y - m.d / 2, y1 = m.y + m.d / 2, h = m.h;
    var grp = el("g", { "class": "mach " + (cls || "") }, g);
    el("polygon", { points: pts([[x0, y1, 0], [x1, y1, 0], [x1, y1, h], [x0, y1, h]]), "class": "f-left" }, grp);
    el("polygon", { points: pts([[x1, y0, 0], [x1, y1, 0], [x1, y1, h], [x1, y0, h]]), "class": "f-right" }, grp);
    el("polygon", { points: pts([[x0, y0, h], [x1, y0, h], [x1, y1, h], [x0, y1, h]]), "class": "f-top" }, grp);
    return grp;
  }

  function wall(g, x0, y0, x1, y1, h, cls) {
    var t = 0.12, along = y0 === y1;
    var grp = el("g", { "class": "wall " + (cls || "") }, g);
    if (along) {   // runs along x; the +y face looks at us
      el("polygon", { points: pts([[x0, y0 + t, 0], [x1, y0 + t, 0], [x1, y0 + t, h], [x0, y0 + t, h]]), "class": "f-left" }, grp);
      el("polygon", { points: pts([[x0, y0 - t, h], [x1, y0 - t, h], [x1, y0 + t, h], [x0, y0 + t, h]]), "class": "f-top" }, grp);
    } else {       // runs along y; the +x face looks at us
      el("polygon", { points: pts([[x0 + t, y0, 0], [x0 + t, y1, 0], [x0 + t, y1, h], [x0 + t, y0, h]]), "class": "f-right" }, grp);
      el("polygon", { points: pts([[x0 - t, y0, h], [x0 + t, y0, h], [x0 + t, y1, h], [x0 - t, y1, h]]), "class": "f-top" }, grp);
    }
    return grp;
  }

  function shield(g, x, y, z) {
    var p = P(x, y, z);
    var s = el("g", { "class": "shield", transform: "translate(" + p[0].toFixed(1) + " " + p[1].toFixed(1) + ")" }, g);
    el("path", { d: "M0 -13 -10 -9v6c0 6.5 4.3 11.6 10 13 5.7-1.4 10-6.5 10-13v-6z", "class": "sh-body" }, s);
    el("path", { d: "M0 -6v9M-4.5 -1.5h9", "class": "sh-plus" }, s);
    return s;
  }

  function label(g, x, y, z, text, cls) {
    var p = P(x, y, z);
    var t = el("text", { x: p[0].toFixed(1), y: p[1].toFixed(1), "class": "iso-label " + (cls || ""), "text-anchor": "middle" }, g);
    t.textContent = text;
    return t;
  }

  function make(svg, opts) {
    opts = opts || {};
    while (svg.firstChild) svg.removeChild(svg.firstChild);
    var defs = el("defs", {}, svg);
    var f = el("filter", { id: svg.id + "-glow", x: "-50%", y: "-50%", width: "200%", height: "200%" }, defs);
    el("feGaussianBlur", { stdDeviation: "3.2", result: "b" }, f);
    var mg = el("feMerge", {}, f);
    el("feMergeNode", { "in": "b" }, mg);
    el("feMergeNode", { "in": "SourceGraphic" }, mg);
    var glow = "url(#" + svg.id + "-glow)";
    var rg = el("radialGradient", { id: svg.id + "-pool" }, defs);
    el("stop", { offset: "0", "stop-color": "#2ee6b0", "stop-opacity": "0.32" }, rg);
    el("stop", { offset: "1", "stop-color": "#2ee6b0", "stop-opacity": "0" }, rg);
    var rw = el("radialGradient", { id: svg.id + "-warm" }, defs);
    el("stop", { offset: "0", "stop-color": "#ffd89a", "stop-opacity": "0.28" }, rw);
    el("stop", { offset: "1", "stop-color": "#ffd89a", "stop-opacity": "0" }, rw);

    var H = { svg: svg, rooms: {}, mach: {}, wires: {}, temps: {}, pools: {} };
    var ground = el("g", { "class": "ground" }, svg);
    el("polygon", { points: pts([[-4.2, -1.2, 0], [13.4, -1.2, 0], [13.4, 8.4, 0], [-4.2, 8.4, 0]]), "class": "lawn" }, ground);
    // slab
    el("polygon", { points: pts([[0, 7, 0], [12, 7, 0], [12, 7, -0.35], [0, 7, -0.35]]), "class": "slab-l" }, ground);
    el("polygon", { points: pts([[12, 0, 0], [12, 7, 0], [12, 7, -0.35], [12, 0, -0.35]]), "class": "slab-r" }, ground);

    var floors = el("g", {}, svg);
    ROOMS.forEach(function (r) {
      var fl = el("polygon", { points: pts([[r.x, r.y, 0], [r.x + r.w, r.y, 0], [r.x + r.w, r.y + r.d, 0], [r.x, r.y + r.d, 0]]), "class": "floor" }, floors);
      var c = P(r.x + r.w / 2, r.y + r.d / 2, 0);
      var pool = el("ellipse", { cx: c[0].toFixed(1), cy: c[1].toFixed(1), rx: (A * 3.6).toFixed(0), ry: (B * 3.6).toFixed(0), fill: "url(#" + svg.id + "-warm)", "class": "pool warm" }, floors);
      H.rooms[r.id] = { floor: fl, pool: pool };
    });
    // back walls (tall) and the cut-away front and inner walls (low)
    var walls = el("g", {}, svg);
    wall(walls, 0, 0, 12, 0, 1.75, "back");
    wall(walls, 0, 0, 0, 7, 1.75, "back");
    // the window strip on the back wall
    [1, 5, 9].forEach(function (x) {
      el("polygon", { points: pts([[x, 0.13, 0.85], [x + 2, 0.13, 0.85], [x + 2, 0.13, 1.35], [x, 0.13, 1.35]]), "class": "window" }, walls);
    });
    // solar panel (on its stand) and the grid pole
    var src = el("g", {}, svg);
    el("polygon", { points: pts([[SOLAR.x - 1, SOLAR.y - 0.6, 0.5], [SOLAR.x + 0.9, SOLAR.y - 0.6, 0.5], [SOLAR.x + 0.9, SOLAR.y + 0.6, 1.1], [SOLAR.x - 1, SOLAR.y + 0.6, 1.1]]), "class": "solar" }, src);
    el("line", { x1: P(SOLAR.x, SOLAR.y, 0)[0], y1: P(SOLAR.x, SOLAR.y, 0)[1], x2: P(SOLAR.x, SOLAR.y, 0.8)[0], y2: P(SOLAR.x, SOLAR.y, 0.8)[1], "class": "pole" }, src);
    var pb = P(POLE.x, POLE.y, 0), pt = P(POLE.x, POLE.y, 2.6);
    el("line", { x1: pb[0], y1: pb[1], x2: pt[0], y2: pt[1], "class": "pole" }, src);
    el("line", { x1: pt[0] - 14, y1: pt[1] + 4, x2: pt[0] + 14, y2: pt[1] - 4, "class": "pole" }, src);
    H.gridX = el("path", { d: "M" + (pt[0] - 9) + " " + (pt[1] - 22) + "l12 12m0 -12l-12 12", "class": "grid-x" }, src);
    H.solarLbl = label(src, SOLAR.x, SOLAR.y + 0.9, 0, "Solar", "src");
    H.gridLbl = label(src, POLE.x, POLE.y + 0.9, 0, "Grid", "src");

    // power lines on the floor
    var wires = el("g", { "class": "wires" }, svg);
    function wireTo(id, list) {
      var g = el("g", { "class": "w", id: svg.id + "-w-" + id }, wires);
      var d = path(list);
      el("path", { d: d, "class": "wire" }, g);
      el("path", { d: d, "class": "flow", filter: glow }, g);
      H.wires[id] = g;
    }
    wireTo("src-grid", [[POLE.x, POLE.y, 0.02], [CAB.x, POLE.y, 0.02], [CAB.x, CAB.y + 0.4, 0.02]]);
    wireTo("src-solar", [[SOLAR.x, SOLAR.y + 0.3, 0.02], [SOLAR.x, CAB.y - 0.4, 0.02], [CAB.x, CAB.y - 0.4, 0.02]]);
    var order = ["incubator", "delivery_lights", "oxygen", "vaccine_fridge", "blood_fridge", "sterilizer", "office", "cooling"];
    order.forEach(function (id, i) {
      var m = MACH[id], ty = 3.5 + (i - 3.5) * 0.075;
      var endY = m.y < 3.5 ? m.y + m.d / 2 : m.y - m.d / 2;
      wireTo(id, [[CAB.x + 0.45, ty, 0.02], [m.x + (i % 2 ? 0.12 : -0.12), ty, 0.02], [m.x + (i % 2 ? 0.12 : -0.12), endY, 0.02]]);
    });

    // low inner walls and the cut-away front walls
    var low = el("g", {}, svg);
    wall(low, 4, 0, 4, 3.0, 0.42, "inner");
    wall(low, 8, 0, 8, 3.0, 0.42, "inner");
    wall(low, 0.0, 3.5, 3.2, 3.5, 0.42, "inner");
    wall(low, 4.8, 3.5, 7.2, 3.5, 0.42, "inner");
    wall(low, 8.8, 3.5, 12, 3.5, 0.42, "inner");
    wall(low, 4, 4.0, 4, 7, 0.42, "inner");
    wall(low, 8, 4.0, 8, 7, 0.42, "inner");
    wall(low, 12, 0, 12, 7, 0.3, "front");
    wall(low, 0, 7, 12, 7, 0.3, "front");

    // cabinet: guardian + battery bank
    var cab = { x: CAB.x, y: CAB.y, w: 0.9, d: 1.1, h: 1.3 };
    H.cab = box(svg, cab, "cabinet");
    var bf = P(cab.x + cab.w / 2 + 0.01, cab.y + 0.35, 0.15);
    H.batFillBg = el("rect", { x: bf[0] - 4, y: bf[1] - 26, width: 8, height: 26, rx: 2, "class": "bat-bg" }, svg);
    H.batFill = el("rect", { x: bf[0] - 4, y: bf[1] - 26, width: 8, height: 26, rx: 2, "class": "bat-fill" }, svg);
    H.cabShield = shield(svg, cab.x, cab.y, cab.h + 0.9);
    H.cabLbl = label(svg, cab.x, cab.y + 1.3, 0, "Guardian + battery", "cab");

    // machines, back to front
    Object.keys(MACH).sort(function (a, b) { return (MACH[a].x + MACH[a].y) - (MACH[b].x + MACH[b].y); }).forEach(function (id) {
      var m = MACH[id];
      var c = P(m.x, m.y, 0);
      H.pools[id] = el("ellipse", { cx: c[0].toFixed(1), cy: c[1].toFixed(1), rx: (A * 1.8).toFixed(0), ry: (B * 1.8).toFixed(0), fill: "url(#" + svg.id + "-pool)", "class": "pool prio" }, svg);
      var g = box(svg, m, m.lamp ? "lamp" : "");
      H.mach[id] = { g: g, shield: shield(svg, m.x, m.y, m.h + 0.95) };
      if (!opts.compact) {
        H.mach[id].lbl = label(svg, m.x + 0.35, m.y + m.d / 2 + 0.75, 0, m.label);
        H.mach[id].sub = label(svg, m.x + 0.35, m.y + m.d / 2 + 0.75, -0.55, "", "sub");
      }
    });
    if (!opts.compact) ROOMS.forEach(function (r) { label(svg, r.x + 0.25, r.y + 0.25, 0, r.name, "room").setAttribute("text-anchor", "start"); });

    function setCls(e, cls, on) { if (e) e.classList.toggle(cls, !!on); }

    H.update = function (st, o) {
      o = o || {};
      var p = st.power || {}, onBattery = p.source === "battery";
      var gridLive = !!(p.grid_ok && p.grid_connected && p.source === "grid");
      var surge = !!(p.isolated || (p.grid_v && p.grid_v > 260));
      setCls(svg, "night-cut", onBattery || !gridLive);
      setCls(H.wires["src-grid"], "live", gridLive);
      setCls(H.wires["src-grid"], "surge", surge);
      setCls(H.gridX, "show", !gridLive);
      setCls(H.wires["src-solar"], "live", (p.solar_w || 0) > 1);
      setCls(H.cab, "prio", onBattery);
      setCls(H.cabShield, "show", onBattery);
      var soc = Math.max(0, Math.min(1, p.battery_soc || 0));
      H.batFill.setAttribute("height", (26 * soc).toFixed(1));
      H.batFill.setAttribute("y", (parseFloat(H.batFillBg.getAttribute("y")) + 26 * (1 - soc)).toFixed(1));
      H.batFill.setAttribute("class", "bat-fill" + (soc < 0.25 ? " red" : soc < 0.5 ? " amber" : ""));
      var lit = {};
      var devs = {};
      (st.devices || []).forEach(function (d) { devs[d.id] = d; });
      (st.loads || []).forEach(function (l) {
        var m = MACH[l.id], w = H.wires[l.id], h = H.mach[l.id];
        if (!m || !w || !h) return;
        var prio = l.on && onBattery && (l.tier === "life-support" || l.tier === "cold-chain");
        var cut = !l.on && o.cut && o.cut[l.id];
        setCls(w, "live", l.on); setCls(w, "prio", prio);
        setCls(w, "coast", !l.on && l.coasting); setCls(w, "cut", cut);
        setCls(h.g, "on", l.on); setCls(h.g, "prio", prio); setCls(h.g, "coast", !l.on && l.coasting);
        setCls(h.g, "cut", cut); setCls(h.g, "off", !l.on && !l.coasting);
        setCls(h.shield, "show", prio);
        setCls(H.pools[l.id], "show", prio);
        var dv = m.dev ? devs[m.dev] : null, bad = false, txt = "";
        if (dv) {
          if (dv.o2_purity !== undefined && dv.o2_purity !== null) { txt = Math.round(dv.o2_purity) + "% O₂"; bad = dv.o2_purity < dv.safe_lo; }
          else if (dv.temp_c !== null && dv.temp_c !== undefined) { txt = dv.temp_c.toFixed(1) + " °C"; bad = dv.temp_c < dv.safe_lo || dv.temp_c > dv.safe_hi; }
        }
        setCls(h.g, "bad", bad);
        if (h.sub) {
          var s = !l.on ? (l.coasting ? "resting" : "cut") : txt || "on";
          if (l.on && txt) s = txt;
          if (h.sub.__en !== s) { h.sub.__en = s; h.sub.textContent = s; }
          h.sub.setAttribute("class", "iso-label sub" + (bad ? " bad" : !l.on && !l.coasting ? " off" : ""));
        }
        if (l.on && (l.id === "delivery_lights" || l.id === "office" || l.id === "cooling" || l.id === "sterilizer")) lit[m.room] = true;
      });
      ROOMS.forEach(function (r) { setCls(H.rooms[r.id].pool, "show", !!lit[r.id] || gridLive); });
    };
    return H;
  }

  var api = { make: make, MACHINES: MACH, ROOMS: ROOMS };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.CGIso = api;
})(this);
