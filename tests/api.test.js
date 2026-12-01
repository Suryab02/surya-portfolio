// Tests for the Flight Shadows serverless functions (api/aircraft.js, api/storm.js).
// Run with `npm test`. Upstream APIs are mocked, so these never hit the network.
import { test, beforeEach } from "node:test";
import assert from "node:assert/strict";
import aircraftHandler, { normalize } from "../api/aircraft.js";
import stormHandler, { parseStorms, ringKm, offset } from "../api/storm.js";

// Minimal stand-in for Vercel's response object.
function fakeRes() {
  return {
    statusCode: 0, headers: {}, body: null,
    status(c) { this.statusCode = c; return this; },
    setHeader(k, v) { this.headers[k.toLowerCase()] = v; },
    json(o) { this.body = o; return this; },
  };
}
const ok = (body) => ({ ok: true, status: 200, json: async () => body });
const fail = (status) => ({ ok: false, status, json: async () => ({}) });

let calls;
beforeEach(() => { calls = []; });
function mockFetch(byHost) {
  globalThis.fetch = async (url) => {
    const host = new URL(url).host;
    calls.push(host);
    return byHost[host] ? byHost[host](url) : fail(404);
  };
}

const plane = (over = {}) => ({ hex: "800abc", flight: "AIC502  ", lat: 17.47, lon: 78.46, alt_baro: 4500, gs: 210, track: 95, seen_pos: 0.4, ...over });

// ---------------------------------------------------------------- aircraft
test("normalize converts units and drops ground traffic and planes without a position", () => {
  const out = normalize({ now: 1_700_000_000_000, ac: [
    plane(),
    plane({ hex: "g", alt_baro: "ground" }),
    plane({ hex: "nopos", lat: undefined }),
    plane({ hex: "old", seen_pos: 45 }),
  ] });
  assert.equal(out.length, 1);
  assert.equal(out[0].callsign, "AIC502");
  assert.ok(Math.abs(out[0].alt_m - 1371.6) < 0.01);       // 4500 ft
  assert.ok(Math.abs(out[0].speed_ms - 108.03) < 0.01);    // 210 kt
  assert.equal(out[0].t, 1_700_000_000 - 0.4);              // "now" in ms is handled
});

test("normalize accepts adsb.fi's shape (aircraft[], now in seconds)", () => {
  const out = normalize({ now: 1_700_000_000, aircraft: [plane()] });
  assert.equal(out.length, 1);
  assert.equal(out[0].t, 1_700_000_000 - 0.4);
});

test("aircraft: uses adsb.lol when it answers", async () => {
  mockFetch({ "api.adsb.lol": () => ok({ now: Date.now(), ac: [plane()] }) });
  const res = fakeRes();
  await aircraftHandler({ query: { lat: "10.00", lon: "10.00", r: "20" } }, res);
  assert.equal(res.statusCode, 200);
  assert.equal(res.body.source, "adsb.lol");
  assert.equal(res.body.aircraft.length, 1);
  assert.deepEqual(calls, ["api.adsb.lol"]);
});

test("aircraft: a repeat request within 15 s is served from memory", async () => {
  mockFetch({ "api.adsb.lol": () => ok({ now: Date.now(), ac: [plane()] }) });
  await aircraftHandler({ query: { lat: "11.00", lon: "11.00" } }, fakeRes());
  const res = fakeRes();
  await aircraftHandler({ query: { lat: "11.001", lon: "10.999" } }, res); // rounds to the same key
  assert.equal(res.statusCode, 200);
  assert.deepEqual(calls, ["api.adsb.lol"]);
});

test("aircraft: falls back to adsb.fi when adsb.lol is rate-limited", async () => {
  mockFetch({
    "api.adsb.lol": () => fail(429),
    "opendata.adsb.fi": () => ok({ now: Date.now() / 1000, aircraft: [plane()] }),
  });
  const res = fakeRes();
  await aircraftHandler({ query: { lat: "12.00", lon: "12.00" } }, res);
  assert.equal(res.statusCode, 200);
  assert.equal(res.body.source, "adsb.fi");
  assert.deepEqual(calls, ["api.adsb.lol", "opendata.adsb.fi"]);
});

