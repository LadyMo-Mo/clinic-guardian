/* Clinic Guardian - satellite map of the SIMULATED Chiweshe clinic network.
 *
 * Uses MapLibre GL JS (free, BSD licence) with EOxCloudless Sentinel-2
 * imagery from EOX (free for non-commercial use with the credit shown on
 * the map, CC BY-NC-SA 4.0). No Mapbox, no API key.
 *
 * Both maps open fitted to the five clinics, with room for their labels, and
 * place each label below, beside or above its pin so no two labels overlap.
 * Pinch, drag, the mouse wheel and the + / - / Fit buttons move the map.
 * Each transfer is a curved arrow with a label: how much of what.
 *
 * If MapLibre or WebGL is missing, makeStill() draws the same satellite
 * image from picture tiles, with its own pinch, drag and zoom. If that can't
 * run either (tests, no DOM), both return null and the dashboard keeps its
 * plain drawing.
 *
 * SPDX-License-Identifier: MIT
 */
(function (root) {
  "use strict";

  var IMAGERY = {
    tiles: ["https://tiles.maps.eox.at/wmts/1.0.0/s2cloudless-2025_3857/default/g/{z}/{y}/{x}.jpg"],
    attribution: '<a href="https://cloudless.eox.at" target="_blank" rel="noopener">EOxCloudless</a> by EOX IT Services GmbH ' +
      "(Contains modified Copernicus Sentinel data 2025) · CC BY-NC-SA 4.0"
  };
  // the area the five fictional clinics sit in
  // (around Nzvimbo, the growth point in the middle of Chiweshe communal land)
  var CENTER = [31.07, -17.09];
  var BOUNDS = [[30.955, -17.215], [31.19, -16.965]];

  /* room round the clinics: the coordinates panel sits top right, the
   * credit line at the bottom, and every label needs space beside its pin */
  function padFor(w) {
    var side = w < 520 ? 58 : 90;
    return { top: 58, bottom: w < 520 ? 52 : 64, left: side, right: side };
  }

  /* 17.0252° S, 31.1300° E */
  function fmtCoord(lat, lon) {
    return Math.abs(lat).toFixed(4) + "° " + (lat < 0 ? "S" : "N") + ", " + Math.abs(lon).toFixed(4) + "° " + (lon < 0 ? "W" : "E");
  }
  // a small panel in the map's top-right corner: the map centre, or the point last tapped
  function coordBox(container) {
    var box = el("div", "sm-coords");
    box.setAttribute("aria-live", "polite");
    box.appendChild(el("span", "sm-c-k"));
    box.appendChild(el("span", "sm-c-v"));
    container.appendChild(box);
    return function (kind, lat, lon) {
      box.firstChild.textContent = kind;
      box.lastChild.textContent = fmtCoord(lat, lon);
    };
  }

  function webglOk() {
    try {
      var c = document.createElement("canvas");
      return !!(c.getContext("webgl2") || c.getContext("webgl") || c.getContext("experimental-webgl"));
    } catch (e) { return false; }
  }

  function el(tag, cls, text) {
    var e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text != null) e.textContent = text;
    return e;
  }

  // the clinics' own box (lon/lat), or the district's when none are given
  function boundsOf(clinics) {
    if (!clinics || !clinics.length) return BOUNDS;
    var lo0 = Infinity, lo1 = -Infinity, la0 = Infinity, la1 = -Infinity;
    clinics.forEach(function (c) {
      lo0 = Math.min(lo0, c.lon); lo1 = Math.max(lo1, c.lon);
      la0 = Math.min(la0, c.lat); la1 = Math.max(la1, c.lat);
    });
    return [[lo0, la0], [lo1, la1]];
  }

  // curved line from a to b (lon/lat), bending to the left of travel
  function curve(a, b) {
    var dx = b[0] - a[0], dy = b[1] - a[1];
    var mx = (a[0] + b[0]) / 2 - dy * 0.22, my = (a[1] + b[1]) / 2 + dx * 0.22;
    var pts = [], i, t;
    for (i = 0; i <= 24; i++) {
      t = i / 24;
      pts.push([(1 - t) * (1 - t) * a[0] + 2 * (1 - t) * t * mx + t * t * b[0],
                (1 - t) * (1 - t) * a[1] + 2 * (1 - t) * t * my + t * t * b[1]]);
    }
    return pts;
  }

  // a pin: the dot sits on the site; the name and one short fact sit beside it
  function pinEl(c, opts) {
    var box = el("button", "sm-pin at-b");
    box.type = "button";
    box.appendChild(el("span", "sm-dot"));
    var tag = el("span", "sm-tag");
    tag.appendChild(el("span", "sm-name"));
    tag.appendChild(el("span", "sm-sub"));
    box.appendChild(tag);
    box.addEventListener("click", function (ev) {
      if (ev && ev.stopPropagation) ev.stopPropagation();
      if (opts.showCoord) opts.showCoord(c);
      if (opts.onClinic) opts.onClinic(c.id);
    });
    return box;
  }
  function setPin(box, c, opts) {
    var at = (/\bat-[btlr]\b/.exec(box.className) || ["at-b"])[0];
    var cls = "sm-pin " + at + " " + (c.level || "green") + (opts.onClinic ? " link" : "");
    if (box.className !== cls) box.className = cls;
    var name = box.querySelector(".sm-name"), sub = box.querySelector(".sm-sub");
    if (name.__en !== c.name) { name.__en = c.name; name.textContent = c.name; }
    if (sub.__en !== (c.label || "")) { sub.__en = c.label || ""; sub.textContent = c.label || ""; }
    box.setAttribute("aria-label", c.name + (c.label ? ", " + c.label : ""));
  }

  // a transfer's label: "5 doses Oxytocin"; where it goes is in its title.
  // Two transfers on the same road share one label, one line each.
  function moveLabel(mv) {
    var q = el("span", "sm-move-lbl");
    var lines = mv.lines || [{ qty: mv.qty, what: mv.what }];
    lines.forEach(function (l) {
      var row = el("span", "ml-row");
      row.appendChild(el("b", null, String(l.qty)));
      row.appendChild(document.createTextNode(" " + (l.what || "")));
      q.appendChild(row);
    });
    var full = lines.map(function (l) { return l.qty + " " + (l.what || ""); }).join(" and ") +
      (mv.fromName ? " from " + mv.fromName : "") + (mv.toName ? " to " + mv.toName : "");
    q.setAttribute("aria-label", full);
    q.title = full;
    return q;
  }
  // transfers between the same two clinics, the same way, become one arc
  function groupMoves(moves) {
    var out = [], by = {};
    (moves || []).forEach(function (mv) {
      var k = mv.from.join(",") + ">" + mv.to.join(",");
      if (!by[k]) { by[k] = { from: mv.from, to: mv.to, fromName: mv.fromName, toName: mv.toName, lines: [] }; out.push(by[k]); }
      by[k].lines.push({ qty: mv.qty, what: mv.what });
    });
    return out;
  }
  // where along its arc a transfer label sits: the middle if clear, else the
  // clearest of a few spots either side. pts are screen points of the arc.
  var ALONG = [0.5, 0.38, 0.62, 0.28, 0.72, 0.2, 0.8];
  function spotOnArc(pts, w, h, taken) {
    var best = 0, bestCost = Infinity;
    ALONG.forEach(function (f, k) {
      var p = pts[Math.round(f * (pts.length - 1))], r = { x: p[0] - w / 2, y: p[1] - h / 2, w: w, h: h }, cost = k * 0.5;
      taken.forEach(function (t) { cost += overlap(r, t); });
      if (cost < bestCost) { bestCost = cost; best = Math.round(f * (pts.length - 1)); }
    });
    var q = pts[best];
    return { i: best, r: { x: q[0] - w / 2, y: q[1] - h / 2, w: w, h: h } };
  }

  /* Labels that never overlap. items: [{x, y, w, h, pin}] in screen pixels
   * (x, y is the pin's dot); fixed: rectangles already taken (transfer
   * labels). Each label tries below, right, left and above its pin, in that
   * order, and takes the first spot clear of every other label, every dot
   * and the map's edges; if none is clear it takes the one that overlaps
   * least. */
  var SIDES = ["b", "r", "l", "t"];
  function rectFor(side, x, y, w, h) {
    var g = 13;   // half the dot plus a gap
    if (side === "b") return { x: x - w / 2, y: y + g, w: w, h: h };
    if (side === "t") return { x: x - w / 2, y: y - g - h, w: w, h: h };
    if (side === "r") return { x: x + g, y: y - h / 2, w: w, h: h };
    return { x: x - g - w, y: y - h / 2, w: w, h: h };
  }
  function overlap(a, b) {
    var w = Math.min(a.x + a.w, b.x + b.w) - Math.max(a.x, b.x);
    var h = Math.min(a.y + a.h, b.y + b.h) - Math.max(a.y, b.y);
    return w > 0 && h > 0 ? w * h : 0;
  }
  function place(items, fixed, W, H, edge) {
    var top = edge ? edge.top || 0 : 0, bot = edge ? edge.bottom || 0 : 0;
    var taken = (fixed || []).slice();
    items.forEach(function (it) { taken.push({ x: it.x - 11, y: it.y - 11, w: 22, h: 22 }); });
    return items.map(function (it) {
      var best = null, bestCost = Infinity;
      SIDES.forEach(function (s, k) {
        var r = rectFor(s, it.x, it.y, it.w, it.h), cost = 0;
        taken.forEach(function (t) { cost += overlap(r, t); });
        var outside = Math.max(0, -r.x) + Math.max(0, r.x + r.w - W) + Math.max(0, top - r.y) + Math.max(0, r.y + r.h - (H - bot));
        cost += outside * r.h + k * 0.01;   // a little preference for the order
        if (cost < bestCost) { bestCost = cost; best = { side: s, r: r, cost: cost }; }
      });
      taken.push(best.r);
      return best;
    });
  }
  function sizeOf(tag) {
    var w = tag.offsetWidth, h = tag.offsetHeight;
    if (!w || !h) {   // not laid out yet: a fair guess from the text
      w = Math.min(130, 16 + tag.textContent.length * 4.2); h = 32;
    }
    return { w: w, h: h };
  }
  function applySide(pin, side) {
    var want = "at-" + side;
    if (pin.className.indexOf(want) >= 0) return;
    pin.className = pin.className.replace(/\bat-[btlr]\b/, want);
  }

  /* + / - / Fit buttons, shared by both maps */
  function zoomButtons(container, zin, zout, fit) {
    var bar = el("div", "sm-zoom");
    [["+", "Zoom in", zin], ["−", "Zoom out", zout], ["Fit", "Show all five clinics", fit]].forEach(function (b) {
      var x = el("button", b[0] === "Fit" ? "fit" : null, b[0]);
      x.type = "button";
      x.setAttribute("aria-label", b[1]);
      x.addEventListener("click", function (ev) { ev.stopPropagation(); b[2](); });
      bar.appendChild(x);
    });
    container.appendChild(bar);
    return bar;
  }

  /* make(container, {onClinic(id)}) -> map handle or null */
  function make(container, opts) {
    opts = Object.assign({}, opts || {});
    var ml = root.maplibregl;
    if (!ml) { api.why = "the map library did not load"; return null; }
    if (!container) { api.why = "no place for the map"; return null; }
    if (!webglOk()) { api.why = "this browser has no WebGL"; return null; }
    var map;
    try {
      map = new ml.Map({
        container: container,
        style: {
          version: 8,
          sources: {
            sat: { type: "raster", tiles: IMAGERY.tiles, tileSize: 256, maxzoom: 15,
                   attribution: IMAGERY.attribution }
          },
          layers: [{ id: "sat", type: "raster", source: "sat" }]
        },
        center: CENTER,
        zoom: 10,
        maxZoom: 15,
        minZoom: 8,
        dragRotate: false,
        pitchWithRotate: false,
        touchPitch: false,
        dragPan: true,
        scrollZoom: true,
        touchZoomRotate: true,
        doubleClickZoom: true,
        cooperativeGestures: false,
        attributionControl: { compact: false }
      });
      map.touchZoomRotate.disableRotation();
      map.fitBounds(BOUNDS, { padding: padFor(container.clientWidth || 360), duration: 0 });
    } catch (e) {
      api.why = "the map could not start (" + (e && e.message ? e.message : e) + ")";
      return null;
    }

    var H = { map: map, ready: false, markers: {}, moveMarkers: [], moveLbls: [], pending: null, clinics: [], userMoved: false };

    var show = coordBox(container), tapped = false;
    var centre = function () { var c = map.getCenter(); show("Map centre", c.lat, c.lng); };
    centre();
    map.on("move", function () { if (!tapped) centre(); });
    map.on("movestart", function (e) { if (e && e.originalEvent) { tapped = false; H.userMoved = true; } });
    map.on("click", function (e) { tapped = true; show("Tapped point", e.lngLat.lat, e.lngLat.lng); });
    H.showClinic = function (c) { tapped = true; show(c.name, c.lat, c.lon); };
    opts.showCoord = H.showClinic;

    function fit(animate) {
      if (!container.clientWidth) return;
      try {
        map.fitBounds(boundsOf(H.clinics), { padding: padFor(container.clientWidth), duration: animate ? 600 : 0, maxZoom: 13 });
      } catch (e) { /* hidden or too small */ }
    }
    H.fit = function () { H.userMoved = false; fit(true); };
    zoomButtons(container, function () { H.userMoved = true; map.zoomIn(); }, function () { H.userMoved = true; map.zoomOut(); }, H.fit);

    // labels: re-placed whenever the map moves, at most once a frame
    var raf = 0;
    function relabel() {
      raf = 0;
      var W = container.clientWidth, Hh = container.clientHeight;
      if (!W) return;
      var dots = H.clinics.map(function (c) { var p = map.project([c.lon, c.lat]); return { x: p.x - 11, y: p.y - 11, w: 22, h: 22 }; });
      var fixed = [];
      H.moveLbls.forEach(function (q) {
        var pts = q.pts.map(function (ll) { var p = map.project(ll); return [p.x, p.y]; });
        var s = spotOnArc(pts, q.el.offsetWidth || 110, q.el.offsetHeight || 22, dots.concat(fixed));
        q.marker.setLngLat(q.pts[s.i]);
        fixed.push(s.r);
      });
      var items = H.clinics.filter(function (c) { return H.markers[c.id]; }).map(function (c) {
        var m = H.markers[c.id], p = map.project([c.lon, c.lat]), s = sizeOf(m.el.querySelector(".sm-tag"));
        return { x: p.x, y: p.y, w: s.w, h: s.h, pin: m.el };
      });
      place(items, fixed, W, Hh, { top: 0, bottom: 22 }).forEach(function (r, i) { applySide(items[i].pin, r.side); });
    }
    function soon() { if (!raf) raf = (root.requestAnimationFrame || setTimeout)(relabel); }
    map.on("move", soon);
    map.on("resize", soon);

    map.on("error", function (e) {
      if (e && e.error && /tile|image|fetch|load/i.test(String(e.error.message || ""))) H.tileError = true;
    });
    map.on("load", function () {
      map.addSource("moves", { type: "geojson", data: { type: "FeatureCollection", features: [] } });
      map.addLayer({ id: "moves-halo", type: "line", source: "moves",
        paint: { "line-color": "#050b10", "line-width": 9, "line-opacity": 0.6 },
        layout: { "line-cap": "round", "line-join": "round" } });
      map.addLayer({ id: "moves", type: "line", source: "moves",
        paint: { "line-color": "#2ee6b0", "line-width": 4 },
        layout: { "line-cap": "round", "line-join": "round" } });
      H.ready = true;
      if (H.pending) { var p = H.pending; H.pending = null; H.update(p); }
    });

    /* clinics: [{id,name,lat,lon,level,label}]
     * moves: [{from:[lon,lat], to:[lon,lat], qty, what, fromName, toName}] */
    H.update = function (data) {
      // clinic pins are HTML markers, so they work before the style has loaded
      var first = !H.clinics.length;
      H.clinics = data.clinics || [];
      H.clinics.forEach(function (c) {
        var m = H.markers[c.id];
        if (!m) {
          var box = pinEl(c, opts);
          m = { el: box, marker: new ml.Marker({ element: box, anchor: "center" }).setLngLat([c.lon, c.lat]).addTo(map) };
          H.markers[c.id] = m;
        }
        setPin(m.el, c, opts);
      });
      if (first && H.clinics.length && !H.userMoved) fit(false);

      if (!H.ready) { H.pending = data; soon(); return; }
      var key = JSON.stringify(data.moves || []);
      if (key === H.moveKey) { soon(); return; }
      H.moveKey = key;
      H.moveMarkers.forEach(function (m) { m.remove(); });
      H.moveMarkers = []; H.moveLbls = [];
      var feats = groupMoves(data.moves).map(function (mv) {
        var pts = curve(mv.from, mv.to);
        // stop the line short of the pins at both ends
        pts = pts.slice(3, pts.length - 3);
        var mid = pts[Math.floor(pts.length / 2)];
        var q = moveLabel(mv);
        var mk = new ml.Marker({ element: q }).setLngLat(mid).addTo(map);
        H.moveMarkers.push(mk);
        H.moveLbls.push({ el: q, pts: pts, marker: mk });
        // arrowhead at the end, turned to the direction of travel on screen
        var a = map.project(pts[pts.length - 2]), b = map.project(pts[pts.length - 1]);
        var deg = Math.atan2(b.y - a.y, b.x - a.x) * 180 / Math.PI;
        var head = el("span", "sm-head");
        head.style.setProperty("--rot", deg.toFixed(1) + "deg");
        H.moveMarkers.push(new ml.Marker({ element: head }).setLngLat(pts[pts.length - 1]).addTo(map));
        return { type: "Feature", properties: {}, geometry: { type: "LineString", coordinates: pts } };
      });
      map.getSource("moves").setData({ type: "FeatureCollection", features: feats });
      soon();
    };

    H.resize = function () {
      try { map.resize(); } catch (e) { /* hidden */ }
      if (!H.userMoved) fit(false);
      soon();
    };
    return H;
  }


  /* ---- still map: picture tiles + pins, for browsers without WebGL ---- */

  var TILE = 256, BASE_Z = 11;
  function wx(lon, z) { return (lon + 180) / 360 * TILE * Math.pow(2, z); }
  function wy(lat, z) {
    var r = lat * Math.PI / 180;
    return (1 - Math.log(Math.tan(r) + 1 / Math.cos(r)) / Math.PI) / 2 * TILE * Math.pow(2, z);
  }
  var SVGNS = "http://www.w3.org/2000/svg";

  function makeStill(container, opts) {
    opts = Object.assign({}, opts || {});
    if (!container || !container.appendChild || typeof document === "undefined" || !document.createElementNS) return null;
    container.classList.add("still");
    container.innerHTML = "";
    var tiles = el("div", "st-tiles"), over = document.createElementNS(SVGNS, "svg"), pins = el("div", "st-pins");
    over.setAttribute("class", "st-over");
    var credit = el("div", "st-credit");
    credit.innerHTML = IMAGERY.attribution;
    container.appendChild(tiles); container.appendChild(over); container.appendChild(pins); container.appendChild(credit);
    var show = coordBox(container);
    opts.showCoord = function (c) { show(c.name, c.lat, c.lon); };

    // base-zoom world pixels -> [lon, lat]
    var N = TILE * Math.pow(2, BASE_Z);
    function toLL(X, Y) {
      return [X / N * 360 - 180, Math.atan(Math.sinh(Math.PI * (1 - 2 * Y / N))) * 180 / Math.PI];
    }
    var H = { still: true, last: null, w: 0, h: 0, fit: 1, z: 1, cx: 0, cy: 0, scale: 1, ox: 0, oy: 0, moved: false };
    var box = BOUNDS;
    function fitView() {
      var W = container.clientWidth, Hh = container.clientHeight;
      if (!W || !Hh) return false;
      var P = padFor(W), iw = Math.max(40, W - P.left - P.right), ih = Math.max(40, Hh - P.top - P.bottom);
      var x0 = wx(box[0][0], BASE_Z), x1 = wx(box[1][0], BASE_Z), y0 = wy(box[1][1], BASE_Z), y1 = wy(box[0][1], BASE_Z);
      H.fit = Math.min(iw / Math.max(1, x1 - x0), ih / Math.max(1, y1 - y0));
      H.z = 1;
      // the clinics' centre sits in the middle of the padded area
      H.cx = (x0 + x1) / 2 - ((P.left - P.right) / 2) / H.fit;
      H.cy = (y0 + y1) / 2 - ((P.top - P.bottom) / 2) / H.fit;
      return true;
    }

    var tileKey = "";
    function layout() {
      var W = container.clientWidth, Hh = container.clientHeight;
      if (!W || !Hh) return false;
      if (W !== H.w || Hh !== H.h) { H.w = W; H.h = Hh; if (!H.moved) fitView(); tileKey = ""; }
      var sc = H.fit * H.z;
      H.scale = sc; H.ox = W / 2 - H.cx * sc; H.oy = Hh / 2 - H.cy * sc;
      // tiles at the zoom that keeps them sharp at this scale
      var tz = Math.max(8, Math.min(15, BASE_Z + Math.round(Math.log(sc) / Math.LN2)));
      var ts = TILE / Math.pow(2, tz - BASE_Z);   // one tile's size in base pixels
      var tx0 = Math.floor((-H.ox / sc) / ts), tx1 = Math.floor(((W - H.ox) / sc) / ts);
      var ty0 = Math.floor((-H.oy / sc) / ts), ty1 = Math.floor(((Hh - H.oy) / sc) / ts);
      var key = [tz, tx0, tx1, ty0, ty1].join(",");
      if (key !== tileKey) {
        tileKey = key;
        tiles.innerHTML = "";
        for (var ty = ty0; ty <= ty1; ty++) for (var tx = tx0; tx <= tx1; tx++) {
          var im = document.createElement("img");
          im.alt = ""; im.decoding = "async"; im.draggable = false;
          im.src = IMAGERY.tiles[0].replace("{z}", tz).replace("{x}", tx).replace("{y}", ty);
          im.setAttribute("data-tx", tx); im.setAttribute("data-ty", ty);
          tiles.appendChild(im);
        }
      }
      var size = ts * sc;
      Array.prototype.forEach.call(tiles.children, function (im) {
        im.style.left = (+im.getAttribute("data-tx") * size + H.ox).toFixed(1) + "px";
        im.style.top = (+im.getAttribute("data-ty") * size + H.oy).toFixed(1) + "px";
        im.style.width = im.style.height = Math.ceil(size + 1) + "px";
      });
      over.setAttribute("viewBox", "0 0 " + W + " " + Hh);
      if (!H.shown) { H.shown = true; show("Map centre", CENTER[1], CENTER[0]); }
      return true;
    }
    function px(ll) { return [wx(ll[0], BASE_Z) * H.scale + H.ox, wy(ll[1], BASE_Z) * H.scale + H.oy]; }

    function draw() {
      if (!layout()) return;
      var data = H.last;
      if (!data) return;
      pins.innerHTML = "";
      var svg = '<defs><marker id="st-arrow" viewBox="0 0 10 10" refX="7" refY="5" markerWidth="4.5" markerHeight="4.5" orient="auto">' +
        '<path d="M0 0L10 5L0 10z" fill="#2ee6b0"/></marker></defs>';
      var fixed = [];
      var dots = (data.clinics || []).map(function (c) { var p = px([c.lon, c.lat]); return { x: p[0] - 11, y: p[1] - 11, w: 22, h: 22 }; });
      groupMoves(data.moves).forEach(function (mv) {
        var pts = curve(mv.from, mv.to).slice(3, -3).map(px);
        var dpath = "M" + pts.map(function (p) { return p[0].toFixed(1) + " " + p[1].toFixed(1); }).join("L");
        svg += '<path class="st-halo" d="' + dpath + '"/><path class="st-move" marker-end="url(#st-arrow)" d="' + dpath + '"/>' +
          '<path class="st-flow" d="' + dpath + '"/>';
        var q = moveLabel(mv);
        pins.appendChild(q);
        var s = spotOnArc(pts, q.offsetWidth || 110, q.offsetHeight || 22, dots.concat(fixed));
        var at = pts[s.i];
        q.style.left = at[0].toFixed(1) + "px"; q.style.top = at[1].toFixed(1) + "px";
        fixed.push(s.r);
      });
      over.innerHTML = svg;
      var items = (data.clinics || []).map(function (c) {
        var p = px([c.lon, c.lat]);
        var b = pinEl(c, opts);
        setPin(b, c, opts);
        b.style.left = p[0].toFixed(1) + "px"; b.style.top = p[1].toFixed(1) + "px";
        pins.appendChild(b);
        var s = sizeOf(b.querySelector(".sm-tag"));
        return { x: p[0], y: p[1], w: s.w, h: s.h, pin: b };
      });
      place(items, fixed, H.w, H.h, { top: 0, bottom: 18 }).forEach(function (r, i) { applySide(items[i].pin, r.side); });
    }
    var raf = 0;
    function soon() { if (!raf) raf = (root.requestAnimationFrame || setTimeout)(function () { raf = 0; draw(); }); }

    // zoom to H.z * f round the screen point (sx, sy)
    function zoomAt(f, sx, sy) {
      var nz = Math.max(0.6, Math.min(16, H.z * f));
      if (nz === H.z || !H.w) return;
      var sc0 = H.fit * H.z, sc1 = H.fit * nz;
      var X = (sx - H.ox) / sc0, Y = (sy - H.oy) / sc0;          // world point under the finger
      H.z = nz;
      H.cx = X - (sx - H.w / 2) / sc1; H.cy = Y - (sy - H.h / 2) / sc1;
      H.ox = H.w / 2 - H.cx * sc1; H.oy = H.h / 2 - H.cy * sc1; H.scale = sc1;
      H.moved = true;
      soon();
    }
    function panBy(dx, dy) {
      H.cx -= dx / H.scale; H.cy -= dy / H.scale;
      H.ox += dx; H.oy += dy;
      H.moved = true;
      soon();
    }

    zoomButtons(container, function () { zoomAt(1.6, H.w / 2, H.h / 2); }, function () { zoomAt(1 / 1.6, H.w / 2, H.h / 2); },
      function () { H.moved = false; fitView(); soon(); });

    // pinch and drag with any pointer; a short tap still reads the point
    var ptrs = {}, pinch = null, dragged = false;
    function list() { return Object.keys(ptrs).map(function (k) { return ptrs[k]; }); }
    function rel(ev) { var r = container.getBoundingClientRect(); return [ev.clientX - r.left, ev.clientY - r.top]; }
    function onControl(ev) { return ev.target && ev.target.closest && ev.target.closest(".sm-pin, .sm-zoom, .sm-coords, a"); }
    container.addEventListener("pointerdown", function (ev) {
      if (onControl(ev)) return;
      ptrs[ev.pointerId] = rel(ev);
      try { container.setPointerCapture(ev.pointerId); } catch (e) { /* old browser */ }
      var p = list();
      if (p.length === 1) dragged = false;
      pinch = p.length === 2 ? { d: Math.hypot(p[0][0] - p[1][0], p[0][1] - p[1][1]), z: H.z,
                                  m: [(p[0][0] + p[1][0]) / 2, (p[0][1] + p[1][1]) / 2] } : null;
    });
    container.addEventListener("pointermove", function (ev) {
      if (!ptrs[ev.pointerId]) return;
      var now = rel(ev), was = ptrs[ev.pointerId];
      ptrs[ev.pointerId] = now;
      var p = list();
      if (p.length === 2 && pinch) {
        var d = Math.hypot(p[0][0] - p[1][0], p[0][1] - p[1][1]);
        var m = [(p[0][0] + p[1][0]) / 2, (p[0][1] + p[1][1]) / 2];
        panBy(m[0] - pinch.m[0], m[1] - pinch.m[1]);
        pinch.m = m;
        zoomAt(pinch.z * d / Math.max(1, pinch.d) / H.z, m[0], m[1]);
        dragged = true;
      } else if (p.length === 1) {
        var dx = now[0] - was[0], dy = now[1] - was[1];
        if (dx || dy) {
          if (Math.abs(dx) + Math.abs(dy) > 2) dragged = true;
          panBy(dx, dy);
        }
      }
    });
    function up(ev) { delete ptrs[ev.pointerId]; pinch = null; }
    container.addEventListener("pointerup", up);
    container.addEventListener("pointercancel", up);
    container.addEventListener("wheel", function (ev) {
      ev.preventDefault();
      var r = rel(ev);
      zoomAt(Math.exp(-ev.deltaY * 0.0022), r[0], r[1]);
    }, { passive: false });
    container.addEventListener("dblclick", function (ev) {
      if (onControl(ev)) return;
      var r = rel(ev); zoomAt(2, r[0], r[1]);
    });
    // a tap on the picture: turn the screen point back into latitude and longitude
    container.addEventListener("click", function (ev) {
      if (dragged || !H.w || onControl(ev)) return;
      var r = rel(ev), ll = toLL((r[0] - H.ox) / H.scale, (r[1] - H.oy) / H.scale);
      show("Tapped point", ll[1], ll[0]);
    });

    H.update = function (data) {
      var key = JSON.stringify(data);
      if (key === H.key && H.w === container.clientWidth && H.h === container.clientHeight) return;
      box = boundsOf(data.clinics);
      if (!H.last) H.w = 0;          // first data: fit to the clinics
      H.key = key; H.last = data;
      draw();
    };
    H.resize = function () { soon(); };
    H.fitAll = function () { H.moved = false; fitView(); draw(); };
    H.view = function () { return { scale: H.scale, ox: H.ox, oy: H.oy, w: H.w, h: H.h }; };
    return H;
  }

  var api = { make: make, makeStill: makeStill, imagery: IMAGERY, fmtCoord: fmtCoord, place: place, boundsOf: boundsOf, groupMoves: groupMoves, spotOnArc: spotOnArc, why: "" };
  root.CGSatMap = api;
})(typeof window !== "undefined" ? window : this);
