// Vercel serverless function:  GET /api/aircraft?lat=17.44&lon=78.50&r=20
// Returns aircraft within r km of (lat, lon) from free community ADS-B networks.
//
// Sources, in order (all return readsb-style JSON, none allow browser CORS):
//   1. adsb.lol  - best coverage in India; limited to 500 requests/day per IP
//   2. adsb.fi   - backup; thin coverage in some regions, ~1 request/second
// airplanes.live was dropped: it now refuses automated requests (HTTP 403).
//
// Because the daily budget is small, responses are cached at Vercel's CDN and
// in memory, and the page polls slowly (it extrapolates motion in between).

const SOURCES = [
  { name: "adsb.lol", url: (lat, lon, nm) => `https://api.adsb.lol/v2/point/${lat}/${lon}/${nm}` },
  { name: "adsb.fi", url: (lat, lon, nm) => `https://opendata.adsb.fi/api/v2/lat/${lat}/lon/${lon}/dist/${nm}` },
];

const FT_TO_M = 0.3048;
const KT_TO_MS = 0.514444;
const FRESH_SECONDS = 15; // reuse a result this young without calling upstream
const STALE_SECONDS = 300; // on upstream failure, serve a result up to this old

const memory = new Map(); // warm-instance cache: key -> { at, aircraft, source }

export function normalize(d) {
  const now = d.now > 1e12 ? d.now / 1000 : d.now || Date.now() / 1000; // ms or s
  return (d.ac || d.aircraft || [])
    .filter((a) => a.lat != null && a.lon != null && (a.seen_pos ?? 0) < 30)
    .filter((a) => a.alt_baro !== "ground" && (a.alt_baro ?? a.alt_geom) != null)
    .map((a) => ({
      id: a.hex,
      callsign: (a.flight || a.r || "").trim(),
      lat: a.lat,
      lon: a.lon,
      alt_m: Number(a.alt_baro ?? a.alt_geom) * FT_TO_M,
      speed_ms: (a.gs || 0) * KT_TO_MS,
      track: a.track ?? a.true_heading ?? 0,
      t: now - (a.seen_pos || 0),
    }));
}

export default async function handler(req, res) {
  const lat = Number(req.query.lat);
  const lon = Number(req.query.lon);
  const km = Math.min(100, Math.max(2, Number(req.query.r) || 20));
  if (!Number.isFinite(lat) || !Number.isFinite(lon) || Math.abs(lat) > 90 || Math.abs(lon) > 180) {
    return res.status(400).json({ aircraft: [], error: "lat and lon are required" });
  }
  // Round to ~1 km so nearby viewers share one cached upstream call.
  const la = lat.toFixed(2), lo = lon.toFixed(2);
  const nm = Math.ceil((km * 1.25) / 1.852);
  const key = `${la},${lo},${nm}`;
  const nowS = Date.now() / 1000;

  const cached = memory.get(key);
  if (cached && nowS - cached.at < FRESH_SECONDS) {
    res.setHeader("Cache-Control", "public, s-maxage=15, stale-while-revalidate=60");
    return res.status(200).json({ aircraft: cached.aircraft, source: cached.source, error: null });
  }

  const errors = [];
  for (const src of SOURCES) {
    try {
      const r = await fetch(src.url(la, lo, nm), {
        headers: { "User-Agent": "flight-shadows/1.0" },
        signal: AbortSignal.timeout(9000),
      });
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      const aircraft = normalize(await r.json());
      memory.set(key, { at: nowS, aircraft, source: src.name });
      res.setHeader("Cache-Control", "public, s-maxage=15, stale-while-revalidate=60");
      return res.status(200).json({ aircraft, source: src.name, error: null });
    } catch (e) {
      errors.push(`${src.name}: ${e?.message || e}`);
    }
  }

  const error = errors.join("; ");
  res.setHeader("Cache-Control", "no-store");
  if (cached && nowS - cached.at < STALE_SECONDS) {
    // Better to show planes from a few minutes ago than none at all.
    return res.status(200).json({ aircraft: cached.aircraft, source: cached.source, stale: true, error });
  }
  return res.status(502).json({ aircraft: [], error });
}