test("aircraft: when every source fails, serves recent planes marked stale", async (t) => {
  mockFetch({ "api.adsb.lol": () => ok({ now: Date.now(), ac: [plane()] }) });
  await aircraftHandler({ query: { lat: "13.00", lon: "13.00" } }, fakeRes());
  t.mock.method(Date, "now", () => Date.prototype.getTime.call(new Date()) + 60_000); // a minute later
  mockFetch({});
  const res = fakeRes();
  await aircraftHandler({ query: { lat: "13.00", lon: "13.00" } }, res);
  assert.equal(res.statusCode, 200);
  assert.equal(res.body.stale, true);
  assert.equal(res.body.aircraft.length, 1);
  assert.match(res.body.error, /adsb\.lol: HTTP 404; adsb\.fi: HTTP 404/);
});

test("aircraft: when every source fails and nothing is cached, returns 502 listing each error", async () => {
  mockFetch({ "api.adsb.lol": () => fail(429), "opendata.adsb.fi": () => fail(503) });
  const res = fakeRes();
  await aircraftHandler({ query: { lat: "14.00", lon: "14.00" } }, res);
  assert.equal(res.statusCode, 502);
  assert.equal(res.body.error, "adsb.lol: HTTP 429; adsb.fi: HTTP 503");
});

test("aircraft: rejects missing or out-of-range coordinates", async () => {
  for (const query of [{}, { lat: "x", lon: "1" }, { lat: "91", lon: "0" }, { lat: "0", lon: "181" }]) {
    const res = fakeRes();
    await aircraftHandler({ query }, res);
    assert.equal(res.statusCode, 400);
  }
});

// ---------------------------------------------------------------- storm
const codes = (list) => list.map((c) => ({ current: { weather_code: c } }));

test("parseStorms maps thunderstorm codes to overhead and compass bearings", () => {
  // order: overhead, N, NE, E, SE, S, SW, W, NW
  const storms = parseStorms(codes([95, 0, 99, 3, 61, 96, 0, 0, 0]), 30);
  assert.deepEqual(storms, [
    { bearing: null, distance_km: 0, severe: false },
    { bearing: 45, distance_km: 30, severe: true },
    { bearing: 180, distance_km: 30, severe: true },
  ]);
});

test("ringKm stays between 15 and 40 km", () => {
  assert.equal(ringKm(2), 15);
  assert.equal(ringKm(20), 30);
  assert.equal(ringKm(100), 40);
});

test("offset moves north and east by the right distance", () => {
  const n = offset(17.44, 78.5, 0, 30);
  assert.ok(Math.abs((n.lat - 17.44) * 110.574 - 30) < 0.01);
  const e = offset(17.44, 78.5, 90, 30);
  assert.ok(Math.abs(e.lat - 17.44) < 1e-9);
  assert.ok(e.lon > 78.5);
});

test("storm: asks Open-Meteo for 9 points and returns the storms it found", async () => {
  let asked;
  globalThis.fetch = async (url) => { asked = new URL(url); return ok(codes([95, 0, 0, 0, 0, 0, 0, 0, 0])); };
  const res = fakeRes();
  await stormHandler({ query: { lat: "17.44", lon: "78.50", r: "20" } }, res);
  assert.equal(res.statusCode, 200);
  assert.equal(asked.searchParams.get("latitude").split(",").length, 9);
  assert.equal(res.body.storms.length, 1);
  assert.match(res.headers["cache-control"], /s-maxage=300/);
});

test("storm: upstream failure returns 502 with the reason", async () => {
  globalThis.fetch = async () => fail(429);
  const res = fakeRes();
  await stormHandler({ query: { lat: "17.44", lon: "78.50" } }, res);
  assert.equal(res.statusCode, 502);
  assert.equal(res.body.error, "HTTP 429 from Open-Meteo");
});
