// EasyPit: tyre menu state machine (Step 4; game_tyre.cpp sets the confirmed tyre in the game).
//
// Pure C++, no game, Windows, ReShade or ImGui dependency, so every path is unit-tested offline
// (tests/test_tyre_menu.cpp). The caller (monitor.cpp) feeds it the game state once per fresh shared-memory read
// (update), the D-pad presses (press) and the clock every frame (tick), logs the events it returns and draws it
// (tyre_menu_draw.cpp).
//
// States: closed -> main <-> wet_sub -> confirmed (message for kConfirmMessageMs) -> closed.
//   Opens:  the pit request arms the menu when mPitSchedule becomes PLAYER_REQUESTED; an armed menu opens while
//           the game is eligible (INGAME_PLAYING and the session guard active).
//   Main:   Up = Medium, Left = Hard, Right = Soft, Down = Wet entry. The first press highlights, the same
//           direction again confirms (Down again opens the wet sub-menu); a different direction moves the highlight.
//   WetSub: Left = Intermediate, Right = Wet, Up = Extreme (only when the car has it), same double-press rule. Down = back to the main menu with nothing
//           highlighted (a fresh start, so Down, Down re-opens the sub-menu). Up does nothing in the sub-menu.
//   Unavailable compounds (availability mask) can't be highlighted; presses on them are ignored. The Wet entry is
//   unavailable when neither Intermediate nor Wet is.
//   Layout by the car's tyres (set_compound_layout, off by default), once the car's list is known:
//     - exactly two compounds: Right = the drier (softer) one, Left = the other, nothing else;
//     - otherwise the dry ones keep their place, and a single wet one sits on Down itself, without the sub-menu;
//     - what the car does not have is not shown at all.
//   Own layout (set_custom_layout, v0.38.0, work in progress, off by default): the driver picks what the main view has in each
//   direction (a tyre, the wet sub-menu, or nothing). It wins over the layout by the car's tyres; a tyre the car has not got is
//   shown dimmed and can't be picked, as in the normal menu. The wet sub-menu is the same as always.
//   v0.39.0 (work in progress): the own layout is a TyreLayout of up to six boxes: the cross (A, the default), one row (B, a box for
//   each tyre the car has), 2 + 2 (C) or all six tyres (D), and Custom once a box was dragged. Each box has a tyre (or nothing), may
//   answer to a D-pad direction, and is picked with its own button (press_box). A layout where no box has a direction: Left / Right
//   move the highlight, Up picks it.
//   Move right / Move left (step, a knob; v0.42.0 names, were Next / Previous) move the highlight through the boxes in order (the cross views: Up, Right, Down, Left); Confirm
//   picks what is highlighted. Box buttons only pick in the main view; the wet sub-menu and the fuel question are the cross as always.
//   Double press (set_double_press, on by default): the first press highlights, the same again picks. Off: one press picks.
// Closes:
//   - the pit request is cleared (mPitSchedule leaves PLAYER_REQUESTED) before a confirm: disarmed;
//   - the car stops in the box: the crew works from what the game has, a pick would only count for the next stop. Disarmed, so it
//     does not come back in the box (also not after a pause there);
//   - the car leaves the box: that stop is over. Disarmed; the next pit request is new,
//     also if the game goes from this one straight to a penalty;
//   - the game is no longer eligible (pause, garage menu, guard passive): the request stays armed and the menu
//     re-opens (fresh, nothing highlighted) when the game is playing again with the request still pending;
//   - the confirm message has been shown: the menu stays closed until the pit request is cleared and made again.
//   Fuel (if set_fuel_options turned it on): a confirmed tyre is reported at once, with the fuel the caller picks by itself (to the
//   finish), and then the menu asks for the fuel. Up = to the finish, Left = to the rain, Right = own amount, same double press.
//   Own amount: Up / Down = 5 L more / less, Right = set it, Left = back. Nothing pressed for kFuelMs: the own amount on the screen is
//   set (test of 2026-12-13: 70 L was on the screen and got lost); before an amount is chosen it closes and the fuel stays as it was. So a driver who ignores it gets what the menu did before.
// Presses are only taken while the menu is open (main or wet_sub) and the game eligible; otherwise press()
// ignores them and returns false, so the D-pad keeps working for the game's own bindings.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "dpad_input.h"

