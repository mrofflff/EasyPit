// EasyPit: which buttons move our menu and are the pit button, and how the driver picks them by pressing them. Any device: wheels,
// button boxes, gamepads (pad_map.h) and the keyboard, whether or not the game uses it.
// Pure C++. Tests: tests/test_wheel_layout.cpp. Button numbers count from 1, like in MOZA Pit House; 0 = none; hats: kHatCode.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "input_state.h"
#include "pad_map.h"

namespace pitmod
{
    // v0.39.0: Confirm, Move right, Move left (v0.42.0 names; were Next / Previous; a knob turn) and the buttons of the six boxes of the own tyre layout.
    constexpr int kActions = 15, kPitAction = 4, kConfirmAction = 5, kMoveRightAction = 6, kMoveLeftAction = 7, kBoxAction = 8;
    // Two places to pick, and one for what was there from the start (the D-pad) next to buttons from an older version.
    constexpr int kSlots = 3, kStartSlot = 2;
    constexpr int kDamageAction = 14;                        // v1.1.0: AUTO DAMAGE on / off; v1.1.1: only while its box is shown
    constexpr int kWizardActions = 5;                        // "Set up my buttons" asks for these: the cross and the pit button
    constexpr const char *kActionNames[kActions] = {"Up", "Down", "Left", "Right", "Pit button", "Confirm", "Move right", "Move left",
        "Box 1", "Box 2", "Box 3", "Box 4", "Box 5", "Box 6", "Repairs"};

    constexpr uint32_t device_id(uint16_t vid, uint16_t pid) { return static_cast<uint32_t>(vid) << 16 | pid; }

    struct Bind
    {
        uint32_t device = 0;                                 // VID << 16 | PID, kPadDevice or kKeyDevice
        int button = 0;                                      // 0 = empty
        bool operator==(const Bind &) const = default;
    };
    // What the driver sees for a button in the tab Controls: "Btn 36", "Hat 1 Up", "Pedal Z", "B / Circle", "D-pad Up", "Key F5", or "Cross Up (5)"
    // for the left cross of the MOZA ES wheel (Pit House stick mode "Button"); "" = empty. letter: see key_name.
    std::string button_label(const Bind &b, PadNames names = PadNames::both, uint32_t letter = 0);

    // The buttons of one device: [action][slot], 0 = none.
    using DeviceButtons = std::array<std::array<int, kSlots>, kActions>;

    struct Binds
    {
        std::array<std::array<Bind, kSlots>, kActions> slot{};

        bool operator==(const Binds &) const = default;
        // What a new player has: the D-pad for the four directions, on any gamepad and as hat 1 of every wheel (see on()). Nothing else is
        // bound without asking, above all no pit button.
        static Binds starting();
        // The D-pad gets a place next to what is there: binds of v1.1 and older (the D-pad always worked beside them), and a reset.
        void add_dpad();
        // From ReShade.ini. now: the keys of this version, old: those of v1.1 and older, is_new / is_old: which were there. The old one of an
        // action counts if there is no new one, or if it is not what we would have written: an older version changed it since. Then the
        // D-pad stays beside it, as it did there.
        static Binds merged(const Binds &now, const std::array<bool, kActions> &is_new, const Binds &old, const std::array<bool, kActions> &is_old);
        static Binds es_layout();                            // the cross and pit button of the wheel the mod was made with (tests)
        // "346E:0005/5 -", also in ReShade.ini; more: "346E:0005/H1Up", "346E:0005/A3+" (a pedal), "PAD/B", "PAD/Up", "KEY/116". The third place only if it is used.
        std::string text(int action) const;
        std::string old_text(int action) const;              // the same for v1.1 and older: only what they can read
        bool set_text(int action, const std::string &text);  // false: not readable, nothing changed
        // v1.1 and older could bind buttons of a gamepad that is now read as kPadDevice (an XInput one of another maker): they move there.
        bool adopt(uint32_t device, PadKind kind);           // true: something changed
        // v1.1.26: no empty place before a button: the second one becomes the first, so nothing is hidden on the page. No button is lost.
        void move_up();
        void clear(int action, int at);                      // takes one away; those after it move up
        void drop_doubles();                                 // a button that is there twice only keeps its first place
        bool find(const Bind &b, int *action, int *at) const;
        bool uses(uint32_t device) const;
        // For a wheel, button box or unknown gamepad: its own binds, and the D-pad of kPadDevice is its hat 1 too, unless that direction of
        // this very device has a bind of its own.
        DeviceButtons on(uint32_t device) const;

