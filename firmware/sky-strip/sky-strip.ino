// Sky Strip: an LED strip behind your monitor that shows the real sky.
//   - a plane passing overhead = a white glow sliding across, in its direction
//   - lightning nearby         = white-blue flashes from the storm's side
//   - ISS above the horizon    = slow amber glow (faster when you can see it)
//
// Board: ESP32-C3 SuperMini.  Strip: WS2812B, 60 LEDs, data on GPIO 10.
// First boot: connect to the Wi-Fi network "Sky-Strip-Setup" and fill in your
// home Wi-Fi, location and which way you face at the desk.
// Hold the BOOT button for 3 s while plugging in to redo setup.
//
// Data (all free, fetched directly by the board):
//   planes     adsb.lol (500 requests/day per home IP -> one request every 3 min,
//              motion is extrapolated in between), adsb.fi as a backup
//   storms     Open-Meteo (CC BY 4.0), every 10 min
//   ISS        wheretheiss.at, every 1-5 min

#include <WiFi.h>
#include <WiFiManager.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <Adafruit_NeoPixel.h>
#include <Preferences.h>
#include <time.h>
#include "sky_logic.h"

#define LED_PIN 10
#define NUM_LEDS 60
#define BOOT_PIN 9
#define BRIGHTNESS_CAP 64   // of 255: keeps 60 LEDs well under 1 A, fine for a phone charger
#define MAX_PLANES 24

using namespace sky;

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);
Preferences prefs;

// ---------------------------------------------------------------- settings
struct Settings { double lat = 17.44, lon = 78.50; float radiusKm = 20, facingDeg = 0; } cfg;

void loadSettings() {
  prefs.begin("skystrip", true);
  cfg.lat = prefs.getDouble("lat", cfg.lat);
  cfg.lon = prefs.getDouble("lon", cfg.lon);
  cfg.radiusKm = prefs.getFloat("radius", cfg.radiusKm);
  cfg.facingDeg = prefs.getFloat("facing", cfg.facingDeg);
  prefs.end();
}

void saveSettings() {
  prefs.begin("skystrip", false);
  prefs.putDouble("lat", cfg.lat); prefs.putDouble("lon", cfg.lon);
  prefs.putFloat("radius", cfg.radiusKm); prefs.putFloat("facing", cfg.facingDeg);
  prefs.end();
}

// ---------------------------------------------------------------- shared state
// Written by the network task, read by the LED loop.
SemaphoreHandle_t lock;
Plane planes[MAX_PLANES];
struct Storm { bool overhead = false; bool dir[8] = {}; bool severe = false; } storm;
struct IssPoint { double t, lat, lon, alt; bool sunlit; };
IssPoint issTrack[10]; int issCount = 0;
volatile bool online = false;

double nowUnix() { struct timeval tv; gettimeofday(&tv, nullptr); return tv.tv_sec + tv.tv_usec / 1e6; }

// ---------------------------------------------------------------- HTTP helpers
bool getJson(const String& url, JsonDocument& doc, JsonDocument* filter) {
  WiFiClientSecure client;
  client.setInsecure();  // public read-only data; skipping certificate checks saves memory
  HTTPClient http;
  http.setTimeout(10000);
  http.setUserAgent("sky-strip/1.0");
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  bool ok = false;
  if (code == 200) {
    DeserializationError err = filter
      ? deserializeJson(doc, http.getStream(), DeserializationOption::Filter(*filter))
      : deserializeJson(doc, http.getStream());
    ok = !err;
    if (err) Serial.printf("[json] %s: %s\n", url.c_str(), err.c_str());
  } else {
    Serial.printf("[http] %d %s\n", code, url.c_str());
  }
  http.end();
  return ok;
}

