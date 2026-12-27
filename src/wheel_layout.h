// EasyPit: which buttons of wheels and button boxes move our menu and are the pit button, how the driver picks them by pressing
// them, and whose press a pit button press is.
// Pure C++. Tests: tests/test_wheel_layout.cpp. Button numbers count from 1, like in MOZA Pit House; 0 = none.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "input_state.h"

namespace pitmod
{
    // v0.39.0: Confirm, Move right, Move left (v0.42.0 names; were Next / Previous; a knob turn) and the buttons of the six boxes of the own tyre layout.
    constexpr int kActions = 15, kPitAction = 4, kConfirmAction = 5, kMoveRightAction = 6, kMoveLeftAction = 7, kBoxAction = 8, kSlots = 2;
    constexpr int kDamageAction = 14;                        // v1.1.0: AUTO DAMAGE on / off; v1.1.1: only while its box is shown
    constexpr int kWizardActions = 5;                        // "Set up my buttons" asks for these: the cross and the pit button
    constexpr const char *kActionNames[kActions] = {"Up", "Down", "Left", "Right", "Pit button", "Confirm", "Move right", "Move left",
        "Box 1", "Box 2", "Box 3", "Box 4", "Box 5", "Box 6", "Repairs"};

    constexpr uint32_t device_id(uint16_t vid, uint16_t pid) { return static_cast<uint32_t>(vid) << 16 | pid; }
    // PlayStation, Xbox and Steam controllers: their D-pad and pit button come from the game and need no setup.
    constexpr bool is_controller(uint32_t device) { return device >> 16 == 0x054C || device >> 16 == 0x045E || device >> 16 == 0x28DE; }
    bool is_known_wheel(uint32_t device);                    // has buttons in Binds::defaults

    struct Bind
    {
        uint32_t device = 0;                                 // VID << 16 | PID
        int button = 0;                                      // 0 = empty
        bool operator==(const Bind &) const = default;
    };
    // What the driver sees for a button in the tab Controls: "Btn 36", or "Cross Up (5)" for the left cross of the MOZA ES wheel
    // (Pit House stick mode "Button"); "" = empty.
    std::string button_label(const Bind &b);

    // The buttons of one device: [action][slot], 0 = none.
    using DeviceButtons = std::array<std::array<int, kSlots>, kActions>;

    struct Binds
    {
        std::array<std::array<Bind, kSlots>, kActions> slot{};

        bool operator==(const Binds &) const = default;
        // v0.40.0: empty. A wheel's buttons are only ever the driver's own (a built-in layout would bind someone else's buttons on
        // the same base without asking). A real D-pad works without any of these.
        static Binds defaults();
        static Binds es_layout();                            // the cross and pit button of the wheel the mod was made with (tests)
        static const char *refused(const Bind &b);            // why this button can't be used, or nullptr
        std::string text(int action) const;                  // "346E:0005/5 -", also in ReShade.ini
        bool set_text(int action, const std::string &text);  // false: not readable or refused, nothing changed
        void drop_doubles();                                 // a button that is there twice only keeps its first place
        bool find(const Bind &b, int *action, int *at) const;
        bool uses(uint32_t device) const;
        DeviceButtons on(uint32_t device) const;

        // v0.46.2: "Reset buttons". A set with a pit button is remembered (ReShade.ini LastButtons) each time it is saved, so a reset
        // can bring back the last buttons that worked, also after "Clear all buttons".
        bool has_pit() const;
        // The cross and the pit button as the log writes them: "Up 346E:0005/5 -, Down 346E:0005/7 -, ..., Pit button - 346E:0005/36".
        std::string summary() const;
        // Reads summary() back, also from a whole log line ("... Wheel: buttons changed to: Up ... (ReShade.ini Bind_)"). Only the
        // cross and the pit button are taken. false: not such a line, or no button in it.
        static bool from_summary(const std::string &line, Binds *out);
        // What a reset gives: the cross and the pit button of `remembered` if it has a pit button; otherwise the cross cleared (a real
        // D-pad moves the menu) and this set's pit button kept. Confirm, Move left / right and the box buttons are cleared in both; the Auto damage
        // button is kept, unless the remembered set uses it.
        Binds reset(const Binds &remembered) const;
    };

    // "Press the button you want": takes the next button that is pressed on any wheel or button box.
    class BindPicker
    {
    public:
        static constexpr uint64_t kWaitMs = 5000;
        enum class State { idle, waiting };
        struct Device
        {
            uint32_t id = 0;
            const InputTrack *track = nullptr;
        };
        void start(int action, int slot, uint64_t now_ms);
        void cancel() { m_state = State::idle; m_message.clear(); m_note.clear(); }
        // true: binds changed. A button that was on another box moves here at once, and that box loses it (see note()).
        bool update(uint64_t now_ms, const std::vector<Device> &devices, Binds *binds);
        State state() const { return m_state; }
        int action() const { return m_action; }
        const Bind &found() const { return m_found; }        // the last one picked
        bool is(int action, int slot) const { return m_state != State::idle && m_action == action && m_slot == slot; }
        int seconds_left(uint64_t now_ms) const;
        const std::string &message() const { return m_message; }   // a problem while it waits; "" = none
        // After a button was taken: "Button 5 was on Down, now moved to Up. Down has no button now." or "Up already uses Button 5."
        const std::string &note() const { return m_note; }
        // While picking, and until the picked button is let go: presses are not for our menu or the pit stop.
        bool blocks() const { return m_state != State::idle || m_held.button != 0; }

    private:
        State m_state = State::idle;
        int m_action = 0, m_slot = 0;
        uint64_t m_since = 0;
        std::map<std::pair<uint32_t, int>, std::array<uint32_t, kMaxButtons>> m_seen;   // device and which of its kind
        Bind m_found, m_held;
        std::string m_message, m_note;
    };

    // Turns what was read from a wheel into directions and pit button presses. Counts presses, so that one that is over before the next
    // frame is not missed. What was pressed before the first look is no press.
    class WheelButtons
    {
    public:
        struct Out
        {
            uint32_t menu = 0;                               // dpad_input.h bits: held now, or pressed since the last look
            bool pit = false;                                // pressed since the last look
            std::array<uint32_t, kActions> count{};          // Confirm, Move right, Move left, boxes: presses since the last look
        };
        Out update(const InputTrack &track, const DeviceButtons &buttons);

    private:
        bool m_started = false;
        DeviceButtons m_buttons{};
        uint32_t m_seen[kActions][kSlots] = {};
    };

    // The pit button of the gamepad comes from the game (mJoyPad0). The same bit is also button 14 of a wheel, a shift paddle on the
    // MOZA ES, and the game does not say which device it was. So with a wheel connected a press from the game waits a moment, and only
    // counts if the wheel can be read and does not have that button down.
    class PitPress
    {
    public:
        static constexpr uint64_t kWaitMs = 60;
        enum class Result { none, wheel, gamepad, not_the_gamepad, wheel_unknown };
        struct Wheel
        {
            bool connected = false;                          // one with buttons of ours, or not known yet
            bool readable = true;
            bool pit = false;                                // its own pit button was pressed
            bool same_button = false;                        // holds, or just let go of, the button with the gamepad's number
        };
        Result update(uint64_t now_ms, bool joypad_down, const Wheel &wheel);

    private:
        bool m_was_down = false;
        uint64_t m_waiting_since = 0;
    };
}
