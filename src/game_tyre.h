// EasyPit: sets the pit-stop tyre (Step 6) and the litres to add in the game. This is the only part of the mod that
// changes the game.
//
// How: the game's in-car pit menu object has an update function that the game calls every frame on its own thread. We
// swap that one entry in the object's vtable for ours, call the original first, and then, only when our menu asked for
// something, call the game's own "change tyre by N steps" function. The game then updates its menu, the text and the
// pit request itself, as if the driver had used the in-car menu. We never write tyre values ourselves.
//
// Fuel: once the tyre is in, the game's own "change refuelling by N litres" function is called the same way. Needed because
// a tyre change turns the game's automatic pit setup into a fixed one that can have 0 litres in it (dev notes, 2026-12-12).
//
// Saved pit setups: the two functions above also save a copy of the changed setup in the driver's list when the car was on
// the default one. None may be left behind. With Cleanup::remove the list is read right before and right after our call,
// on the same thread; only a setup that appeared in between is removed, with the game's own "remove setup with this name".
// A setup that was already there is never removed.
// The same game functions also write the change into the saved setup the car is on, or into one with the car's name. With
// Cleanup::protect such a setup gets its old contents back right away: saved setups never change through our menu. The stop is
// not affected, the car has its own copy of the setup.
//
// Safety:
//   - verify() compares the code bytes with build 1.6.9.96; on any difference nothing is patched.
//   - the entry is only swapped while the session guard is active (single player) and put back afterwards.
//   - work is only done while allow() was called in the last kAllowMs (game playing, guard active).
//   - the object, its name and its values are checked before every call; a fault switches the feature off.
//   - our lock is never held while a game function runs, so the overlay thread can't block the game.
// The Setter class has no game dependency and is unit-tested offline (tests/test_game_tyre.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>

#include "tyre_menu.h"

namespace pitmod::game_tyre
{
    // The game's tyre numbers (dev notes, Step 5).
    enum GameTyre : int { tyre_none = 0, tyre_hard = 1, tyre_medium = 2, tyre_soft = 3, tyre_inter = 4, tyre_wet = 5, tyre_extreme = 6, tyre_auto = 7 };
    inline constexpr int tyre_keep = -2;             // request_set: the tyre the pit request has when the game gets to it (only the fuel changes)
    const char *tyre_name(int id);
    int tyre_from_request(uint8_t change, uint8_t tyre_bit);   // pit request bytes -> tyre number
    int to_game(Compound c);
    uint32_t mask_to_menu(uint32_t game_mask);       // game mask (bit id-1) -> menu mask (compound_bit)
    bool allowed(uint32_t game_mask, int id);        // None and Auto are always allowed, as in the game

    // The driver's saved pit setups, one list for all cars.
    struct SavedList
    {
        static constexpr int kMax = 10, kNameMax = 64;   // the game's own limit; a longer name makes the list unreadable for us
        int count = 0;
        static constexpr int kDataSize = 0x33;           // everything in a setup after its name
        uint8_t data[kMax][kDataSize] = {};              // [0] = 1: the game's default, automatic setup
        wchar_t names[kMax][kNameMax] = {};
    };
    // watch: only look at the list around our call, for the log. protect: remove, and undo changes to saved setups.
    enum class Cleanup : uint8_t { off, watch, remove, protect };

    // The game functions we call. request: the tyre in the car's pit request (the value the game's menu shows when it is
    // opened and the one used at the stop), or -1 if there is no request record yet.
    struct Functions
    {
        void (*step)(void *manager, int step) = nullptr;
        uint32_t (*mask)(int, uint8_t) = nullptr;
        int (*request)() = nullptr;
        // Litres to add: the menu function, and the value in the pit request (< 0: no request record).
        void (*fuel_step)(void *manager, int step) = nullptr;
        float (*fuel_request)() = nullptr;
        // The saved pit setups: read the list (false: not readable), remove the one with this name.
        bool (*saved)(SavedList *list) = nullptr;
        bool (*remove_saved)(const wchar_t *name) = nullptr;
        bool (*restore_saved)(const wchar_t *name, const uint8_t *data) = nullptr;   // contents of the one with this name
    };

    enum class Status : uint8_t { idle, pending, ok, failed };