// ---------------------------------------------------------------- planes
bool fetchPlanes() {
  // ask for 3x the radius so planes are known before they arrive overhead
  int nm = (int)ceilf(cfg.radiusKm * 3 / 1.852f);
  String la = String(cfg.lat, 2), lo = String(cfg.lon, 2);
  const String urls[2] = {
    "https://api.adsb.lol/v2/point/" + la + "/" + lo + "/" + nm,
    "https://opendata.adsb.fi/api/v2/lat/" + la + "/lon/" + lo + "/dist/" + nm,
  };
  JsonDocument filter;
  for (const char* key : {"ac", "aircraft"}) {
    JsonObject f = filter[key][0].to<JsonObject>();
    f["lat"] = true; f["lon"] = true; f["alt_baro"] = true; f["gs"] = true; f["track"] = true; f["seen_pos"] = true;
  }
  for (const String& url : urls) {
    JsonDocument doc;
    if (!getJson(url, doc, &filter)) continue;
    JsonArray list = doc["ac"].is<JsonArray>() ? doc["ac"].as<JsonArray>() : doc["aircraft"].as<JsonArray>();
    double now = nowUnix();
    Plane fresh[MAX_PLANES] = {};
    int n = 0;
    for (JsonObject a : list) {
      if (n >= MAX_PLANES) break;
      if (a["lat"].isNull() || a["lon"].isNull() || !a["alt_baro"].is<float>()) continue;  // skips "ground"
      float seen = a["seen_pos"] | 0.0f;
      if (seen > 30) continue;
      Plane& p = fresh[n++];
      toKm(cfg.lat, cfg.lon, a["lat"].as<double>(), a["lon"].as<double>(), p.x, p.y);
      p.altM = a["alt_baro"].as<float>() * 0.3048f;
      p.speedMs = (a["gs"] | 0.0f) * 0.514444f;
      p.trackDeg = a["track"] | 0.0f;
      p.t = now - seen;
      p.used = true;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(planes, fresh, sizeof(planes));
    xSemaphoreGive(lock);
    Serial.printf("[planes] %d from %s\n", n, url.c_str());
    return true;
  }
  return false;
}

// ---------------------------------------------------------------- storms
bool fetchStorm() {
  const float bearings[8] = {0, 45, 90, 135, 180, 225, 270, 315};
  float ring = cfg.radiusKm * 1.5f; if (ring < 15) ring = 15; if (ring > 40) ring = 40;
  String lats = String(cfg.lat, 3), lons = String(cfg.lon, 3);
  for (float b : bearings) {
    lats += "," + String(cfg.lat + ring * cos(b * DEG) / 110.574, 3);
    lons += "," + String(cfg.lon + ring * sin(b * DEG) / (111.32 * cos(cfg.lat * DEG)), 3);
  }
  JsonDocument doc;
  if (!getJson("https://api.open-meteo.com/v1/forecast?current=weather_code&timezone=GMT&latitude=" + lats + "&longitude=" + lons, doc, nullptr)) return false;
  Storm s;
  for (int i = 0; i < 9 && i < (int)doc.size(); i++) {
    int code = doc[i]["current"]["weather_code"] | 0;
    bool thunder = code == 95 || code == 96 || code == 99;
    if (!thunder) continue;
    if (code != 95) s.severe = true;
    if (i == 0) s.overhead = true; else s.dir[i - 1] = true;
  }
  xSemaphoreTake(lock, portMAX_DELAY); storm = s; xSemaphoreGive(lock);
  Serial.printf("[storm] overhead=%d\n", s.overhead);
  return true;
}

// ---------------------------------------------------------------- ISS
bool issNear = false;
bool fetchIss() {
  double t0 = floor(nowUnix());
  int step = issNear ? 6 : 30;
  String ts;
  for (int i = 0; i < 10; i++) { if (i) ts += ","; ts += String((long)(t0 + i * step)); }
  JsonDocument doc;
  if (!getJson("https://api.wheretheiss.at/v1/satellites/25544/positions?units=kilometers&timestamps=" + ts, doc, nullptr)) return false;
  IssPoint pts[10]; int n = 0;
  for (JsonObject q : doc.as<JsonArray>()) {
    if (n >= 10) break;
    pts[n++] = { q["timestamp"].as<double>(), q["latitude"].as<double>(), q["longitude"].as<double>(),
                 q["altitude"].as<double>(), strcmp(q["visibility"] | "", "daylight") == 0 };
  }
  float az, el;
  lookAngles(cfg.lat, cfg.lon, pts[0].lat, pts[0].lon, pts[0].alt, az, el);
  issNear = el > -15;
  xSemaphoreTake(lock, portMAX_DELAY); memcpy(issTrack, pts, sizeof(pts)); issCount = n; xSemaphoreGive(lock);
  return true;
}

// Network task: keeps data fresh without stalling the animation.
void networkTask(void*) {
  unsigned long nextPlanes = 0, nextStorm = 0, nextIss = 0;
  for (;;) {
    online = WiFi.status() == WL_CONNECTED && time(nullptr) > 1700000000;
    unsigned long ms = millis();
    if (online) {
      if (ms >= nextPlanes) nextPlanes = ms + (fetchPlanes() ? 180000UL : 60000UL);
      if (ms >= nextStorm) nextStorm = ms + (fetchStorm() ? 600000UL : 120000UL);
      if (ms >= nextIss) nextIss = ms + (fetchIss() ? (issNear ? 50000UL : 240000UL) : 120000UL);
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// ---------------------------------------------------------------- lightning scheduler
struct FlashTrain { double start = -100; float offsets[4]; float amps[4]; int count = 0; float pos; float dim; bool whole; };
FlashTrain flash;
double nextStrike = 0;

void maybeStrike(const Storm& s, double now) {
  int dirs[8], nd = 0;
  for (int i = 0; i < 8; i++) if (s.dir[i]) dirs[nd++] = i;
  if (!s.overhead && nd == 0) { nextStrike = 0; return; }
  if (nextStrike == 0) nextStrike = now + 1 + random(0, 3000) / 1000.0;
  if (now < nextStrike) return;
  // pick the overhead cell or one of the directional cells
  bool overhead = s.overhead && (nd == 0 || random(0, 2) == 0);
  flash.start = now; flash.count = 1 + random(0, s.severe ? 4 : 3);
  float t = 0;
  for (int i = 0; i < flash.count; i++) {
    flash.offsets[i] = t; flash.amps[i] = i ? 0.45f + random(0, 55) / 100.0f : 1.0f;
    t += 0.05f + random(0, 160) / 1000.0f;
  }
  flash.whole = overhead;
  flash.pos = overhead ? NUM_LEDS / 2.0f : bearingPos(dirs[random(0, nd)] * 45.0f, cfg.facingDeg, NUM_LEDS, flash.dim);
  if (overhead) flash.dim = 1;
  float mean = overhead ? (s.severe ? 5 : 10) : (s.severe ? 9 : 18);
  nextStrike = now + max(1.2, -log(1 - random(0, 1000) / 1000.0) * mean);
}

// ---------------------------------------------------------------- setup
void showStatus(uint8_t r, uint8_t g, uint8_t b) {  // a few dim LEDs in the middle
  strip.clear();
  for (int i = 28; i < 32; i++) strip.setPixelColor(i, r, g, b);
  strip.show();
}

void runSetupPortal(bool force) {
  WiFiManager wm;
  char lat[16], lon[16], radius[8], facing[8];
  snprintf(lat, sizeof lat, "%.4f", cfg.lat); snprintf(lon, sizeof lon, "%.4f", cfg.lon);
  snprintf(radius, sizeof radius, "%.0f", cfg.radiusKm); snprintf(facing, sizeof facing, "%.0f", cfg.facingDeg);
  WiFiManagerParameter pLat("lat", "Home latitude (e.g. 17.4399)", lat, 15);
  WiFiManagerParameter pLon("lon", "Home longitude (e.g. 78.4983)", lon, 15);
  WiFiManagerParameter pRad("radius", "Radius in km (planes within this distance)", radius, 7);
  WiFiManagerParameter pFace("facing", "Direction you face at the desk, degrees (N=0, E=90, S=180, W=270)", facing, 7);
  wm.addParameter(&pLat); wm.addParameter(&pLon); wm.addParameter(&pRad); wm.addParameter(&pFace);
  wm.setTitle("Sky Strip setup");
  wm.setConfigPortalTimeout(600);
  bool saved = false;
  wm.setSaveParamsCallback([&]() { saved = true; });
  wm.setSaveConfigCallback([&]() { saved = true; });
  showStatus(0, 0, 40);  // blue = waiting for setup
  bool ok = force ? wm.startConfigPortal("Sky-Strip-Setup") : wm.autoConnect("Sky-Strip-Setup");
  if (saved || force) {
    cfg.lat = atof(pLat.getValue()); cfg.lon = atof(pLon.getValue());
    cfg.radiusKm = constrain(atof(pRad.getValue()), 2.0, 100.0);
    cfg.facingDeg = fmod(atof(pFace.getValue()) + 360.0, 360.0);
    saveSettings();
  }
  if (!ok) ESP.restart();
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_PIN, INPUT_PULLUP);
  strip.begin(); strip.setBrightness(255); strip.clear(); strip.show();
  lock = xSemaphoreCreateMutex();
  loadSettings();

  // Hold BOOT for 3 s at power-on to redo setup.
  bool reset = false;
  if (digitalRead(BOOT_PIN) == LOW) {
    unsigned long t = millis();
    while (digitalRead(BOOT_PIN) == LOW && millis() - t < 3000) { showStatus(40, 0, 0); delay(50); }
    reset = millis() - t >= 3000;
  }
  WiFi.mode(WIFI_STA);
  runSetupPortal(reset);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  showStatus(0, 30, 0);  // green = connected
  delay(800);
  xTaskCreate(networkTask, "net", 12288, nullptr, 1, nullptr);
}

// ---------------------------------------------------------------- render loop (~50 fps)
RGB leds[NUM_LEDS];

void loop() {
  double now = nowUnix();
  for (auto& l : leds) l = {0, 0, 0};

  Plane snap[MAX_PLANES]; Storm s; IssPoint iss[10]; int ni;
  xSemaphoreTake(lock, portMAX_DELAY);
  memcpy(snap, planes, sizeof(snap)); s = storm; memcpy(iss, issTrack, sizeof(iss)); ni = issCount;
  xSemaphoreGive(lock);

  // planes
  for (const Plane& p : snap) {
    if (!p.used) continue;
    float x, y;
    predict(p, now, 300, x, y);
    planeGlow(leds, NUM_LEDS, x, y, p.altM, cfg.radiusKm, cfg.facingDeg);
  }

  // lightning
  maybeStrike(s, now);
  float a = flashAmp(flash.offsets, flash.amps, flash.count, (float)(now - flash.start));
  if (a > 0.01f) {
    if (flash.whole) addGlow(leds, NUM_LEDS, flash.pos, 40, a, RGB{225, 232, 255});
    else { addGlow(leds, NUM_LEDS, flash.pos, 12, a * flash.dim, RGB{225, 232, 255});
           addGlow(leds, NUM_LEDS, NUM_LEDS / 2.0f, 60, a * 0.25f * flash.dim, RGB{225, 232, 255}); }
  }

  // ISS: interpolate along the fetched track
  if (ni >= 2 && now >= iss[0].t && now <= iss[ni - 1].t) {
    int i = 0; while (i < ni - 2 && now > iss[i + 1].t) i++;
    double f = (now - iss[i].t) / (iss[i + 1].t - iss[i].t);
    double dl = iss[i + 1].lon - iss[i].lon; if (dl > 180) dl -= 360; if (dl < -180) dl += 360;
    float az, el;
    lookAngles(cfg.lat, cfg.lon, iss[i].lat + (iss[i + 1].lat - iss[i].lat) * f, iss[i].lon + dl * f,
               iss[i].alt + (iss[i + 1].alt - iss[i].alt) * f, az, el);
    if (el > 0) {
      bool visible = iss[i].sunlit && sunElevation(cfg.lat, cfg.lon, now) < -6;
      float period = visible ? 1.5f : 4.0f;
      float k = 0.15f + 0.25f * (0.5f + 0.5f * sinf((float)fmod(now, 1000.0) * 6.2832f / period));
      addGlow(leds, NUM_LEDS, NUM_LEDS / 2.0f, 60, k, RGB{255, 140, 0});
      float dim; float pos = bearingPos(az, cfg.facingDeg, NUM_LEDS, dim);
      addGlow(leds, NUM_LEDS, pos, 4, 0.5f * dim, RGB{255, 140, 0});
    }
  }

  // a single dim red LED at the left end when the data is unreachable
  if (!online) leds[0] = {80, 0, 0};

  for (int i = 0; i < NUM_LEDS; i++)
    strip.setPixelColor(i, toByte(leds[i].r, BRIGHTNESS_CAP), toByte(leds[i].g, BRIGHTNESS_CAP), toByte(leds[i].b, BRIGHTNESS_CAP));
  strip.show();
  delay(20);
}
