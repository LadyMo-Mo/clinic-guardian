/* Clinic Guardian - satellite map of the SIMULATED Chiweshe clinic network.
 *
 * Uses MapLibre GL JS (free, BSD licence) with EOxCloudless Sentinel-2
 * imagery from EOX (free for non-commercial use with the credit shown on
 * the map, CC BY-NC-SA 4.0). No Mapbox, no API key.
 *
 * If MapLibre or WebGL is missing (offline laptop, old phone, tests), make()
 * returns null and the dashboard keeps its plain drawing instead.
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
  var CENTER = [31.11, -16.915];
  var BOUNDS = [[30.93, -17.06], [31.28, -16.77]];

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

  /* make(container, {onClinic(id)}) -> map handle or null */
  function make(container, opts) {
    opts = opts || {};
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
      map.fitBounds(BOUNDS, { padding: 24, duration: 0 });
    } catch (e) {
      api.why = "the map could not start (" + (e && e.message ? e.message : e) + ")";
      return null;
    }

    var H = { map: map, ready: false, markers: {}, moveMarkers: [], pending: null };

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
          var box = el("button", "sm-pin");
          box.type = "button";
          box.appendChild(el("span", "sm-dot"));
          box.appendChild(el("span", "sm-name"));
          box.appendChild(el("span", "sm-sub"));
          box.addEventListener("click", function () { if (opts.onClinic) opts.onClinic(c.id); });
          m = { el: box, marker: new ml.Marker({ element: box, anchor: "left", offset: [-9, 0] }).setLngLat([c.lon, c.lat]).addTo(map) };
          H.markers[c.id] = m;
        }
        var cls = "sm-pin " + (c.level || "green") + (opts.onClinic ? " link" : "");
        if (m.el.className !== cls) m.el.className = cls;
        if (m.el.children[1].textContent !== c.name) m.el.children[1].textContent = c.name;
        var sub = c.label || "";
        if (m.el.children[2].textContent !== sub) m.el.children[2].textContent = sub;
        m.el.setAttribute("aria-label", c.name + (sub ? ", " + sub : ""));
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

  var api = { make: make, imagery: IMAGERY, why: "" };
  root.CGSatMap = api;
})(typeof window !== "undefined" ? window : this);