    // What our last call did to the saved pit setups.
    struct Saved
    {
        uint32_t calls = 0;                    // goes up with every call that was looked at
        int before = -1, after = -1, now = -1; // number of setups, -1 = not read
        bool removed = false;
        char added[SavedList::kNameMax] = "";  // name of the setup the call added
        char changed[SavedList::kNameMax] = "";   // name of the saved setup the call changed
        bool restored = false;
        bool earlier = false;                   // the game's own menu had already changed the list since our menu opened
        char list[256] = "";                    // names of all of them before the call, for the log
        const char *error = "";
    };

    struct Snapshot
    {
        Status status = Status::idle;   // of the last set request
        int target = -1, before = -1, after = -1;
        int reapplied = 0;              // times the game changed the tyre away again right after our change
        const char *error = "";
        Status fuel_status = Status::idle;   // of the fuel that goes with the tyre; idle = none asked for
        int fuel_target = -1;
        float fuel_before = -1, fuel_after = -1;
        const char *fuel_error = "";
        bool mask_known = false;
        uint32_t mask = 0;              // game mask
        int current = -1;               // the tyre in the pit request when last looked at
        uint32_t thread_id = 0;         // game thread that runs the update
        Saved saved;                    // kept when the session ends
        uint32_t revision = 0;          // changes whenever something worth logging changed
    };

    class Setter
    {
    public:
        static constexpr uint64_t kAllowMs = 500;
        static constexpr uint64_t kAnswerMs = 1000;   // no answer from the game by then: failed
        static constexpr uint64_t kSettleMs = 400;    // the confirming D-pad press may also reach the game's own menu
        static constexpr int kMaxReapply = 3;

        // Overlay thread.
        void allow(uint64_t now_ms);
        void disallow();                               // session over: forget everything
        void request_refresh();                        // read the car's tyre list and the current choice
        void request_set(int id, uint64_t now_ms, int litres = -1);   // litres to add at the stop, -1 = leave the fuel alone
        void set_cleanup(Cleanup c);
        bool cleanup_works();                          // false after a problem with the saved setups: nothing is protected any more
        // The game's own pit menu reacts to the same D-pad presses as ours. With Cleanup::protect the saved setups therefore go
        // back to how they were when our menu opened, not to how they were just before our change.
        void menu_opened();
        void menu_closed();
        Snapshot poll(uint64_t now_ms);

        // Game thread, once per update of the pit menu object.
        void on_update(void *manager, const Functions &fn, uint64_t now_ms, uint32_t thread_id);

    private:
        void finish(Status s, const char *error);
        void finish_fuel(Status s, const char *error);
        void update_fuel(std::unique_lock<std::mutex> &lock, void *manager, const Functions &fn, uint64_t now_ms);
        void fault(const char *error);
        bool step_and_clean(std::unique_lock<std::mutex> &lock, void *manager, const Functions &fn, bool fuel, int value, int target);

        std::mutex m_mutex;
        Snapshot m_s;
        uint32_t m_request = 0;                        // changes with every request_set and disallow
        bool m_allowed = false, m_refresh = false, m_faulted = false, m_applied = false;
        bool m_fuel_faulted = false;
        Cleanup m_cleanup = Cleanup::off;
        bool m_clean_faulted = false;
        bool m_remember = false, m_have_at_open = false;
        SavedList m_at_open;
        int m_fuel_calls = 0;
        uint64_t m_fuel_started_at = 0, m_fuel_applied_at = 0;
        uint64_t m_allowed_at = 0, m_requested_at = 0, m_applied_at = 0;
    };

    // Compares the game code in memory with the build we know. ptr_base: the address the code pointers are based on.
    bool verify(const uint8_t *image, size_t image_size, uint64_t ptr_base, const char **why);
    // The same for the functions and the list layout the clean-up needs. The tyre part works without it.
    bool verify_saved(const uint8_t *image, size_t image_size);
    // The saved pit setups in a profile object: read them, put the contents of one back (numbers only, not the name).
    bool read_saved(uint8_t *profile, SavedList *list);
    bool restore_saved(uint8_t *profile, const wchar_t *name, const uint8_t *data);
    // Swaps one function pointer if it still holds `expected`.
    bool swap_slot(void **slot, void *expected, void *replacement);

    // Live game. All from the overlay thread.
    bool install(const char **why);
    void uninstall();
    bool installed();
    void set_after_update(void (*fn)(uint64_t now_ms));   // also called after every update of the pit menu object, in the game's thread
    bool saved_known();   // after install: the clean-up can be used with this game version
    Setter &setter();
}
