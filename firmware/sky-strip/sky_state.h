// Sky Strip: data types shared by the network task and the LED loop.
// Kept in a header because the Arduino build inserts function prototypes at the
// top of the .ino, before any types defined there.
#pragma once
#include <stdint.h>

struct Settings { double lat = 17.44, lon = 78.50; float radiusKm = 20, facingDeg = 0; };
struct Storm { bool overhead = false; bool dir[8] = {}; bool severe = false; };
struct IssPoint { double t, lat, lon, alt; bool sunlit; };
struct FlashTrain { double start = -100; float offsets[4] = {}; float amps[4] = {}; int count = 0; float pos = 0; float dim = 1; bool whole = false; };

// Pause button history, saved on the board: when each pause started and how
// long it lasted. Oldest entries drop off once it is full.
#define PAUSE_LOG_MAX 60
struct PauseLog { uint32_t start[PAUSE_LOG_MAX] = {}; uint16_t secs[PAUSE_LOG_MAX] = {}; uint8_t count = 0; };
