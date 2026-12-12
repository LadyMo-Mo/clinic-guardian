/* Clinic Guardian - satellite map of the SIMULATED Chiweshe clinic network.
 *
 * Uses MapLibre GL JS (free, BSD licence) with EOxCloudless Sentinel-2
 * imagery from EOX (free for non-commercial use with the credit shown on
 * the map, CC BY-NC-SA 4.0). No Mapbox, no API key.
 *
 * If MapLibre or WebGL is missing, makeStill() draws the same satellite
 * image as plain picture tiles with the pins on top (no zoom or pan). If that
 * can't run either (tests, no DOM), both return null and the dashboard keeps
 * its plain drawing.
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
  var PAD = { top: 22, bottom: 58, left: 46, right: 46 };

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

  // curved line from a to b (lon/lat), bending to the left of travel
  function curve(a, b) {
    var dx = b[0] - a[0], dy = b[1] - a[1];
    var mx = (a[0] + b[0]) / 2 - dy * 0.18, my = (a[1] + b[1]) / 2 + dx * 0.18;
    var pts = [], i, t;
    for (i = 0; i <= 24; i++) {
      t = i / 24;
      pts.push([(1 - t) * (1 - t) * a[0] + 2 * (1 - t) * t * mx + t * t * b[0],
                (1 - t) * (1 - t) * a[1] + 2 * (1 - t) * t * my + t * t * b[1]]);
    }
    return pts;
  }

  // a pin: the dot sits on the site, the name and one short fact sit under it
  function pinEl(c, opts) {
    var box = el("button", "sm-pin");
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
    var cls = "sm-pin " + (c.level || "green") + (opts.onClinic ? " link" : "");
    if (box.className !== cls) box.className = cls;
    var name = box.querySelector(".sm-name"), sub = box.querySelector(".sm-sub");
    if (name.textContent !== c.name) name.textContent = c.name;
    if (sub.textContent !== (c.label || "")) sub.textContent = c.label || "";
    box.setAttribute("aria-label", c.name + (c.label ? ", " + c.label : ""));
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
        attributionControl: { compact: false }
      });
      map.touchZoomRotate.disableRotation();
      map.fitBounds(BOUNDS, { padding: PAD, duration: 0 });
    } catch (e) {
      api.why = "the map could not start (" + (e && e.message ? e.message : e) + ")";
      return null;
    }

    var H = { map: map, ready: false, markers: {}, moveMarkers: [], pending: null };

    var show = coordBox(container), tapped = false;
    var centre = function () { var c = map.getCenter(); show("Map centre", c.lat, c.lng); };
    centre();
    map.on("move", function () { if (!tapped) centre(); });
    map.on("movestart", function (e) { if (e && e.originalEvent) tapped = false; });
    map.on("click", function (e) { tapped = true; show("Tapped point", e.lngLat.lat, e.lngLat.lng); });
    H.showClinic = function (c) { tapped = true; show(c.name, c.lat, c.lon); };
    opts.showCoord = H.showClinic;

    map.on("error", function (e) {
      if (e && e.error && /tile|image|fetch|load/i.test(String(e.error.message || ""))) H.tileError = true;
    });
    map.on("load", function () {
      map.addSource("moves", { type: "geojson", data: { type: "FeatureCollection", features: [] } });
      map.addLayer({ id: "moves-halo", type: "line", source: "moves",
        paint: { "line-color": "#0a1014", "line-width": 6, "line-opacity": 0.55 },
        layout: { "line-cap": "round", "line-join": "round" } });
      map.addLayer({ id: "moves", type: "line", source: "moves",
        paint: { "line-color": "#48c6dc", "line-width": 3 },
        layout: { "line-cap": "round", "line-join": "round" } });
      H.ready = true;
      if (H.pending) { var p = H.pending; H.pending = null; H.update(p); }
    });

    /* clinics: [{id,name,lat,lon,level,label}]  moves: [{from:[lon,lat],to:[lon,lat],qty}] */
    H.update = function (data) {
      // clinic pins are HTML markers, so they work before the style has loaded
      (data.clinics || []).forEach(function (c) {
        var m = H.markers[c.id];
        if (!m) {
          var box = pinEl(c, opts);
          m = { el: box, marker: new ml.Marker({ element: box, anchor: "top", offset: [0, -8] }).setLngLat([c.lon, c.lat]).addTo(map) };
          H.markers[c.id] = m;
        }
        setPin(m.el, c, opts);
      });

      var key = JSON.stringify(data.moves || []);
      if (key === H.moveKey) return;
      if (!H.ready) { H.pending = { moves: data.moves }; return; }
      H.moveKey = key;
      H.moveMarkers.forEach(function (m) { m.remove(); });
      H.moveMarkers = [];
      var feats = (data.moves || []).map(function (mv) {
        var pts = curve(mv.from, mv.to);
        // stop the line short of the pins at both ends
        pts = pts.slice(3, pts.length - 3);
        var mid = pts[Math.floor(pts.length / 2)];
        var q = el("span", "sm-qty", String(mv.qty));
        H.moveMarkers.push(new ml.Marker({ element: q }).setLngLat(mid).addTo(map));
        // arrowhead at the end, turned to the direction of travel on screen
        var a = map.project(pts[pts.length - 2]), b = map.project(pts[pts.length - 1]);
        var deg = Math.atan2(b.y - a.y, b.x - a.x) * 180 / Math.PI;
        var head = el("span", "sm-head");
        head.style.setProperty("--rot", deg.toFixed(1) + "deg");
        H.moveMarkers.push(new ml.Marker({ element: head }).setLngLat(pts[pts.length - 1]).addTo(map));
        return { type: "Feature", properties: {}, geometry: { type: "LineString", coordinates: pts } };
      });
      map.getSource("moves").setData({ type: "FeatureCollection", features: feats });
    };

    H.resize = function () { try { map.resize(); } catch (e) { /* hidden */ } };
    return H;
  }


  /* ---- still map: picture tiles + pins, for browsers without WebGL ---- */

  var TILE = 256, STILL_Z = 11;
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
    container.appendChild(tiles); container.appendChild(pins); container.appendChild(over); container.appendChild(credit);
    var show = coordBox(container);
    opts.showCoord = function (c) { show(c.name, c.lat, c.lon); };
    // a tap on the picture: turn the screen point back into latitude and longitude
    container.addEventListener("click", function (ev) {
      if (!H.w || (ev.target && ev.target.closest && ev.target.closest(".sm-pin, a"))) return;
      var r = container.getBoundingClientRect(), n = TILE * Math.pow(2, STILL_Z);
      var X = (ev.clientX - r.left - H.ox) / H.scale, Y = (ev.clientY - r.top - H.oy) / H.scale;
      var lon = X / n * 360 - 180, lat = Math.atan(Math.sinh(Math.PI * (1 - 2 * Y / n))) * 180 / Math.PI;
      show("Tapped point", lat, lon);
    });

    var x0 = wx(BOUNDS[0][0], STILL_Z), x1 = wx(BOUNDS[1][0], STILL_Z);
    var y0 = wy(BOUNDS[1][1], STILL_Z), y1 = wy(BOUNDS[0][1], STILL_Z);
    var H = { still: true, last: null, w: 0, h: 0, scale: 1, ox: 0, oy: 0 };

    function layout() {
      var W = container.clientWidth, Hh = container.clientHeight;
      if (!W || !Hh || (W === H.w && Hh === H.h)) return;
      H.w = W; H.h = Hh;
      // room round the sites for the labels under the pins and the credit line
      var P = PAD, iw = Math.max(40, W - P.left - P.right), ih = Math.max(40, Hh - P.top - P.bottom);
      var sc = Math.min(iw / (x1 - x0), ih / (y1 - y0));
      var cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
      H.scale = sc; H.ox = P.left + iw / 2 - cx * sc; H.oy = P.top + ih / 2 - cy * sc;
      tiles.innerHTML = "";
      var tx0 = Math.floor((cx - W / 2 / sc) / TILE), tx1 = Math.floor((cx + W / 2 / sc) / TILE);
      var ty0 = Math.floor((cy - Hh / 2 / sc) / TILE), ty1 = Math.floor((cy + Hh / 2 / sc) / TILE);
      for (var ty = ty0; ty <= ty1; ty++) for (var tx = tx0; tx <= tx1; tx++) {
        var im = document.createElement("img");
        im.alt = ""; im.decoding = "async"; im.draggable = false;
        im.src = IMAGERY.tiles[0].replace("{z}", STILL_Z).replace("{x}", tx).replace("{y}", ty);
        im.style.left = (tx * TILE * sc + H.ox).toFixed(1) + "px";
        im.style.top = (ty * TILE * sc + H.oy).toFixed(1) + "px";
        im.style.width = im.style.height = Math.ceil(TILE * sc + 1) + "px";
        tiles.appendChild(im);
      }
      over.setAttribute("viewBox", "0 0 " + W + " " + Hh);
      if (!H.shown) { H.shown = true; show("Map centre", CENTER[1], CENTER[0]); }
      if (H.last) { var d = H.last; H.last = null; H.update(d); }
    }
    function px(ll) { return [wx(ll[0], STILL_Z) * H.scale + H.ox, wy(ll[1], STILL_Z) * H.scale + H.oy]; }

    H.update = function (data) {
      layout();
      var key = JSON.stringify(data) + H.w + "x" + H.h;
      if (key === H.key) return;
      H.key = key; H.last = data;
      if (!H.w) return;
      pins.innerHTML = "";
      (data.clinics || []).forEach(function (c) {
        var p = px([c.lon, c.lat]);
        var b = pinEl(c, opts);
        setPin(b, c, opts);
        b.style.left = p[0].toFixed(1) + "px"; b.style.top = (p[1] - 8).toFixed(1) + "px";
        pins.appendChild(b);
      });
      var svg = '<defs><marker id="st-arrow" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="5" markerHeight="5" orient="auto">' +
        '<path d="M0 0L10 5L0 10z" fill="#48c6dc"/></marker></defs>';
      (data.moves || []).forEach(function (mv) {
        var pts = curve(mv.from, mv.to).slice(3, -3).map(px);
        var dpath = "M" + pts.map(function (p) { return p[0].toFixed(1) + " " + p[1].toFixed(1); }).join("L");
        var mid = pts[Math.floor(pts.length / 2)];
        svg += '<path class="st-halo" d="' + dpath + '"/><path class="st-move" marker-end="url(#st-arrow)" d="' + dpath + '"/>' +
          '<g transform="translate(' + mid[0].toFixed(1) + " " + mid[1].toFixed(1) + ')"><rect x="-12" y="-9" width="24" height="18" rx="9" class="st-qbox"/>' +
          '<text text-anchor="middle" y="4" class="st-qty">' + Number(mv.qty) + "</text></g>";
      });
      over.innerHTML = svg;
    };
    H.resize = function () { layout(); if (H.last) { H.key = null; H.update(H.last); } };
    return H;
  }

  var api = { make: make, makeStill: makeStill, imagery: IMAGERY, fmtCoord: fmtCoord, why: "" };
  root.CGSatMap = api;
})(typeof window !== "undefined" ? window : this);