namespace pitmod
{
    enum class Compound : uint8_t { medium = 0, hard = 1, soft = 2, inter = 3, wet = 4, extreme = 5 };
    constexpr int kCompoundCount = 6;
    const char *compound_name(Compound c);   // "Medium", "Hard", "Soft", "Intermediate", "Wet", "Extreme"

    constexpr uint32_t compound_bit(Compound c) { return 1u << static_cast<uint32_t>(c); }
    constexpr uint32_t kAllCompounds = (1u << kCompoundCount) - 1;
    // What the menu offers while the car's own list is not known: the five it always had, not Extreme.
    constexpr uint32_t kUsualCompounds = kAllCompounds & ~compound_bit(Compound::extreme);
    constexpr uint32_t kWetCompounds = compound_bit(Compound::inter) | compound_bit(Compound::wet) | compound_bit(Compound::extreme);

    enum class MenuState : uint8_t { closed, main, wet_sub, fuel, fuel_amount, confirmed };
    const char *menu_state_name(MenuState s);

    // What sits in each direction of the current view.
    enum class MenuOption : uint8_t { none, medium, hard, soft, inter, wet, wet_entry, back, fuel_finish, fuel_rain, fuel_own, more, less, set_amount, extreme };
    enum class FuelChoice : uint8_t { finish, rain, own };
    const char *fuel_choice_name(FuelChoice c);
    const char *menu_option_name(MenuOption o);   // compound name, "Wet entry", "Back", "-"

    // v0.39.0, work in progress: the boxes of the driver's own layout.
    enum class LayoutPreset : uint8_t { cross, row, two_two, six, custom };
    constexpr int kLayoutPresets = 5;
    constexpr int kMaxBoxes = 6;
    const char *layout_preset_name(LayoutPreset p);                 // "Cross (A)", "One row (B)", "2 + 2 (C)", "All 6 tyres (D)", "Custom"
    const char *layout_preset_key(LayoutPreset p);                  // ReShade.ini: "Cross", "Row", "TwoTwo", "Six", "Custom"
    bool layout_preset_from_key(const char *key, LayoutPreset *out);

    struct LayoutBox
    {
        MenuOption option = MenuOption::none;   // a tyre, wet_entry (the wet sub-menu) or none
        float x = 0, y = 0;                     // top-left corner, in boxes: 1 = one box and its gap
        int8_t dir = -1;                        // the DPadDir that also picks it, -1 = none
        bool operator==(const LayoutBox &) const = default;
    };

    // No heap: the headset panel (another DLL) copies the menu with it.
    struct TyreLayout
    {
        static constexpr float kMaxX = 5.0f, kMaxY = 3.0f, kSnap = 0.25f;
        LayoutPreset preset = LayoutPreset::cross;
        int count = 4;
        LayoutBox box[kMaxBoxes] = {};

        bool operator==(const TyreLayout &) const = default;
        // A preset with its usual tyres. row: a box for each tyre in `available`. custom gives the cross.
        static TyreLayout make(LayoutPreset p, uint32_t available = kUsualCompounds);
        static TyreLayout cross(const MenuOption (&at)[kDPadDirCount]);   // v0.38.0: a tyre per direction
        TyreLayout for_car(uint32_t available) const;                      // the row is made again from the car's tyres
        int box_at_dir(DPadDir d) const;                                   // -1 = none
        bool any_dir() const;
        int find(MenuOption o) const;                                      // -1 = not in a box (none is never found)
        // Another box that has it gets this box's old one, so a tyre or a direction is never in two boxes. The row becomes custom.
        void set_option(int i, MenuOption o);
        void set_dir(int i, int dir);
        // Snapped to kSnap, kept on the area, never on top of another box. False: not moved. A moved box makes the layout custom.
        bool move(int i, float x, float y);
        void bounds(float *x0, float *y0, float *x1, float *y1) const;    // around all boxes, in boxes
        std::string text() const;                                          // "Medium 1 0 Up; Soft 2 1 Right; ..."
        bool set_text(const std::string &text);                            // false: not readable, nothing changed
    };

