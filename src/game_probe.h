// EasyPit: read-only test logger for Step 9 (rain forecast) and Step 10 (early release). OFF by default.
//
// The forecast reader is also used for the rain marker (proven in the race of 2026-12-12).
//
// It copies a few values out of the game's memory and writes them to the log. It changes nothing, hooks nothing and
// calls no game function. The addresses come from reading the game's code (dev notes, "Groundwork for Steps 9 and 10") and
// have never been checked in a running game: the log of one test session is meant to prove or disprove them.
// Every read is guarded, and nothing is read unless the code bytes match build 1.6.9.96.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace pitmod::game_probe
{
    struct Slot
    {
        float hour = 0;        // time of day in seconds (named before that was known)
        int type = -1;         // weather type number
        char name[32] = "";
    };

    struct Forecast
    {
        static constexpr int kMaxSlots = 24;
        bool ok = false;
        int count = 0;         // slots the game has; only the first kMaxSlots are read
        Slot slots[kMaxSlots];
        float clock = 0;       // time of day the weather is at
        float rate = 0;        // believed to be the speed of the weather clock
        int now = -1, next = -1;
        float mix = 0;         // 0 = now, 1 = next
        char now_name[32] = "", next_name[32] = "";
    };

    struct Pit
    {
        bool ok = false;
        float tank = 0, capacity = 0;   // litres
        float request_add = 0;          // litres to add, from the pit request
        uint8_t automatic = 0;          // request +0x18: believed "the game's automatic setup is in charge"
        uint8_t refuel = 0;             // request +0x19: believed "add fuel: yes/no"
        float share[4] = {};            // request +0x30: share of the full pressure for each new tyre, FL FR RL RR (0 = not set)
        float auto_add = 0;             // litres to add in the game's automatic setup
        int state = 0;                  // of the stop; 4 = the crew is at work
        float stop_add = 0;             // litres of the running (or last) stop
        bool active = false;            // a stop is being carried out
        float values[5] = {};           // active request +0x0C .. +0x1C; the last one should be the litres to add
        // The car's own pit crew data, copied from its pitcontroller.bin (active request +0x00 .. +0x7C, 4 bytes each). values = [3] to [7].
        // Known: [0] fuel in L/s, [1] how fast the jack goes in m/s, [14] how high (m). [2] is a whole number, probably "all four tyres at once".
        bool crew_ok = false;
        uint32_t crew[32] = {};
        float crew_f(int i) const { float f; std::memcpy(&f, &crew[i], 4); return f; }
    };

    // Pit crew data of one car in the session, the player's or the computer's: every car gets it when it is loaded.
    struct CrewCar
    {
        int number = -1;                // of its crew: car +0x1528, what the crew's script uses
        char folder[96] = "";           // where the game loads the car from, with the car's name in it
        uint32_t crew[32] = {};         // as in Pit
        float f(int i) const { float v; std::memcpy(&v, &crew[i], 4); return v; }
    };
    constexpr int kMaxCars = 64;

    bool verify(const uint8_t *image, size_t image_size);
    int read_crews(const uint8_t *base, CrewCar *out);      // out: room for kMaxCars
    int live_crews(CrewCar *out);                           // the same for the running game; 0 if it is another version
    Forecast read_forecast(const uint8_t *base);
    // The running game: not ok if it is another version or there is no forecast.
    Forecast live_forecast();
    Pit read_pit(const uint8_t *base);
    Pit live_pit();                 // the same for the running game; not ok if it is another version

    // Overlay thread, only in a guarded single-player session while the setting is on.
    void update(uint64_t now_ms, bool in_box);
    void session_over();
}
