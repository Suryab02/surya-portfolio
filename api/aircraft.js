// Vercel serverless function:  GET /api/aircraft?lat=17.44&lon=78.50&r=20
// Returns aircraft within r km of (lat, lon) from the free airplanes.live API,
// falling back to adsb.lol (same data format) if airplanes.live is down.

const SOURCES = [
  (lat, lon, nm) => `https://api.airplanes.live/v2/point/${lat}/${lon}/${nm}`,
  (lat, lon, nm) => `https://api.adsb.lol/v2/point/${lat}/${lon}/${nm}`,
];

const FT_TO_M = 0.3048;
const KT_TO_MS = 0.514444;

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
  // Ask for a bit more than the radius so planes fade in from outside the edge.
  const nm = Math.ceil((km * 1.25) / 1.852);

  let lastError;
  for (const url of SOURCES) {
    try {
      const r = await fetch(url(lat.toFixed(3), lon.toFixed(3), nm), {
        headers: { "User-Agent": "flight-shadows/1.0" },
        signal: AbortSignal.timeout(6000),
      });
      if (!r.ok) throw new Error(`HTTP ${r.status} from ${new URL(r.url).host}`);
      const aircraft = normalize(await r.json());
      // Short CDN cache: everyone with the same location shares one upstream call,
      // which keeps us well inside airplanes.live's 1 request/second limit.
      res.setHeader("Cache-Control", "public, s-maxage=2, stale-while-revalidate=4");
      return res.status(200).json({ aircraft, error: null });
    } catch (e) {
      lastError = e;
    }
  }
  res.setHeader("Cache-Control", "no-store");
  return res.status(502).json({ aircraft: [], error: String(lastError?.message || lastError) });
}
