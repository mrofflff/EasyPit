#include "wheel_layout.h"

#include <cstdio>
#include <sstream>

#include "dpad_input.h"

namespace
{
    constexpr uint32_t kMozaR3 = pitmod::device_id(0x346E, 0x0005);
}

bool pitmod::is_known_wheel(uint32_t device) { return device == kMozaR3; }

std::string pitmod::button_label(const Bind &b)
{
    if (b.button == 0)
        return {};
    static constexpr const char *cross[4] = {"Cross Up", "Cross Right", "Cross Down", "Cross Left"};   // buttons 5 to 8
    if (b.device == kMozaR3 && b.button >= 5 && b.button <= 8)
        return std::string(cross[b.button - 5]) + " (" + std::to_string(b.button) + ")";
    return "Btn " + std::to_string(b.button);
}

pitmod::Binds pitmod::Binds::defaults() { return {}; }

pitmod::Binds pitmod::Binds::es_layout()
{
    // MOZA R3 with the ES wheel, Stick Mode "Button" in Pit House (tests W0 and W1, 2026-12-14).
    Binds b;
    static constexpr int buttons[kWizardActions] = {5, 7, 8, 6, 36};
    for (size_t i = 0; i < kWizardActions; ++i)
        b.slot[i][0] = {kMozaR3, buttons[i]};
    return b;
}

const char *pitmod::Binds::refused(const Bind &b)
{
    if (is_controller(b.device))
        return "Controllers work without setup: the D-pad moves the menu.";
    return nullptr;
}

std::string pitmod::Binds::text(int action) const
{
    std::string out;
    for (const Bind &b : slot[static_cast<size_t>(action)])
    {
        char one[32] = "-";
        if (b.button != 0)
            std::snprintf(one, sizeof(one), "%04X:%04X/%d", b.device >> 16, b.device & 0xFFFF, b.button);
        out += (out.empty() ? "" : " ") + std::string(one);
    }
    return out;
}

bool pitmod::Binds::set_text(int action, const std::string &text)
{
    std::array<Bind, kSlots> read{};
    std::istringstream in(text);
    std::string word;
    size_t n = 0;
    for (; in >> word; ++n)
    {
        if (n == kSlots)
            return false;
        if (word == "-")
            continue;
        unsigned vid = 0, pid = 0;
        int button = 0, used = 0;
        if (sscanf_s(word.c_str(), "%4x:%4x/%d%n", &vid, &pid, &button, &used) != 3 || static_cast<size_t>(used) != word.size() || button < 1 || button > kMaxButtons)
            return false;
        read[n] = {device_id(static_cast<uint16_t>(vid), static_cast<uint16_t>(pid)), button};
        if (refused(read[n]) != nullptr)
            return false;
    }
    if (n == 0)
        return false;
    slot[static_cast<size_t>(action)] = read;
    return true;
}

void pitmod::Binds::drop_doubles()
{
    for (int a = 0; a < kActions; ++a)
        for (int i = 0; i < kSlots; ++i)
        {
            Bind &b = slot[static_cast<size_t>(a)][static_cast<size_t>(i)];
            int first = 0, at = 0;
            if (find(b, &first, &at) && (first != a || at != i))
                b = {};
        }
}

bool pitmod::Binds::find(const Bind &b, int *action, int *at) const
{
    for (int a = 0; a < kActions; ++a)
        for (int i = 0; i < kSlots; ++i)
            if (b.button != 0 && slot[static_cast<size_t>(a)][static_cast<size_t>(i)] == b)
            {
                *action = a;
                *at = i;
                return true;
            }
    return false;
}

bool pitmod::Binds::uses(uint32_t device) const { return on(device) != DeviceButtons{}; }

pitmod::DeviceButtons pitmod::Binds::on(uint32_t device) const
{
    DeviceButtons out{};
    for (size_t a = 0; a < kActions; ++a)
        for (size_t i = 0; i < kSlots; ++i)
            if (slot[a][i].device == device)
                out[a][i] = slot[a][i].button;
    return out;
}

bool pitmod::Binds::has_pit() const
{
    return slot[kPitAction][0].button != 0 || slot[kPitAction][1].button != 0;
}

std::string pitmod::Binds::summary() const
{
    std::string out;
    for (int a = 0; a < kWizardActions; ++a)
        out += std::string(a == 0 ? "" : ", ") + kActionNames[a] + " " + text(a);
    return out;
}

bool pitmod::Binds::from_summary(const std::string &line, Binds *out)
{
    size_t from = line.rfind(": Up ");
    from = from == std::string::npos ? (line.rfind("Up ", 0) == 0 ? 0 : std::string::npos) : from + 2;
    if (from == std::string::npos)
        return false;
    std::string list = line.substr(from);
    const size_t end = list.find(" (ReShade.ini");
    if (end != std::string::npos)
        list.resize(end);
    Binds read;
    size_t at = 0;
    while (at <= list.size())
    {
        size_t next = list.find(", ", at);
        if (next == std::string::npos)
            next = list.size();
        const std::string entry = list.substr(at, next - at);
        for (int a = 0; a < kWizardActions; ++a)
        {
            const std::string name = std::string(kActionNames[a]) + " ";
            if (entry.rfind(name, 0) == 0)
                read.set_text(a, entry.substr(name.size()));
        }
        at = next + 2;
    }
    read.drop_doubles();
    bool any = false;
    for (int a = 0; a < kWizardActions; ++a)
        any = any || read.slot[static_cast<size_t>(a)][0].button != 0 || read.slot[static_cast<size_t>(a)][1].button != 0;
    if (!any)
        return false;
    *out = read;
    return true;
}

