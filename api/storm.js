// Vercel serverless function:  GET /api/storm?lat=17.44&lon=78.50&r=20
// Reports thunderstorm conditions overhead and in 8 compass directions around a
// point, using the free Open-Meteo forecast API (weather data by Open-Meteo.com,
// CC BY 4.0). These are current modelled conditions, not individual strikes.

const BEARINGS = [null, 0, 45, 90, 135, 180, 225, 270, 315]; // null = overhead
const THUNDERSTORM = new Set([95, 96, 99]); // WMO codes; 96/99 = with hail

export function ringKm(radiusKm) {
  return Math.min(40, Math.max(15, radiusKm * 1.5));
}

export function offset(lat, lon, bearingDeg, km) {
  const b = (bearingDeg * Math.PI) / 180;
  return {
    lat: lat + (km * Math.cos(b)) / 110.574,
    lon: lon + (km * Math.sin(b)) / (111.32 * Math.cos((lat * Math.PI) / 180)),
  };
}

export function parseStorms(data, ring) {
  const list = Array.isArray(data) ? data : [data];
  return list
    .map((loc, i) => ({ bearing: BEARINGS[i], code: loc?.current?.weather_code }))
    .filter((c) => THUNDERSTORM.has(c.code))
    .map((c) => ({
      bearing: c.bearing,
      distance_km: c.bearing === null ? 0 : ring,
      severe: c.code !== 95,
    }));
}

export default async function handler(req, res) {
  const lat = Number(req.query.lat);
  const lon = Number(req.query.lon);
  const km = Math.min(100, Math.max(2, Number(req.query.r) || 20));
  if (!Number.isFinite(lat) || !Number.isFinite(lon) || Math.abs(lat) > 90 || Math.abs(lon) > 180) {
    return res.status(400).json({ storms: [], error: "lat and lon are required" });
  }
  const ring = ringKm(km);
  const points = BEARINGS.map((b) => (b === null ? { lat, lon } : offset(lat, lon, b, ring)));
  const url =
    "https://api.open-meteo.com/v1/forecast?current=weather_code&timezone=GMT" +
    `&latitude=${points.map((p) => p.lat.toFixed(3)).join(",")}` +
    `&longitude=${points.map((p) => p.lon.toFixed(3)).join(",")}`;
  try {
    const r = await fetch(url, {
      headers: { "User-Agent": "flight-shadows/1.0" },
      signal: AbortSignal.timeout(8000),
    });
    if (!r.ok) throw new Error(`HTTP ${r.status} from Open-Meteo`);
    const storms = parseStorms(await r.json(), ring);
    // Weather changes slowly; share one upstream call per location for 5 minutes.
    res.setHeader("Cache-Control", "public, s-maxage=300, stale-while-revalidate=600");
    return res.status(200).json({ storms, ring_km: ring, error: null });
  } catch (e) {
    res.setHeader("Cache-Control", "no-store");
    return res.status(502).json({ storms: [], error: String(e?.message || e) });
  }
}
