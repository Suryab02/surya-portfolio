// Sky Strip: pure logic, no Arduino dependencies, so it can be unit-tested on a
// computer (see firmware/test/test_sky_logic.cpp).
//
// Coordinates: positions are kilometres east (x) and north (y) of home.
// The strip runs left to right as seen by someone sitting at the desk, facing
// the monitor. `facingDeg` is the compass direction that person looks toward.
#pragma once
#include <math.h>
#include <stdint.h>

namespace sky {

constexpr float DEG = 3.14159265358979f / 180.0f;

struct RGB { float r, g, b; };

struct Plane {
  float x, y;        // km east / north of home at time t
  float altM;        // metres
  float speedMs;     // ground speed, m/s
  float trackDeg;    // direction of travel, degrees from north
  double t;          // unix seconds when the position was measured
  bool used;
};

// lat/lon -> km east/north of home (flat-earth approximation, fine within ~100 km)
inline void toKm(double homeLat, double homeLon, double lat, double lon, float& x, float& y) {
  x = (float)((lon - homeLon) * 111.32 * cos(homeLat * DEG));
  y = (float)((lat - homeLat) * 110.574);
}

// Where a plane is now, extrapolated along its track for at most maxAge seconds.
inline void predict(const Plane& p, double now, float maxAge, float& x, float& y) {
  float age = (float)(now - p.t);
  if (age < 0) age = 0;
  if (age > maxAge) age = maxAge;
  float d = p.speedMs * age / 1000.0f;
  x = p.x + d * sinf(p.trackDeg * DEG);
  y = p.y + d * cosf(p.trackDeg * DEG);
}

// Sideways offset of a point as seen from the desk: positive = to the right.
inline float lateralKm(float x, float y, float facingDeg) {
  float right = (facingDeg + 90.0f) * DEG;
  return x * sinf(right) + y * cosf(right);
}

// Map a sideways offset to a strip position (0 = left end, n-1 = right end).
inline float stripPos(float lateral, float radiusKm, int n) {
  float u = (lateral / radiusKm + 1.0f) * 0.5f;
  if (u < 0) u = 0;
  if (u > 1) u = 1;
  return u * (n - 1);
}

// Add a soft glow centred at `pos` with the given width (LEDs) and peak (0..1).
inline void addGlow(RGB* leds, int n, float pos, float width, float peak, RGB colour) {
  for (int i = 0; i < n; i++) {
    float k = expf(-((i - pos) * (i - pos)) / (2 * width * width)) * peak;
    leds[i].r += colour.r * k; leds[i].g += colour.g * k; leds[i].b += colour.b * k;
  }
}

// One plane's glow: closer = brighter; lower = brighter and tighter.
inline void planeGlow(RGB* leds, int n, float x, float y, float altM, float radiusKm, float facingDeg) {
  float dist = sqrtf(x * x + y * y);
  float reach = radiusKm * 1.2f;
  if (dist >= reach) return;
  float near = 1.0f - dist / reach;
  float h = altM / 12000.0f; if (h < 0) h = 0; if (h > 1) h = 1;
  float width = 2.0f + 6.0f * h;
  float peak = (0.35f + 0.65f * (1.0f - h)) * near;
  addGlow(leds, n, stripPos(lateralKm(x, y, facingDeg), radiusKm, n), width, peak, RGB{200, 215, 255});
}

// Sun elevation in degrees at a place and unix time (accurate to ~1 degree).
inline float sunElevation(double lat, double lon, double unixS) {
  double d = unixS / 86400.0 - 10957.5;
  double g = (357.529 + 0.98560028 * d) * DEG, q = 280.459 + 0.98564736 * d;
  double L = (q + 1.915 * sin(g) + 0.020 * sin(2 * g)) * DEG, e = (23.439 - 0.00000036 * d) * DEG;
  double ra = atan2(cos(e) * sin(L), cos(L)), dec = asin(sin(e) * sin(L));
  double gmst = fmod(fmod(18.697374558 + 24.06570982441908 * d, 24.0) + 24.0, 24.0);
  double ha = (gmst * 15 + lon) * DEG - ra;
  return (float)(asin(sin(lat * DEG) * sin(dec) + cos(lat * DEG) * cos(dec) * cos(ha)) / DEG);
}

// Direction (azimuth) and height (elevation) of a satellite seen from home.
inline void lookAngles(double obsLat, double obsLon, double satLat, double satLon, double altKm, float& az, float& el) {
  const double Re = 6371.0;
  double ox = Re * cos(obsLat * DEG) * cos(obsLon * DEG), oy = Re * cos(obsLat * DEG) * sin(obsLon * DEG), oz = Re * sin(obsLat * DEG);
  double r = Re + altKm;
  double sx = r * cos(satLat * DEG) * cos(satLon * DEG), sy = r * cos(satLat * DEG) * sin(satLon * DEG), sz = r * sin(satLat * DEG);
  double dx = sx - ox, dy = sy - oy, dz = sz - oz, la = obsLat * DEG, lo = obsLon * DEG;
  double e = -sin(lo) * dx + cos(lo) * dy;
  double nn = -sin(la) * cos(lo) * dx - sin(la) * sin(lo) * dy + cos(la) * dz;
  double u = cos(la) * cos(lo) * dx + cos(la) * sin(lo) * dy + sin(la) * dz;
  az = (float)fmod(atan2(e, nn) / DEG + 360.0, 360.0);
  el = (float)(atan2(u, sqrt(e * e + nn * nn)) / DEG);
}

// Strip position for something in a compass direction (storms, the ISS).
// Things behind the person at the desk land at the ends and are dimmed by `behindDim`.
inline float bearingPos(float bearingDeg, float facingDeg, int n, float& behindDim) {
  float rel = (bearingDeg - facingDeg) * DEG;
  behindDim = cosf(rel) < -0.01f ? 0.5f : 1.0f;  // tolerance: exactly sideways is not "behind"
  return (sinf(rel) + 1.0f) * 0.5f * (n - 1);
}

// Lightning brightness of a flash train at time t (seconds since it started).
inline float flashAmp(const float* offsets, const float* amps, int count, float t) {
  float a = 0;
  for (int i = 0; i < count; i++) {
    float x = t - offsets[i];
    if (x > -0.04f) a += amps[i] * (x < 0 ? expf(-(x / 0.012f) * (x / 0.012f)) : expf(-x / 0.07f));
  }
  return a > 1 ? 1 : a;
}

// Movie mode: a warm, even glow (about 2700 K) at `levelPct` percent.
inline RGB movieGlowColour(int levelPct) {
  float k = (levelPct < 5 ? 5 : levelPct > 100 ? 100 : levelPct) / 100.0f;
  return RGB{255 * k, 150 * k, 70 * k};
}

// Soften the last few LEDs at each end so the glow fades out instead of stopping.
inline float movieEdge(int i, int n) {
  const int fade = 6;
  int d = i < n - 1 - i ? i : n - 1 - i;
  return d >= fade ? 1.0f : (d + 1) / (float)(fade + 1);
}

// Gamma-correct and cap brightness, then convert to 8-bit.
inline uint8_t toByte(float v, float cap) {
  if (v < 0) v = 0;
  if (v > 255) v = 255;
  float g = powf(v / 255.0f, 2.2f) * cap;
  return (uint8_t)(g + 0.5f);
}

}  // namespace sky
