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
// Modes: Sky (default), Movie (slow colour scenes, no flashes) and Off.
// Screen + music sync: open http://sky-strip.local/sync on the computer.
// Pause button: hold BOOT for 2 s (or open sky-strip.local/pause) for a
// 10-minute guided breathing light when an urge hits.
// Switch from a phone or computer on the same Wi-Fi at http://sky-strip.local,
// or press the BOOT button once to cycle Sky -> Movie -> Off.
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
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Update.h>
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"
#include "sky_logic.h"
#include "sky_state.h"
#include "sync_page.h"
#include "pause_page.h"
#define ESPALEXA_MAXDEVICES 2
#define ESPALEXA_NO_SUBPAGE      // no extra info page
#include <Espalexa.h>            // Alexa finds the strip as a Hue light on the home Wi-Fi, no cloud
#include <WebSocketsServer.h>  // data types live here so Arduino's auto-generated prototypes can see them

#define LED_PIN 10
#define NUM_LEDS 60
#define BOOT_PIN 9
#define BRIGHTNESS_CAP 64   // of 255, for Sky mode: subtle so planes feel like a glow
#define MOVIE_CAP 255       // Movie mode can go bright; the power limit below keeps it safe
#define MAX_STRIP_MA 1000   // whole-strip current budget (a USB port gives 1-2 A)
#define MAX_PLANES 24
#define FW_VERSION "1.7.0"
// Updates over Wi-Fi: the board compares its version with the one the site
// publishes and installs the new app image itself (Wi-Fi and settings kept).
#define UPDATE_MANIFEST "https://surya-portfolio-mu.vercel.app/sky-strip/manifest.json"
#define UPDATE_BIN "https://surya-portfolio-mu.vercel.app/sky-strip/firmware.bin"
#define UPDATE_EVERY_MS (6UL * 3600UL * 1000UL)
// Every update image is signed in CI with a private key kept as a GitHub
// secret; the board refuses any image whose signature doesn't match this
// public key, so a spoofed or tampered download can never be installed.
const char UPDATE_PUBKEY[] = R"KEY(-----BEGIN PUBLIC KEY-----
MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE1Bt9smca8M9pD6Tjrx7ogwMN9nLU
3l56BiFPeuV0sif11FloXpz89L2nzqiTp0nj0BleQr6LqpM7H/TB2aUQWg==
-----END PUBLIC KEY-----)KEY";
// ESP32-C3 SuperMini boards have a badly matched antenna: at full power their
// access point often doesn't appear and connections fail. 8.5 dBm is the
// widely used fix and still covers a room.
#define WIFI_TX_POWER WIFI_POWER_8_5dBm

using namespace sky;

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);
Preferences prefs;
WebServer server(80);
WebSocketsServer live(81);  // screen + music sync: the /sync page streams 60 RGB triples here

// Latest frame from the sync page; shown instead of the normal mode while fresh.
uint8_t liveFrame[NUM_LEDS * 3];
volatile unsigned long liveAt = 0;
#define LIVE_TIMEOUT_MS 1500
bool liveActive() { return liveAt && millis() - liveAt < LIVE_TIMEOUT_MS; }

// ---------------------------------------------------------------- pause button
#define PAUSE_S 600              // a pause lasts 10 minutes
#define PAUSE_HOLD_MS 1500       // hold BOOT this long to start one
unsigned long pauseStartMs = 0;  // 0 = no pause running
bool pauseRunning() { return pauseStartMs != 0; }
unsigned long pauseDoneMs = 0;   // when the last pause finished (for the "well done" glow)
uint32_t pauseStartUnix = 0;
PauseLog pauseLog;

void loadPauseLog() {
  prefs.begin("skystrip", true);
  if (prefs.getBytesLength("pauselog") == sizeof(pauseLog)) prefs.getBytes("pauselog", &pauseLog, sizeof(pauseLog));
  prefs.end();
}

void startPause() {
  if (pauseStartMs) return;
  pauseStartMs = millis(); if (!pauseStartMs) pauseStartMs = 1;
  double t = nowUnix();
  pauseStartUnix = t > 1.6e9 ? (uint32_t)t : 0;  // only log once the clock is set
  pauseDoneMs = 0;
}