        // v0.46.2: "Reset buttons". A set with a pit button is remembered (ReShade.ini LastButtons) each time it is saved, so a reset
        // can bring back the last buttons that worked, also after "Clear all buttons".
        bool has_pit() const;
        // The cross and the pit button as the log writes them: "Up 346E:0005/5 -, Down 346E:0005/7 -, ..., Pit button - 346E:0005/36".
        std::string summary() const;
        // Reads summary() back, also from a whole log line ("... Wheel: buttons changed to: Up ... (ReShade.ini Bind_)"). Only the
        // cross and the pit button are taken. false: not such a line, or no button in it.
        static bool from_summary(const std::string &line, Binds *out);
        // What a reset gives: the cross and the pit button of `remembered` if it has a pit button; otherwise this set's pit button (maybe
        // none). The D-pad moves the menu in both. Confirm, Move left / right and the box buttons are cleared; the Repairs button is kept,
        // unless the remembered set uses it.
        Binds reset(const Binds &remembered) const;
    };

    // "Press the button you want": takes the next button that is pressed on any device.
    class BindPicker
    {
    public:
        static constexpr uint64_t kWaitMs = 5000;
        enum class State { idle, waiting };
        struct Device
        {
            uint32_t id = 0;
            const InputTrack *track = nullptr;
            uint32_t pedals = 0;                             // the axis codes that may be picked (AxisButtons::pickable)
        };
        void start(int action, int slot, uint64_t now_ms);
        void cancel() { m_state = State::idle; m_message.clear(); m_note.clear(); }
        // true: binds changed. A button that was on another box moves here at once, and that box loses it (see note()).
        bool update(uint64_t now_ms, const std::vector<Device> &devices, Binds *binds);
        // The same for a key, which comes from ReShade's own menu (it is open while picking). why: it can't be used, and why; or nullptr.
        bool press_key(int vk, const char *why, Binds *binds);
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
        bool take(const Bind &b, Binds *binds);
        State m_state = State::idle;
        int m_action = 0, m_slot = 0;
        uint64_t m_since = 0;
        std::map<std::pair<uint32_t, int>, std::array<uint32_t, kMaxCodes>> m_seen;   // device and which of its kind
        Bind m_found, m_held;
        std::string m_message, m_note;
    };

    // What a pit button press was on, for the log. Never empty, also not for a device without a name: monitor.cpp takes empty as "no press".
    // Its device is not there. Never a key; nor the D-pad, which is any gamepad's or wheel's. gamepad: one of kPadDevice is there.
    bool bind_gone(const Bind &b, bool gamepad, const std::vector<uint32_t> &devices);
    std::string pressed_on(const std::string &device_name);

    // Turns what was read from a device into directions and pit button presses. Counts presses, so that one that is over before the next
    // frame is not missed. What was pressed before the first look is no press.
    class WheelButtons
    {
    public:
        struct Out
        {
            uint32_t menu = 0;                               // dpad_input.h bits: held now, or pressed since the last look
            bool pit = false;                                // pressed since the last look
            int pit_code = 0;                                // by this; a button before a pedal
            std::array<uint32_t, kActions> count{};          // Confirm, Move right, Move left, boxes: presses since the last look
        };
        Out update(const InputTrack &track, const DeviceButtons &buttons);

    private:
        bool m_started = false;
        DeviceButtons m_buttons{};
        uint32_t m_seen[kActions][kSlots] = {};
    };
}