pitmod::Binds pitmod::Binds::reset(const Binds &remembered) const
{
    Binds out;
    if (remembered.has_pit())
        for (size_t a = 0; a < kWizardActions; ++a)
            out.slot[a] = remembered.slot[a];
    else
        out.slot[kPitAction] = slot[kPitAction];
    out.slot[kDamageAction] = slot[kDamageAction];           // not a part of the menu; a button the menu now uses again goes there
    out.drop_doubles();
    return out;
}

void pitmod::BindPicker::start(int action, int at, uint64_t now)
{
    m_state = State::waiting;
    m_action = action;
    m_slot = at;
    m_since = now;
    m_seen.clear();
    m_found = {};
    m_message.clear();
    m_note.clear();
}

int pitmod::BindPicker::seconds_left(uint64_t now) const
{
    return now >= m_since + kWaitMs ? 0 : static_cast<int>((m_since + kWaitMs - now + 999) / 1000);
}

bool pitmod::BindPicker::update(uint64_t now, const std::vector<Device> &devices, Binds *binds)
{
    if (m_held.button != 0)
    {
        bool down = false;
        for (const Device &d : devices)
            down = down || (d.id == m_held.device && d.track->state().buttons[static_cast<size_t>(m_held.button - 1)]);
        if (!down)
            m_held = {};
    }
    if (m_state == State::idle)
        return false;
    if (now >= m_since + kWaitMs)
    {
        m_state = State::idle;
        m_message = "No button was pressed, nothing changed.";
        return false;
    }
    // A device that was not there at the start: what was pressed on it before does not count.
    std::vector<Bind> pressed;
    std::map<uint32_t, int> same;
    for (const Device &d : devices)
    {
        const auto [it, is_new] = m_seen.try_emplace({d.id, same[d.id]++});
        for (int b = 1; b <= kMaxButtons; ++b)
        {
            uint32_t &seen = it->second[static_cast<size_t>(b - 1)];
            const uint32_t n = d.track->presses(b);
            if (!is_new && n > seen)
                pressed.push_back({d.id, b});
            seen = n;
        }
    }
    if (pressed.empty())
        return false;
    const char *why = pressed.size() > 1 ? "That was more than one button. Press only one." : Binds::refused(pressed[0]);
    if (why != nullptr)
    {
        // The D-pad does not help here: say what does.
        m_message = pressed.size() == 1 && m_action == kDamageAction ? "A gamepad button does not work for this yet: use a wheel or a button box." : why;
        return false;
    }
    m_found = pressed[0];
    m_held = m_found;
    m_state = State::idle;
    m_message.clear();
    const std::string button = "Button " + std::to_string(m_found.button);
    auto name = [](int action, int at) { return std::string(kActionNames[action]) + (at == 1 ? " (second)" : ""); };
    Bind &here = binds->slot[static_cast<size_t>(m_action)][static_cast<size_t>(m_slot)];
    int action = 0, at = 0;
    if (binds->find(m_found, &action, &at))
    {
        if (action == m_action)                              // already on this box: nothing changes
        {
            m_note = std::string(kActionNames[action]) + " already uses " + button + ".";
            return false;
        }
        // On another box: it moves here, and that box loses it. No question (v0.28.2).
        std::array<Bind, kSlots> &there = binds->slot[static_cast<size_t>(action)];
        there[static_cast<size_t>(at)] = {};
        m_note = button + " was on " + name(action, at) + ", now moved to " + name(m_action, m_slot) + ".";
        if (there[0].button == 0 && there[1].button == 0)
            m_note += std::string(" ") + kActionNames[action] + " has no button now.";
    }
    here = m_found;
    return true;
}

pitmod::WheelButtons::Out pitmod::WheelButtons::update(const InputTrack &track, const DeviceButtons &buttons)
{
    static constexpr uint32_t bit[4] = {kDPadBitUp, kDPadBitDown, kDPadBitLeft, kDPadBitRight};
    const bool known = m_started && buttons == m_buttons;
    m_started = true;
    m_buttons = buttons;
    Out out;
    for (size_t a = 0; a < kActions; ++a)
        for (size_t i = 0; i < kSlots; ++i)
        {
            const int b = buttons[a][i];
            if (b == 0)
                continue;
            const uint32_t n = track.presses(b);
            const bool pressed = known && n > m_seen[a][i];  // fewer: the wheel was gone in between, so start again from there
            const uint32_t new_presses = pressed ? n - m_seen[a][i] : 0;   // a knob can click more than once between two looks
            m_seen[a][i] = n;
            if (a == kPitAction)
                out.pit = out.pit || pressed;
            else if (a > kPitAction)
                out.count[a] += new_presses;
            else if (pressed || track.state().buttons[static_cast<size_t>(b - 1)])
                out.menu |= bit[a];
        }
    return out;
}

pitmod::PitPress::Result pitmod::PitPress::update(uint64_t now, bool joypad_down, const Wheel &wheel)
{
    const bool pressed = joypad_down && !m_was_down;
    m_was_down = joypad_down;
    if (wheel.pit)
    {
        m_waiting_since = 0;                                 // the same press may also come from the game
        return Result::wheel;
    }
    if (pressed && !wheel.connected)
    {
        m_waiting_since = 0;
        return Result::gamepad;
    }
    if (pressed)
        m_waiting_since = now;
    if (m_waiting_since == 0)
        return Result::none;
    if (wheel.same_button)
    {
        m_waiting_since = 0;
        return Result::not_the_gamepad;
    }
    if (now < m_waiting_since + kWaitMs)
        return Result::none;
    m_waiting_since = 0;
    return wheel.readable ? Result::gamepad : Result::wheel_unknown;
}