void endPause() {
  if (!pauseStartMs) return;
  uint32_t secs = min<uint32_t>((millis() - pauseStartMs) / 1000, PAUSE_S);
  pauseStartMs = 0;
  pauseDoneMs = millis(); if (!pauseDoneMs) pauseDoneMs = 1;
  if (!pauseStartUnix || secs < 5) return;  // ignore accidental presses
  if (pauseLog.count == PAUSE_LOG_MAX) {
    memmove(pauseLog.start, pauseLog.start + 1, sizeof(uint32_t) * (PAUSE_LOG_MAX - 1));
    memmove(pauseLog.secs, pauseLog.secs + 1, sizeof(uint16_t) * (PAUSE_LOG_MAX - 1));
    pauseLog.count--;
  }
  pauseLog.start[pauseLog.count] = pauseStartUnix; pauseLog.secs[pauseLog.count] = secs; pauseLog.count++;
  prefs.begin("skystrip", false); prefs.putBytes("pauselog", &pauseLog, sizeof(pauseLog)); prefs.end();
}

void sendPauseStatus() {
  String j; j.reserve(64 + pauseLog.count * 20);
  j += "{\"active\":"; j += pauseStartMs ? "true" : "false";
  j += ",\"elapsed\":"; j += pauseStartMs ? (millis() - pauseStartMs) / 1000.0f : 0;
  j += ",\"full\":"; j += PAUSE_S; j += ",\"log\":[";
  for (int i = 0; i < pauseLog.count; i++) {
    if (i) j += ',';
    j += '['; j += pauseLog.start[i]; j += ','; j += pauseLog.secs[i]; j += ']';
  }
  j += "]}";
  server.send(200, "application/json", j);
}

// Only sync pages that know this boot's key (shown to logged-in pages) may
// drive the strip.
extern char liveKey[17];
uint32_t liveAuthed = 0;  // bit per WebSocket client
void onLive(uint8_t num, WStype_t type, uint8_t* data, size_t len) {
  if (type == WStype_CONNECTED) {
    String url((const char*)data, len);
    if (num < 32 && liveKey[0] && url.indexOf(String("k=") + liveKey) >= 0) liveAuthed |= 1UL << num;
    else live.disconnect(num);
  } else if (type == WStype_DISCONNECTED) {
    if (num < 32) liveAuthed &= ~(1UL << num);
  } else if (type == WStype_BIN && num < 32 && (liveAuthed >> num & 1) && len == sizeof(liveFrame)) {
    memcpy(liveFrame, data, len); liveAt = millis();
  }
}

// ---------------------------------------------------------------- modes
enum Mode : uint8_t { MODE_SKY = 0, MODE_MOVIE = 1, MODE_OFF = 2 };
const char* MODE_NAMES[] = {"sky", "movie", "off"};
volatile uint8_t mode = MODE_SKY;
volatile uint8_t movieLevel = 80;  // 5..100 percent of MOVIE_CAP
volatile uint8_t movieSceneId = 1; // see movieScene(): 0 warm, 1 cinema, 2 sunset, 3 ocean, 4 rainbow, 5 red
const char* SCENE_NAMES[] = {"warm", "cinema", "sunset", "ocean", "rainbow", "red", "custom"};
const uint8_t SCENE_CUSTOM = MOVIE_SCENES;  // one solid colour, chosen by voice ("Alexa, set Sky Strip to green")
RGB customColour = {255, 0, 0};
float modeFade[3] = {1, 0, 0};     // cross-fade weights so switching is smooth

void saveMode() {
  prefs.begin("skystrip", false);
  prefs.putUChar("mode", mode); prefs.putUChar("movie2", movieLevel); prefs.putUChar("scene", movieSceneId);
  uint8_t cc[3] = {(uint8_t)customColour.r, (uint8_t)customColour.g, (uint8_t)customColour.b};
  prefs.putBytes("custom", cc, 3);
  prefs.end();
}

// ---------------------------------------------------------------- settings
Settings cfg;