    class TyreMenu
    {
    public:
        static constexpr uint64_t kConfirmMessageMs = 2000;
        static constexpr uint64_t kFuelMs = 8000;
        static constexpr int kFuelStep = 5, kFuelStart = 20;   // litres

        // Game state seen by the menu, from one fresh shared-memory read.
        struct Inputs
        {
            bool pit_requested = false;   // mPitSchedule == PIT_SCHEDULE_PLAYER_REQUESTED
            bool playing = false;         // mGameState == GAME_INGAME_PLAYING
            bool guard_active = false;    // session guard: single-player session on track
            bool no_request = false;      // no pit request of any kind: the next one is a new one
            bool in_box = false;          // mPitMode == PIT_MODE_IN_PIT
            bool leaving = false;         // mPitMode == PIT_MODE_DRIVING_OUT_OF_PITS
        };

        struct Event
        {
            enum class Type : uint8_t
            {
                opened,          // reason
                highlight,       // option
                confirm,         // compound
                wet_sub_open,
                wet_sub_back,
                fuel_open,
                fuel_amount,     // litres: the own amount now shown
                fuel_back,
                fuel,            // fuel, litres: picked
                ignored,         // dir, reason (option may name the unavailable compound)
                closed,          // reason
            };
            enum class Input : uint8_t { dir, box, move_right, move_left, confirm };
            Type type;
            MenuOption option = MenuOption::none;
            DPadDir dir = DPadDir::up;
            Input input = Input::dir;    // what was pressed; box: which one in `box`
            int box = -1;
            Compound compound = Compound::medium;
            const char *reason = "";
            FuelChoice fuel = FuelChoice::finish;
            int litres = -1;
            bool new_request = false;    // opened: the first time for this pit request. Not after a pause, and not when the request
                                         // only went to the engineer and back.
        };
        // Litres to add for each choice, as they are right now; < 0 = that choice is not possible.
        struct FuelOptions
        {
            bool ask = false;
            int finish = -1, rain = -1, capacity = 0;
        };
        using Events = std::vector<Event>;

        // Once per fresh shared-memory read.
        Events update(const Inputs &in, uint64_t now_ms);
        // One D-pad press. Returns true if the menu took it (it was open and the game eligible).
        bool press(DPadDir dir, uint64_t now_ms, Events *events = nullptr);
        // The button of box i of the own layout (main view only), Move right (+1) / Move left (-1), and Confirm. Same return value.
        bool press_box(int i, uint64_t now_ms, Events *events = nullptr);
        bool step(int delta, uint64_t now_ms, Events *events = nullptr);
        bool confirm(uint64_t now_ms, Events *events = nullptr);
        void set_double_press(bool on) { m_double = on; }
        bool double_press() const { return m_double; }
        // Every frame: ends the confirm message after kConfirmMessageMs.
        Events tick(uint64_t now_ms);

        void set_fuel_options(const FuelOptions &o) { m_fuel = o; }
        const FuelOptions &fuel_options() const { return m_fuel; }
        int own_litres() const { return m_own; }
        bool fuel_picked() const { return m_fuel_picked; }          // the last confirm was the fuel, not the tyre
        FuelChoice fuel_choice() const { return m_choice; }
        int fuel_litres() const { return m_picked_litres; }

