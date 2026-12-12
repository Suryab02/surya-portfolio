// Host tests for firmware/sky-strip/sky_logic.h. Run: npm run test:firmware
#include <cstdio>
#include <cmath>
#include "../sky-strip/sky_logic.h"

using namespace sky;
static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); failures++; } else { printf("ok   %s\n", msg); } } while (0)
static bool near(float a, float b, float tol) { return fabsf(a - b) <= tol; }

int main() {
  const int N = 60;

  // Facing north: east is to the right, west to the left.
  CHECK(near(stripPos(lateralKm(20, 0, 0), 20, N), 59, 0.01f), "facing N: plane 20 km east -> right end");
  CHECK(near(stripPos(lateralKm(-20, 0, 0), 20, N), 0, 0.01f), "facing N: plane 20 km west -> left end");
  CHECK(near(stripPos(lateralKm(0, 15, 0), 20, N), 29.5f, 0.01f), "facing N: plane straight ahead -> middle");
  // Facing south flips it.
  CHECK(near(stripPos(lateralKm(20, 0, 180), 20, N), 0, 0.01f), "facing S: plane east -> left end");
  // Facing east: south is to the right.
  CHECK(near(stripPos(lateralKm(0, -20, 90), 20, N), 59, 0.01f), "facing E: plane south -> right end");
  CHECK(near(stripPos(lateralKm(100, 0, 0), 20, N), 59, 0.01f), "far outside the radius clamps to the end");

  // Extrapolation: 250 m/s heading east for 60 s = 15 km.
  Plane p{0, 0, 3000, 250, 90, 1000.0, true};
  float x, y;
  predict(p, 1060.0, 300, x, y);
  CHECK(near(x, 15, 0.01f) && near(y, 0, 0.01f), "predict: 60 s east at 250 m/s = 15 km east");
  predict(p, 2000.0, 300, x, y);
  CHECK(near(x, 75, 0.01f), "predict: extrapolation capped at 300 s");

  // Glow: a nearby low plane lights LEDs near its position; a far one adds nothing.
  RGB leds[N] = {};
  planeGlow(leds, N, 10, 0, 1000, 20, 0);  // 10 km east, facing north -> right of centre
  int brightest = 0;
  for (int i = 1; i < N; i++) if (leds[i].b > leds[brightest].b) brightest = i;
  CHECK(brightest == 44, "glow peaks where the plane is (LED 44)");
  RGB dark[N] = {};
  planeGlow(dark, N, 30, 0, 1000, 20, 0);
  float sum = 0; for (int i = 0; i < N; i++) sum += dark[i].r + dark[i].g + dark[i].b;
  CHECK(sum == 0, "plane beyond 1.2 x radius adds no light");
  RGB low[N] = {}, high[N] = {};
  planeGlow(low, N, 0, 5, 1000, 20, 0);
  planeGlow(high, N, 0, 5, 11000, 20, 0);
  CHECK(low[30].b > high[30].b, "lower plane is brighter than a high one at the same spot");

  // Bearings: something to the east while facing north sits at the right end.
  float dim;
  CHECK(near(bearingPos(90, 0, N, dim), 59, 0.01f) && dim == 1.0f, "storm to the east, facing N -> right end, full brightness");
  bearingPos(180, 0, N, dim);
  CHECK(dim == 0.5f, "storm behind you is dimmed");

  // Sun: Hyderabad, 1 Dec 2026 06:45 UTC (12:15 IST) ~ 50.7 degrees.
  CHECK(near(sunElevation(17.44, 78.50, 1796107500.0), 50.7f, 1.0f), "sun elevation at noon in Hyderabad ~ 51 deg");

  // ISS look angles.
  float az, el;
  lookAngles(17.44, 78.50, 17.44, 78.50, 420, az, el);
  CHECK(near(el, 90, 0.5f), "satellite straight overhead = 90 deg");
  lookAngles(17.44, 78.50, 17.44 + 500.0 / 111.0, 78.50, 420, az, el);
  CHECK(near(el, 36.8f, 1.0f) && near(az, 0, 1.0f), "satellite 500 km north = ~37 deg, azimuth north");

  // Brightness cap: full white never exceeds the cap.
  CHECK(toByte(255, 64) == 64 && toByte(0, 64) == 0, "brightness capped at 64 of 255");

  // Lightning: the first flash peaks at its start and fades within ~0.5 s.
  float off[1] = {0}, amp[1] = {1};
  CHECK(flashAmp(off, amp, 1, 0) > 0.99f && flashAmp(off, amp, 1, 0.5f) < 0.01f, "flash peaks then fades");

  // Movie mode
  RGB w = movieScene(0, 30, N, 0);
  CHECK(w.r > w.g && w.g > w.b, "warm scene is warm (red > green > blue)");
  RGB c0 = movieScene(1, 0, N, 0), c1 = movieScene(1, 59, N, 0);
  CHECK(c0.b > c0.r && c1.r > c1.g, "cinema runs blue at one end to magenta at the other");
  bool allRed = true;
  for (int i = 0; i < N; i++)
    for (float t = 0; t < 200; t += 9.1f) {
      RGB r = movieScene(5, i, N, t);
      if (r.r < 150 || r.g > r.r * 0.15f || r.b > r.r * 0.2f) allRed = false;
    }
  CHECK(allRed, "red scene stays a rich red everywhere (no orange or pink)");
  bool inRange = true;
  for (int sc = 0; sc < MOVIE_SCENES; sc++)
    for (int i = 0; i < N; i++)
      for (float t = 0; t < 400; t += 7.3f) {
        RGB c = movieScene(sc, i, N, t);
        if (c.r < -0.01f || c.g < -0.01f || c.b < -0.01f || c.r > 255.01f || c.g > 255.01f || c.b > 255.01f) inRange = false;
      }
  CHECK(inRange, "every scene stays within 0..255 at all times");
  RGB a0 = movieScene(1, 10, N, 0), a1 = movieScene(1, 10, N, 0.02f);
  CHECK(fabsf(a0.r - a1.r) + fabsf(a0.g - a1.g) + fabsf(a0.b - a1.b) < 3, "scenes drift slowly, no flicker between frames");
  uint8_t allOn[180]; for (int i = 0; i < 180; i++) allOn[i] = 255;
  float ps = powerScale(allOn, 180, 1000);
  CHECK(ps < 1 && near(ps * 180 * 20, 1000, 1), "power limit scales an all-white strip down to the budget");
  uint8_t noLight[180] = {0}; CHECK(powerScale(noLight, 180, 1000) == 1.0f, "power limit leaves a dark strip alone");
  CHECK(breathLevel(0) < 0.01f && breathLevel(4) > 0.99f && breathLevel(10) < 0.01f, "breath: empty at 0 s, full at 4 s, empty again at 10 s");
  CHECK(breathLevel(2) > 0.4f && breathLevel(2) < 0.6f && breathLevel(7) > 0.4f && breathLevel(7) < 0.6f, "breath: halfway in at 2 s, halfway out at 7 s");
  CHECK(near(breathLevel(13), breathLevel(3), 1e-4f), "breath repeats every 10 s");
  CHECK(breathBand(24, 24, 24, 1) == 1.0f && breathBand(0, 24, 24, 0) == 0.0f, "breath band: full at centre, edges dark when lungs empty");
  CHECK(breathBand(10, 24, 24, 1) > 0.9f && breathBand(10, 24, 24, 0) == 0.0f, "breath band grows outward as you breathe in");
  CHECK(movieEdge(0, N) < movieEdge(3, N) && movieEdge(30, N) == 1.0f && near(movieEdge(59, N), movieEdge(0, N), 1e-6f),
        "movie glow fades at both ends, full in the middle");

  printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
  return failures ? 1 : 0;
}