void loadSettings() {
  prefs.begin("skystrip", true);
  cfg.lat = prefs.getDouble("lat", cfg.lat);
  cfg.lon = prefs.getDouble("lon", cfg.lon);
  cfg.radiusKm = prefs.getFloat("radius", cfg.radiusKm);
  cfg.facingDeg = prefs.getFloat("facing", cfg.facingDeg);
  mode = prefs.getUChar("mode", MODE_SKY) % 3;
  movieLevel = constrain(prefs.getUChar("movie2", 80), 5, 100);
  movieSceneId = prefs.getUChar("scene", 1) % (MOVIE_SCENES + 1);
  uint8_t cc[3];
  if (prefs.getBytes("custom", cc, 3) == 3) customColour = RGB{(float)cc[0], (float)cc[1], (float)cc[2]};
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
Storm storm;
IssPoint issTrack[10]; int issCount = 0;
volatile bool online = false;

// over-the-air updates
enum UpdState : uint8_t { UPD_IDLE, UPD_CHECKING, UPD_INSTALLING, UPD_FAILED };
volatile uint8_t updState = UPD_IDLE;
volatile bool updateRequested = false;
char latestVersion[16] = "";
char latestSig[160] = "";      // base64 DER ECDSA signature of firmware.bin
uint32_t latestSize = 0;

// ---------------------------------------------------------------- access control
// Optional password for the control pages (HTTP Basic auth, user "sky"), a
// per-boot key for the sync WebSocket, and a custom header on every change so
// other websites open in the browser can't send commands to the strip.
char password[33] = "";
char liveKey[17] = "";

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
// Ask the site which version is current.
bool checkForUpdate() {
  updState = UPD_CHECKING;
  JsonDocument doc;
  bool ok = getJson(UPDATE_MANIFEST, doc, nullptr);
  if (ok) {
    strlcpy(latestVersion, doc["version"] | "", sizeof latestVersion);
    strlcpy(latestSig, doc["sig"] | "", sizeof latestSig);
    latestSize = doc["size"] | 0;
  }
  updState = UPD_IDLE;
  return ok;
}
bool updateAvailable() { return latestVersion[0] && strcmp(latestVersion, FW_VERSION) != 0; }

// Check a SHA-256 hash against the published signature.
bool signatureOk(const uint8_t hash[32]) {
  uint8_t sig[128]; size_t sigLen = 0;
  if (mbedtls_base64_decode(sig, sizeof sig, &sigLen, (const uint8_t*)latestSig, strlen(latestSig)) != 0) return false;
  mbedtls_pk_context pk; mbedtls_pk_init(&pk);
  bool ok = mbedtls_pk_parse_public_key(&pk, (const uint8_t*)UPDATE_PUBKEY, sizeof(UPDATE_PUBKEY)) == 0 &&
            mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, 32, sig, sigLen) == 0;
  mbedtls_pk_free(&pk);
  return ok;
}

// Download the new app image into the spare slot while hashing it, and only
// switch to it if its signature checks out. The board restarts on success.
void installUpdate() {
  updState = UPD_INSTALLING;
  Serial.printf("[update] %s -> %s\n", FW_VERSION, latestVersion);
  bool ok = false;
  if (latestSig[0] && latestSize > 100000) {
    WiFiClientSecure client; client.setInsecure();  // authenticity comes from the signature, not the connection
    HTTPClient http; http.setTimeout(30000); http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (http.begin(client, UPDATE_BIN) && http.GET() == 200 && (uint32_t)http.getSize() == latestSize &&
        Update.begin(latestSize)) {
      mbedtls_sha256_context sha; mbedtls_sha256_init(&sha); mbedtls_sha256_starts(&sha, 0);
      WiFiClient* in = http.getStreamPtr();
      static uint8_t buf[2048]; uint32_t got = 0; unsigned long last = millis();
      while (got < latestSize && millis() - last < 20000) {
        size_t n = in->readBytes(buf, min<uint32_t>(sizeof buf, latestSize - got));
        if (!n) { delay(5); continue; }
        mbedtls_sha256_update(&sha, buf, n);
        if (Update.write(buf, n) != n) break;
        got += n; last = millis();
      }
      uint8_t hash[32]; mbedtls_sha256_finish(&sha, hash); mbedtls_sha256_free(&sha);
      if (got == latestSize && signatureOk(hash)) ok = Update.end(true);
      else { Serial.println("[update] rejected: incomplete or signature mismatch"); Update.abort(); }
    }
    http.end();
  }
  if (ok) { Serial.println("[update] verified, restarting"); delay(300); ESP.restart(); }
  updState = UPD_FAILED;
}

bool pauseRunning();
bool liveActive();

