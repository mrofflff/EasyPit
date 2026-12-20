// EasyPit: finds the pit crew's own count of the fuel (v0.37.0), so a press of the pit button can end it and the crew finishes the
// stop the way it does by itself: hose off, the go sign, the car let down and "stop done" from the crew.
//
// Why: the crew is a script. It reads the litres to put in once (#0) and then counts them itself, one step (#36) per frame; nothing
// the game answers can shorten that count (dev notes 2026-12-13, tests G and I; "UpdateStrategy" is ignored). Until v0.36.0 the mod
// therefore ended a stop itself, and the crew on the screen went on fuelling a car that had already left.
//
// How: the script's values are 16 bytes, the type at +1 (3 = number), the contents at +8 (crew_log.h). The value a fuel step hands to
// the game sits in the script's own memory, where its other values are too. So at every fuel step of the player's crew this looks at
// the memory around that value for a number that is exactly the crew's litres so far (the sum of its steps) or exactly what is left
// of the litres it read (#0 minus that sum), within a fraction of one step. A place that does that kConfirm steps in a row is the count;
// nothing else in the script follows the fuel like that. A time count (seconds instead of litres) is only noted for the log, never
// written: a clock may also time the tyres, and the crew must never be faster than alone.
//
// Ending the count: the number the script would reach by itself, the litres it read (or 0 for what is left). It is written only in the
// crew's own thread, right before the next fuel step, and only if the place still holds what it should. If the crew is still fuelling
// after that (crew_stop.h, count_ended), or nothing was found, the mod ends the stop as before. Pure C++, tested offline.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace pitmod
{
    class FuelCount
    {
    public:
        // Window around the fuel step's value, in bytes: below it, where a script keeps the values it made earlier, and a little above.
        static constexpr size_t kBelow = 0x800, kAbove = 0x200, kSize = kBelow + kAbove;
        static constexpr int kConfirm = 10;         // fuel steps in a row
        static constexpr int kGiveUp = 40;          // no count after this many steps: not found in this stop

        enum class Kind : uint8_t { none, added, left };

        void reset();                               // a new stop (#24)
        void target(float litres);                  // the crew's #0 answer: what it will count to
        // One fuel step of the player's crew: where its value is, a copy of the memory from at - kBelow (size bytes, may be shorter
        // than kSize if not all of it could be read; then from - at gives where it starts), and the crew's own litres for this step.
        void step(uintptr_t at, uintptr_t from, const uint8_t *window, size_t size, float litres);

        bool found() const { return m_kind != Kind::none; }
        bool given_up() const { return !found() && m_steps >= kGiveUp; }
        Kind kind() const { return m_kind; }
        uintptr_t address() const { return m_address; }     // of the float (the value's +8)
        float expected() const;                     // what the place should hold now (after the last step seen)
        float end_value() const;                    // what ends the count
        float sum() const { return m_sum; }
        float litres() const { return m_target; }
        int steps() const { return m_steps; }
        // For the dev log: what was found, or the places that followed the fuel in some other way (a time count), or nothing.
        std::string describe() const;

    private:
        struct Place
        {
            int added = 0, left = 0, other = 0, other0 = 0;     // steps in a row; other: in step with this step, other0: the one before
            float last = 0, ratio = 0, ratio0 = 0;
            bool seen = false;
        };
        static constexpr size_t kPlaces = kSize / 4;
        Place m_places[kPlaces];
        uintptr_t m_from = 0, m_at = 0;             // window of the last step
        float m_target = 0, m_sum = 0, m_last_step = 0;
        int m_steps = 0, m_moved = 0;
        Kind m_kind = Kind::none;
        uintptr_t m_address = 0;
    };
}
