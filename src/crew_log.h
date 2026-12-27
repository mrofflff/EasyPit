// EasyPit: listens to the pit crew during a stop (Step 10), off by default. Listening changes nothing. With the pit button on
// (set_button, also off by default) crew_stop decides what is passed on after a press; before a press that is still everything as it came.
//
// The crew is a script. It asks the game for things through one function, 0x499D80(object, number, result, values), with 48
// numbered requests; the game finds that function through one pointer (0x1FF0E78). We swap that pointer, the way
// game_tyre does for the pit menu, call the game's own function with exactly what came in, and afterwards note the number,
// the values and the answer. Only the player's own crew is noted.
//
// CrewLog (pure C++, tested offline in tests/test_crew_log.cpp) keeps the log readable: the crew asks many things every frame, so
// a request is written when it is new, when its values change (a running number at most every kSlowMs) or after a pause;
// the rest is counted.
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "crew_stop.h"
#if PITMOD_DEV
#include "damage_log.h"
#endif
#include "other_crews.h"
#include "repair_control.h"

namespace pitmod::crew_log
{
    constexpr int kRequests = 48;

    struct Value
    {
        enum class Type : uint8_t { none = 0, boolean = 1, integer = 2, number = 3 } type = Type::none;   // the game's own numbers
        uint32_t bits = 0;
        bool operator==(const Value &o) const { return type == o.type && bits == o.bits; }
    };
    struct Call
    {
        uint64_t ms = 0;
        int request = 0, count = 0;      // count: values that go in
        Value in[3], out;
    };

    int value_count(int request);        // how many values the game reads for a request

    class CrewLog
    {
    public:
        static constexpr uint64_t kSlowMs = 500, kPauseMs = 2000;
        static constexpr size_t kMaxLines = 3000;   // per session

        void add(const Call &c);                    // any thread
        void note(std::string s);                   // a line of our own; always written
        std::vector<std::string> take();            // lines since the last take
        // Car stopped in the box (starts the clock and the counters) / left it (adds the totals).
        void stopped(uint64_t now_ms);
        void left(uint64_t now_ms);
        void reset();
#if PITMOD_DEV
        // v0.47.0 (test D0b, read only): the car's damage from the shared memory, written next to every repair-related request
        // (damage::repair_request) while on; a repair request whose numbers change is marked "Repair progress?". Dev build only (v0.48.1).
        void set_damage(const damage::Values &v, bool on);
#endif
        // For the pictures of a stop: what the crew asked for since the car stopped.
        struct Facts
        {
            uint32_t tyres = 0, fuel_calls = 0;
            uint64_t fuel_ms = 0;
            float lift = 0;
            bool done = false;
            float fuel_told = -1;                   // v1.1.21: the litres the game told the crew to put in (#0), -1 = not asked yet
        };
        Facts facts();

    private:
        struct Seen
        {
            bool used = false;
            Call last;
            uint64_t written_at = 0, first = 0;
            uint32_t calls = 0, since = 0;
        };
        void line(std::string s);
        std::mutex m_mutex;
        Seen m_seen[kRequests][8];                  // per request, and per first value if that is a small number (a wheel)
        std::vector<std::string> m_lines;
        size_t m_written = 0;
        uint64_t m_box_at = 0;
        bool m_in_box = false;
#if PITMOD_DEV
        bool m_damage_on = false;
        damage::Values m_damage;
#endif
    };

    bool verify(const uint8_t *image, size_t image_size, uint64_t ptr_base, const char **why);

    // The function that takes the game's place, and for the tests: which image and original it uses, and its log.
    using CallFn = uint64_t (*)(void *object, int request, void *result, void **values);
    uint64_t hooked_call(void *object, int request, void *result, void **values);
    CrewLog &use_for_test(uint8_t *image, CallFn original, uint64_t (*clock)() = nullptr);

    // The pit button. Known: the game's code for it is the one we know (after install).
    bool verify_button(const uint8_t *image, size_t image_size);
    bool button_known();
    int game_mode();                                // what the game itself says: kOffline, kOnline (crew_stop.h), 0 = not known
    void set_button(bool on);                       // off: a press is refused; a stop that was already cut short is still finished
    void set_car(const CrewStop::Car &car);         // tyre times and known rear pressures of the car
    void set_wait_for_go(bool on);                  // on (default): after a press the car never goes sooner than the crew alone would let it
    void set_crew_finish(bool on);                  // on (default, v0.37.0): a press ends the crew's own fuel count, the crew finishes the stop
    bool take_learned(RearShare *share);            // the crew fitted rear tyres like this; once per stop
#if PITMOD_DEV
    bool take_measured(CrewStop::Measured *m);      // Crews tab: the crew's own wait in a stop it ended by itself; once per stop
#endif
    // From the game's pit menu update, every frame: goes on with the tyre work of the mod while the crew is silent (crew_stop.h, tick). Only
    // in the thread the crew's requests come from, and only while the game is playing.
    void tick(uint64_t now_ms);
    void set_playing(uint64_t now_ms, bool yes);    // overlay thread, every frame
    void request_without_tyres(bool yes);           // the game's pit request is known and changes no tyre; see crew_stop.h
    const char *press(uint64_t now_ms);             // "" = used, else why not
    struct ButtonState
    {
        bool can_press = false, pressed = false, released = false, never = false;
        bool crew_ended = false;                    // the crew asked for "stop done" itself after a press (v0.37.0), and it went on
        bool finishing = false;                     // the mod waits for the crew to end the stop itself
        const char *holding = "", *rear_problem = "";   // the second one only once the front tyres are on and the rear ones are not
        float added = 0;
        float left_s = -1;                          // after the press: seconds until the car may go, -1 = not known
        // v0.48.0 (crew_stop.h, repair_stop): REPAIRING on the fuel bar instead of FUEL STOPPED.
        bool repair_box = false;                    // shown
        bool repair_pressed = false;                // the pit button was pressed: the outline blinks
        bool repair_message = false;                // "Repair not finished, the crew finishes" instead of the counter
        float repair_s = -1;                        // seconds since the repair phase began, -1 = not begun
    };
    ButtonState button_state(uint64_t now_ms);
    void repair_tick(uint64_t now_ms, bool playing);    // every tick, before button_state: the repair phase and its counter
    struct StopFacts : CrewLog::Facts
    {
        uint32_t mod_tyres = 0;                     // fitted by the mod in this stop
    };
    StopFacts stop_facts();                         // with what the mod did itself
    std::string button_text(const ButtonState &s);  // the line under the fuel bar

    // v1.1.0, repair control (repair_control.h): from the monitor, every tick. allowed: repair::not_here() is "" right now. The permission runs
    // out kRepairMs after the last call, then the game decides. Only the player's own crew, only #4 and #14, only a yes into a no.
    constexpr uint64_t kRepairMs = 2000;
    void set_repair_control(uint64_t now_ms, const repair::Settings &s, bool allowed);
    bool take_repair_stop(repair::Stop *s);         // what was decided since the last take; false = nothing

    // The crews of the computer's cars (other_crews.h): off by default, only listens. Their calls are passed on before anything is noted.
    void listen_to_others(bool on);
    std::vector<OtherCrews::Stop> take_other_stops();

    // Live game, from the overlay thread.
    bool install(const char **why);
    void uninstall();
    bool installed();
    void update(uint64_t now_ms, bool in_box);      // writes the lines to the log
#if PITMOD_DEV
    void set_damage(const damage::Values &v, bool on);   // overlay thread, from the shared memory (test D0b)
#endif
}