void networkTask(void*) {
  unsigned long nextPlanes = 0, nextStorm = 0, nextIss = 0, nextUpdate = 60000UL;
  for (;;) {
    online = WiFi.status() == WL_CONNECTED && time(nullptr) > 1700000000;
    unsigned long ms = millis();
    if (online) {
      if (ms >= nextPlanes) nextPlanes = ms + (fetchPlanes() ? 180000UL : 60000UL);
      if (ms >= nextStorm) nextStorm = ms + (fetchStorm() ? 600000UL : 120000UL);
      if (ms >= nextIss) nextIss = ms + (fetchIss() ? (issNear ? 50000UL : 240000UL) : 120000UL);
      // updates: on request, or by themselves every 6 h when nothing is running
      if (updateRequested || ms >= nextUpdate) {
        bool asked = updateRequested;
        updateRequested = false;
        nextUpdate = ms + (checkForUpdate() ? UPDATE_EVERY_MS : 600000UL);
        if (updateAvailable() && (asked || (!pauseRunning() && !liveActive()))) installUpdate();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// ---------------------------------------------------------------- lightning scheduler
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

// ---------------------------------------------------------------- control page
const char PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Sky Strip</title><style>
body{margin:0;background:#fff;color:#111;font:16px/1.4 "Helvetica Neue",Helvetica,Arial,sans-serif}
main{max-width:420px;padding:24px 20px}h1{font-size:15px;margin:0 0 18px;border-bottom:1px solid #111;padding-bottom:10px}
.seg{display:flex}.seg button{flex:1;font:inherit;padding:16px 10px;border:1px solid #111;background:#fff;color:#111;text-align:left}
.seg button+button{border-left:0}.seg button.on{background:#111;color:#fff}
.sc{display:grid;grid-template-columns:1fr 1fr;gap:8px}.sc button{font:inherit;font-size:14px;padding:0;border:1px solid #111;background:#fff;color:#111;text-align:left}
.sc button i{display:block;height:34px}.sc button span{display:block;padding:8px 10px}.sc button.on{outline:3px solid #111;outline-offset:1px}
label{display:block;font-size:12px;color:#6E6E73;margin:22px 0 8px}input[type=range]{width:100%;accent-color:#FF4F00}
p{font-size:13px;color:#6E6E73;margin:18px 0 0}</style></head><body><main><h1>Sky Strip</h1>
<div class="seg"><button data-m="sky">Sky</button><button data-m="movie">Movie</button><button data-m="off">Off</button></div>
<label>Movie colours</label><div class="sc">
<button data-s="cinema"><i style="background:linear-gradient(90deg,#0a28ff,#8c14ff,#ff0f96)"></i><span>Cinema</span></button>
<button data-s="sunset"><i style="background:linear-gradient(90deg,#ff5500,#ff145a,#8214d2)"></i><span>Sunset</span></button>
<button data-s="ocean"><i style="background:linear-gradient(90deg,#00d2aa,#0046ff,#3200d2)"></i><span>Ocean</span></button>
<button data-s="warm"><i style="background:#ff7319"></i><span>Warm</span></button>
<button data-s="red"><i style="background:linear-gradient(90deg,#ff0028,#ff0000,#ff1c00)"></i><span>Red</span></button>
<button data-s="rainbow"><i style="background:linear-gradient(90deg,red,#ff0,lime,cyan,blue,#f0f)"></i><span>Rainbow</span></button>
</div>
<label for="lv">Movie brightness</label><input id="lv" type="range" min="5" max="100">
<p><a href="/pause" style="color:#111">Pause button (breathing light) →</a></p>
<p><a href="/sync" style="color:#111">Movie &amp; music sync →</a></p>
<p id="ip"></p>
<p id="ver"></p>
<div style="border:1px solid #FF4F00;padding:12px 14px;margin-top:18px;font-size:14px"><span id="pw"></span>
<form id="pwf" style="margin-top:10px;display:none;gap:8px"><input id="pwn" type="password" minlength="6" maxlength="32" placeholder="New password (6+ characters)" autocomplete="new-password" style="flex:1;font:inherit;padding:8px;border:1px solid #111">
<button style="font:inherit;border:1px solid #111;background:#111;color:#fff;padding:8px 12px">Save</button></form>
<span id="pwm" style="display:block;font-size:12px;color:#6E6E73;margin-top:6px"></span></div>
<p>Sky: planes, lightning and the ISS. Movie: slow-moving colours, no flashes. Tapping a colour switches to Movie. The BOOT button on the board also cycles the modes.</p>
<p><b>Alexa:</b> say "Alexa, discover devices". Then "Alexa, turn on Sky Strip", "set Sky Strip to red" or "to 40 percent", and "turn on Sky Radar" for planes and weather.</p>
</main><script>
const b=[...document.querySelectorAll("[data-m]")],sc=[...document.querySelectorAll("[data-s]")],lv=document.getElementById("lv");
const show=s=>{b.forEach(x=>x.classList.toggle("on",x.dataset.m===s.mode));sc.forEach(x=>x.classList.toggle("on",x.dataset.s===s.scene));lv.value=s.movie;
const v=document.getElementById("ver");
v.innerHTML=s.update==="installing"?"<b>Updating… keep it plugged in (1 min)</b>":s.update==="checking"?"Version "+s.version+" · checking for updates…":
 s.latest&&s.latest!==s.version?'Version '+s.version+' · <button id="up" style="font:inherit;border:1px solid #111;background:#111;color:#fff;padding:6px 10px">Update to '+s.latest+'</button>':
 "Version "+s.version+(s.update==="failed"?" · last update failed, try again":" · up to date")+' · <a href="#" id="chk" style="color:#6E6E73">check now</a>';
const up=document.getElementById("up"),chk=document.getElementById("chk");
if(up)up.onclick=()=>fetch("/update",H).then(()=>setTimeout(poll,1500));
if(chk)chk.onclick=e=>{e.preventDefault();fetch("/update",H).then(()=>setTimeout(poll,1500))};
const pw=document.getElementById("pw");
pw.innerHTML=s.locked?'Locked with a password ✓ · <a href="#" id="pwc" style="color:#6E6E73">change</a>':
 '<b>Set a password</b> so only you can control this strip and see your pause history.';
document.getElementById("pwf").style.display=s.locked?"none":"flex";
const pwc=document.getElementById("pwc");if(pwc)pwc.onclick=e=>{e.preventDefault();document.getElementById("pwf").style.display="flex"};
if(s.update==="installing"||s.update==="checking")setTimeout(poll,3000);
if(s.ip)document.getElementById("ip").innerHTML='Faster link: <a href="http://'+s.ip+'/">http://'+s.ip+'/</a> (bookmark it)'};
const H={method:"POST",headers:{"X-Sky":"1"}};
const send=q=>fetch("/set?"+q,H).then(r=>r.json()).then(show);
document.getElementById("pwf").onsubmit=e=>{e.preventDefault();const v=document.getElementById("pwn").value;
 fetch("/password?new="+encodeURIComponent(v),H).then(r=>r.ok?r.json():r.text().then(t=>{throw t})).then(s=>{
  document.getElementById("pwm").textContent="Saved. Your browser will ask for it: user name sky, and this password. Forgot it? Hold BOOT for 3 s while plugging in, then redo setup.";show(s)})
 .catch(t=>document.getElementById("pwm").textContent=typeof t==="string"?t:"Couldn't save")};
const poll=()=>fetch("/status").then(r=>r.json()).then(show).catch(()=>setTimeout(poll,3000));
poll();
b.forEach(x=>x.onclick=()=>send("mode="+x.dataset.m));
sc.forEach(x=>x.onclick=()=>send("mode=movie&scene="+x.dataset.s));
let busy=0,want=0;
const pushLv=()=>{if(busy){want=1;return}busy=1;want=0;send("movie="+lv.value).finally(()=>{busy=0;if(want)pushLv()})};
lv.oninput=pushLv;
</script></body></html>)HTML";

void sendStatus() {
  static const char* UPD[] = {"idle", "checking", "installing", "failed"};
  char json[288];
  snprintf(json, sizeof json,
           "{\"mode\":\"%s\",\"movie\":%u,\"scene\":\"%s\",\"version\":\"%s\",\"ip\":\"%s\",\"latest\":\"%s\",\"update\":\"%s\",\"locked\":%s,\"key\":\"%s\"}",
           MODE_NAMES[mode], movieLevel, SCENE_NAMES[movieSceneId], FW_VERSION, WiFi.localIP().toString().c_str(),
           latestVersion, UPD[updState], password[0] ? "true" : "false", liveKey);
  server.send(200, "application/json", json);
}

bool allowed() {  // password check for every page and request
  if (!password[0] || server.authenticate("sky", password)) return true;
  server.requestAuthentication(BASIC_AUTH, "Sky Strip", "Wrong password");
  return false;
}
bool allowedChange() {  // changes must also come from our own pages
  if (!allowed()) return false;
  if (!server.hasHeader("X-Sky")) { server.send(403, "text/plain", "Forbidden"); return false; }
  return true;
}
void loadPassword() {
  prefs.begin("skystrip", true); prefs.getString("pw", password, sizeof password); prefs.end();
  snprintf(liveKey, sizeof liveKey, "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
}

Espalexa espalexa;
EspalexaDevice *alexaStrip, *alexaSky;

void onAlexaStrip(EspalexaDevice* d) {
  switch (d->getLastChangedProperty()) {
    case EspalexaDeviceProperty::off: mode = MODE_OFF; break;
    case EspalexaDeviceProperty::hs:
    case EspalexaDeviceProperty::xy:
    case EspalexaDeviceProperty::ct:
      customColour = RGB{(float)d->getR(), (float)d->getG(), (float)d->getB()};
      movieSceneId = SCENE_CUSTOM;
      mode = MODE_MOVIE;
      break;
    case EspalexaDeviceProperty::bri:
      movieLevel = constrain(d->getPercent(), 5, 100);
      mode = MODE_MOVIE;
      break;
    default: mode = MODE_MOVIE; break;  // "turn on"
  }
  if (alexaSky) alexaSky->setValue(mode == MODE_SKY ? 255 : 0);
  saveMode();
}

void onAlexaSky(EspalexaDevice* d) {
  mode = d->getValue() ? MODE_SKY : MODE_OFF;
  if (alexaStrip) alexaStrip->setValue(0);
  saveMode();
}

void startControlPage() {
  const char* hdrs[] = {"X-Sky", "Authorization"};
  server.collectHeaders(hdrs, 2);
  server.on("/", HTTP_GET, []() { if (allowed()) server.send_P(200, "text/html", PAGE); });
  server.on("/status", HTTP_GET, []() { if (allowed()) sendStatus(); });
  server.on("/update", HTTP_POST, []() { if (allowedChange()) { updateRequested = true; sendStatus(); } });
  server.on("/password", HTTP_POST, []() {
    if (!allowedChange()) return;
    String pw = server.arg("new");
    if (pw.length() < 6 || pw.length() > 32) { server.send(400, "text/plain", "Use 6 to 32 characters"); return; }
    strlcpy(password, pw.c_str(), sizeof password);
    prefs.begin("skystrip", false); prefs.putString("pw", password); prefs.end();
    sendStatus();
  });
  server.on("/pause", HTTP_GET, []() { if (allowed()) server.send_P(200, "text/html", PAUSE_PAGE); });
  server.on("/pause/status", HTTP_GET, []() { if (allowed()) sendPauseStatus(); });
  server.on("/pause/start", HTTP_POST, []() { if (allowedChange()) { startPause(); sendPauseStatus(); } });
  server.on("/pause/stop", HTTP_POST, []() { if (allowedChange()) { endPause(); sendPauseStatus(); } });
  server.on("/sync", HTTP_GET, []() { if (allowed()) server.send_P(200, "text/html", SYNC_PAGE); });
  server.on("/favicon.ico", HTTP_GET, []() { server.send(204); });  // browsers ask for it; answer instantly
  server.onNotFound([]() {  // Alexa's Hue-style calls land here
    if (!espalexa.handleAlexaApiCall(server.uri(), server.arg(0))) server.send(404, "text/plain", "Not found");
  });
  server.on("/set", HTTP_POST, []() {
    if (!allowedChange()) return;
    if (server.hasArg("mode")) {
      String m = server.arg("mode");
      for (uint8_t i = 0; i < 3; i++) if (m == MODE_NAMES[i]) mode = i;
    }
    if (server.hasArg("movie")) movieLevel = constrain(server.arg("movie").toInt(), 5, 100);
    if (server.hasArg("scene")) {
      String sc = server.arg("scene");
      for (uint8_t i = 0; i < MOVIE_SCENES; i++) if (sc == SCENE_NAMES[i]) movieSceneId = i;
    }
    saveMode();
    sendStatus();
  });
  // Alexa: "Sky Strip" is a colour light (on = Movie mode, brightness, any
  // colour); "Sky Radar" switches to the planes-and-weather Sky mode.
  // Voice control is open to devices on the home Wi-Fi (Alexa can't send the
  // password), but it can only switch the lights, nothing else.
  alexaStrip = new EspalexaDevice("Sky Strip", onAlexaStrip, EspalexaDeviceType::extendedcolor, mode == MODE_MOVIE ? 255 : 0);
  alexaSky = new EspalexaDevice("Sky Radar", onAlexaSky, EspalexaDeviceType::onoff, mode == MODE_SKY ? 255 : 0);
  espalexa.addDevice(alexaStrip);
  espalexa.addDevice(alexaSky);
  if (!espalexa.begin(&server)) server.begin();
  live.begin();
  live.onEvent(onLive);
  if (MDNS.begin("sky-strip")) MDNS.addService("http", "tcp", 80);
}

// BOOT button: a short press cycles Sky -> Movie -> Off (or ends a running
// pause early); holding it for 1.5 s starts a pause.
void checkButton() {
  static bool wasDown = false, held = false; static unsigned long downAt = 0;
  bool down = digitalRead(BOOT_PIN) == LOW;
  if (down && !wasDown) { downAt = millis(); held = false; }
  if (down && !held && millis() - downAt >= PAUSE_HOLD_MS) { held = true; startPause(); }
  if (!down && wasDown && !held && millis() - downAt > 40) {
    if (pauseStartMs) endPause();
    else { mode = (mode + 1) % 3; saveMode(); }
  }
  wasDown = down;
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
  wm.setAPCallback([](WiFiManager*) {
    WiFi.setTxPower(WIFI_TX_POWER);
    Serial.println("[setup] access point Sky-Strip-Setup is up, open 192.168.4.1");
  });
  wm.setConfigPortalTimeout(600);
  bool saved = false;
  wm.setSaveParamsCallback([&]() { saved = true; });
  wm.setSaveConfigCallback([&]() { saved = true; });
  // With Wi-Fi already saved, never open the setup network on its own (e.g.
  // while the router restarts): a neighbour could join it and take the strip
  // over. Keep retrying instead; hold BOOT at power-on to really redo setup.
  bool savedWifi = wm.getWiFiIsSaved();
  if (!force && savedWifi) wm.setEnableConfigPortal(false);
  showStatus(0, 0, 40);  // blue = waiting for setup / connecting
  bool ok = force ? wm.startConfigPortal("Sky-Strip-Setup") : wm.autoConnect("Sky-Strip-Setup");
  if (!ok && !force && savedWifi) {
    Serial.println("[wifi] saved network not reachable, retrying in 20 s");
    showStatus(30, 10, 0); delay(20000); ESP.restart();
  }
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
  delay(1500);  // give the USB serial port time to appear so the first lines aren't lost
  Serial.println("\n[boot] Sky Strip " FW_VERSION);
  pinMode(BOOT_PIN, INPUT_PULLUP);
  strip.begin(); strip.setBrightness(255); strip.clear(); strip.show();
  lock = xSemaphoreCreateMutex();
  loadSettings();
  loadPauseLog();
  loadPassword();

  // Hold BOOT for 3 s at power-on to redo setup.
  bool reset = false;
  if (digitalRead(BOOT_PIN) == LOW) {
    unsigned long t = millis();
    while (digitalRead(BOOT_PIN) == LOW && millis() - t < 3000) { showStatus(40, 0, 0); delay(50); }
    reset = millis() - t >= 3000;
  }
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_TX_POWER);
  if (reset) { prefs.begin("skystrip", false); prefs.remove("pw"); prefs.end(); password[0] = 0; }  // forgot it? redo setup
  runSetupPortal(reset);
  WiFi.setTxPower(WIFI_TX_POWER);
  Serial.printf("[wifi] connected, IP %s\n", WiFi.localIP().toString().c_str());
  // Wi-Fi power saving makes the board answer the control page hundreds of ms
  // late (or time out). It is always on USB power, so keep the radio awake.
  WiFi.setSleep(false);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  showStatus(0, 30, 0);  // green = connected
  delay(800);
  startControlPage();
  for (int i = 0; i < 3; i++) modeFade[i] = i == mode ? 1 : 0;
  xTaskCreate(networkTask, "net", 12288, nullptr, 1, nullptr);
}

// ---------------------------------------------------------------- render loop (~50 fps)
RGB leds[NUM_LEDS];

void loop() {
  espalexa.loop();  // also serves the web pages
  live.loop();
  checkButton();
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

  // cross-fade between modes over about half a second
  for (int i = 0; i < 3; i++) modeFade[i] += ((i == mode ? 1.0f : 0.0f) - modeFade[i]) * 0.08f;
  float movieCap = MOVIE_CAP * movieLevel / 100.0f;
  float tm = millis() / 1000.0f;
  static uint8_t out[NUM_LEDS * 3];
  for (int i = 0; i < NUM_LEDS; i++) {
    RGB m = movieSceneId == SCENE_CUSTOM ? customColour : movieScene(movieSceneId, i, NUM_LEDS, tm);
    float edge = movieEdge(i, NUM_LEDS);
    float ks = modeFade[MODE_SKY], km = modeFade[MODE_MOVIE] * edge;
    out[i * 3]     = (uint8_t)(toByte(leds[i].r, BRIGHTNESS_CAP) * ks + toByte(m.r, movieCap) * km + 0.5f);
    out[i * 3 + 1] = (uint8_t)(toByte(leds[i].g, BRIGHTNESS_CAP) * ks + toByte(m.g, movieCap) * km + 0.5f);
    out[i * 3 + 2] = (uint8_t)(toByte(leds[i].b, BRIGHTNESS_CAP) * ks + toByte(m.b, movieCap) * km + 0.5f);
  }
  // screen + music sync: cross-fade to the streamed frame while it keeps arriving
  static float liveMix = 0;
  liveMix += ((liveActive() ? 1.0f : 0.0f) - liveMix) * 0.3f;
  if (liveMix > 0.003f) {
    // The sync page already shapes brightness for the eye, so frames are shown
    // as sent (no gamma), at full range; its own slider sets the brightness.
    for (int i = 0; i < NUM_LEDS * 3; i++)
      out[i] = (uint8_t)(out[i] * (1 - liveMix) + liveFrame[i] * (MOVIE_CAP / 255.0f) * liveMix + 0.5f);
  }
  // pause: a breathing light takes over the whole strip, then a short warm
  // "well done" glow when it finishes
  if (pauseStartMs && millis() - pauseStartMs >= PAUSE_S * 1000UL) endPause();
  static float pauseMix = 0;
  pauseMix += ((pauseStartMs ? 1.0f : 0.0f) - pauseMix) * 0.05f;
  float doneT = pauseDoneMs ? (millis() - pauseDoneMs) / 1000.0f : 99;
  if (pauseMix > 0.003f || doneT < 6) {
    float bt = pauseStartMs ? (millis() - pauseStartMs) / 1000.0f : 0;
    float level = breathLevel(bt);
    float centre = NUM_LEDS * 0.4f;  // middle of the part across the top of the monitor
    float glow = doneT < 6 ? sinf(doneT / 6 * 3.14159f) : 0;
    for (int i = 0; i < NUM_LEDS; i++) {
      float k = breathBand(i, centre, centre, level) * pauseMix;
      RGB c{40 * k + 255 * glow * 0.8f, 160 * k + 170 * glow * 0.8f, 255 * k + 60 * glow * 0.8f};
      float keep = 1 - max(pauseMix, glow);
      out[i * 3]     = (uint8_t)min(255.0f, out[i * 3] * keep + toByte(c.r, 200) + 0.5f);
      out[i * 3 + 1] = (uint8_t)min(255.0f, out[i * 3 + 1] * keep + toByte(c.g, 200) + 0.5f);
      out[i * 3 + 2] = (uint8_t)min(255.0f, out[i * 3 + 2] * keep + toByte(c.b, 200) + 0.5f);
    }
  }
  // installing an update: a slow purple dot so you know not to unplug it
  if (updState == UPD_INSTALLING) {
    memset(out, 0, sizeof(out));
    int p = (millis() / 80) % NUM_LEDS;
    out[p * 3] = 60; out[p * 3 + 2] = 120;
  }
  float ps = powerScale(out, NUM_LEDS * 3, MAX_STRIP_MA);
  for (int i = 0; i < NUM_LEDS; i++)
    strip.setPixelColor(i, out[i * 3] * ps, out[i * 3 + 1] * ps, out[i * 3 + 2] * ps);
  strip.show();
  delay(12);  // ~60 fps, keeps screen sync responsive
}
