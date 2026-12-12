# Vendored libraries

- `maplibre-gl/` - MapLibre GL JS 4.7.1 (BSD-3-Clause, see its LICENSE.txt),
  copied from the npm package `maplibre-gl@4.7.1` (`dist/maplibre-gl.js` and
  `dist/maplibre-gl.css`). Kept in the repo so the dashboard needs no CDN.
  It draws the satellite map on the District view.
- `qrcode-generator/` - qrcode-generator 1.4.4 by Kazuhiko Arase (MIT, see
  the notice at the top of qrcode.js), copied from the npm package `qrcode-generator@1.4.4`
  (`qrcode.js`). It draws the QR code on the Cold Chain Proof page.

Satellite imagery: EOxCloudless 2025 by EOX IT Services GmbH (contains
modified Copernicus Sentinel data 2025), CC BY-NC-SA 4.0 - free for
non-commercial use with the credit shown on the map. The tiles load from
tiles.maps.eox.at, so the maps need internet; without it the dashboard falls
back to its plain drawing.