        // Availability per compound (bit = compound_bit). All available until the car's list is known.
        // known: this is the car's own list, not the stand-in.
        void set_available(uint32_t mask, bool known = false)
        {
            m_available = mask & kAllCompounds;
            m_known = known && m_available != 0;
        }
        void set_compound_layout(bool on) { m_follow = on; }
        // Own layout: at[] by DPadDir (up, down, left, right). Options that can't be in the main view become none.
        void set_custom_layout(bool on, const MenuOption (&at)[kDPadDirCount]);
        void set_layout(bool on, const TyreLayout &layout);
        bool custom_layout() const { return m_custom; }
        TyreLayout layout() const { return m_layout.for_car(m_available); }   // as the main view shows it now
        // What can be put in a direction of the own layout, in the order of the settings list.
        static constexpr MenuOption kCustomChoices[] = {MenuOption::medium, MenuOption::hard, MenuOption::soft, MenuOption::wet_entry,
            MenuOption::inter, MenuOption::wet, MenuOption::extreme, MenuOption::none};
        static bool custom_choice(MenuOption o);
        static const char *custom_key(MenuOption o);                 // ReShade.ini word: "Medium", ..., "WetMenu", "None"
        static bool custom_from_key(const char *key, MenuOption *out);
        static const char *custom_label(MenuOption o);               // for the settings list: "Wet tyres (sub-menu)", "Nothing"
        uint32_t available_mask() const { return m_available; }
        bool available(Compound c) const { return (m_available & compound_bit(c)) != 0; }
        bool option_available(MenuOption o) const;

        MenuState state() const { return m_state; }
        bool open() const { return m_state != MenuState::closed; }
        bool consuming() const { return m_state != MenuState::closed && m_state != MenuState::confirmed; }
        MenuOption highlighted() const { return m_highlight; }
        bool has_confirmed() const { return m_has_confirmed; }
        Compound confirmed() const { return m_confirmed; }
        uint64_t confirmed_at_ms() const { return m_confirmed_at; }
        bool armed() const { return m_armed; }

        // What the current view shows in a direction (main or wet sub-menu; none when closed or confirmed).
        MenuOption option_at(DPadDir dir) const;
        static MenuOption main_option(DPadDir dir);
        static MenuOption car_option(uint32_t available, DPadDir dir);   // main view with the layout by the car's tyres
        static MenuOption compound_option(Compound c);
        static MenuOption wet_option(DPadDir dir);
        static MenuOption fuel_option(DPadDir dir);
        static MenuOption amount_option(DPadDir dir);
        static bool option_compound(MenuOption o, Compound *out);

    private:
        void close(const char *reason, Events &ev);
        void time_out(uint64_t now_ms, Events &ev);
        void pick_fuel(FuelChoice c, int litres, uint64_t now_ms, Events &ev);
        void open_menu(const char *reason, Events &ev);
        bool ready(uint64_t now_ms);
        bool take(MenuOption opt, Event::Input input, DPadDir dir, int box, uint64_t now_ms, Events &ev);
        void choose(MenuOption opt, Event::Input input, DPadDir dir, int box, uint64_t now_ms, Events &ev);
        int view_options(MenuOption (&out)[kMaxBoxes]) const;      // the current view in the order of Move right
        void ignore(const char *reason, Event::Input input, DPadDir dir, int box, MenuOption opt, Events &ev);

        MenuState m_state = MenuState::closed;
        MenuOption m_highlight = MenuOption::none;
        uint32_t m_available = kUsualCompounds;
        bool m_known = false, m_follow = false;
        bool m_custom = false;
        bool m_double = true;
        TyreLayout m_layout;
        bool m_armed = false;             // pit request pending and not yet confirmed
        bool m_prev_requested = false;
        bool m_new_request = true;
        bool m_eligible = false;
        bool m_in_box = false;            // a stop is going on
        bool m_stop_over = false;         // left the box, not out of the pits yet: the old request is still there
        bool m_was_closed_by_game = false; // closed by pause/guard while armed: reopen when eligible again
        bool m_has_confirmed = false;
        Compound m_confirmed = Compound::medium;
        uint64_t m_confirmed_at = 0;
        FuelOptions m_fuel;
        FuelChoice m_choice = FuelChoice::finish;
        bool m_fuel_picked = false;
        int m_own = 0, m_picked_litres = -1;
        uint64_t m_fuel_press_at = 0;
    };
}
