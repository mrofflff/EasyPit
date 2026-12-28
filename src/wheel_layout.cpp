#include "wheel_layout.h"

#include <algorithm>
#include <cstdio>
#include <sstream>

#include "dpad_input.h"

namespace
{
    constexpr uint32_t kMozaR3 = pitmod::device_id(0x346E, 0x0005);
}

std::string pitmod::button_label(const Bind &b, PadNames names, uint32_t letter)
{
    if (b.button == 0)
        return {};
    if (b.device == kPadDevice)
        return pad_name(b.button, names);
    if (b.device == kKeyDevice)
        return key_name(b.button, letter);
    if (b.button >= kHatCode)
        return "Hat " + std::to_string((b.button - kHatCode) / 4 + 1) + " " + kActionNames[(b.button - kHatCode) % 4];
    if (is_axis_code(b.button))
    {
        static constexpr const char *axis[kMaxAxes] = {"X", "Y", "Z", "Rx", "Ry", "Rz", "S1", "S2"};
        return std::string("Pedal ") + axis[(b.button - kAxisCode) / 2];
    }
    static constexpr const char *cross[4] = {"Cross Up", "Cross Right", "Cross Down", "Cross Left"};   // buttons 5 to 8
    if (b.device == kMozaR3 && b.button >= 5 && b.button <= 8)
        return std::string(cross[b.button - 5]) + " (" + std::to_string(b.button) + ")";
    return "Btn " + std::to_string(b.button);
}

pitmod::Binds pitmod::Binds::starting()
{
    Binds b;
    b.add_dpad();
    return b;
}

void pitmod::Binds::add_dpad()
{
    for (int a = 0; a < 4; ++a)
    {
        const Bind b{kPadDevice, kHatCode + a};
        int action = 0, at = 0;
        if (find(b, &action, &at))
            continue;
        for (Bind &place : slot[static_cast<size_t>(a)])
            if (place.button == 0)
            {
                place = b;
                break;
            }
    }
}

pitmod::Binds pitmod::Binds::merged(const Binds &now, const std::array<bool, kActions> &is_new, const Binds &old, const std::array<bool, kActions> &is_old)
{
    const bool all_old = is_new == std::array<bool, kActions>{};
    Binds out = now;
    std::array<bool, kActions> from_old{};
    for (int a = 0; a < kActions; ++a)
    {
        const auto i = static_cast<size_t>(a);
        from_old[i] = is_new[i] ? is_old[i] && old.old_text(a) != now.old_text(a) : is_old[i] || all_old;
        if (from_old[i])
            out.slot[i] = old.slot[i];
    }
    out.drop_doubles();
    Binds with = out;
    with.add_dpad();
    for (size_t a = 0; a < 4; ++a)
        if (from_old[a])
            out.slot[a] = with.slot[a];
    out.move_up();
    return out;
}

pitmod::Binds pitmod::Binds::es_layout()
{
    // MOZA R3 with the ES wheel, Stick Mode "Button" in Pit House (tests W0 and W1, 2026-12-14).
    Binds b;
    static constexpr int buttons[kWizardActions] = {5, 7, 8, 6, 36};
    for (size_t i = 0; i < kWizardActions; ++i)
        b.slot[i][0] = {kMozaR3, buttons[i]};
    return b;
}

namespace
{
    std::string token(const pitmod::Bind &b)
    {
        if (b.button == 0)
            return "-";
        if (b.device == pitmod::kPadDevice)
            return std::string("PAD/") + pitmod::pad_token(b.button);
        if (b.device == pitmod::kKeyDevice)
            return "KEY/" + std::to_string(b.button);
        char one[32];
        if (b.button >= pitmod::kHatCode)
            std::snprintf(one, sizeof(one), "%04X:%04X/H%d%s", b.device >> 16, b.device & 0xFFFF, (b.button - pitmod::kHatCode) / 4 + 1,
                pitmod::kActionNames[(b.button - pitmod::kHatCode) % 4]);
        else if (pitmod::is_axis_code(b.button))
            std::snprintf(one, sizeof(one), "%04X:%04X/A%d%c", b.device >> 16, b.device & 0xFFFF, (b.button - pitmod::kAxisCode) / 2 + 1, (b.button - pitmod::kAxisCode) % 2 == 0 ? '+' : '-');
        else
            std::snprintf(one, sizeof(one), "%04X:%04X/%d", b.device >> 16, b.device & 0xFFFF, b.button);
        return one;
    }

    bool number(const std::string &text, int *out)
    {
        if (text.empty() || text.size() > 3 || text.find_first_not_of("0123456789") != std::string::npos)
            return false;
        *out = std::stoi(text);
        return true;
    }

    bool read_token(const std::string &word, pitmod::Bind *out)
    {
        const size_t slash = word.find('/');
        if (slash == std::string::npos)
            return false;
        const std::string device = word.substr(0, slash), button = word.substr(slash + 1);
        if (device == "PAD")
        {
            *out = {pitmod::kPadDevice, pitmod::pad_code_of_token(button)};
            return out->button != 0;
        }
        int n = 0;
        if (device == "KEY")
        {
            if (!number(button, &n) || !pitmod::key_usable(n))
                return false;
            *out = {pitmod::kKeyDevice, n};
            return true;
        }
        unsigned vid = 0, pid = 0;
        int used = 0;
        if (sscanf_s(device.c_str(), "%4x:%4x%n", &vid, &pid, &used) != 2 || static_cast<size_t>(used) != device.size() || vid == 0)
            return false;
        if (button.size() > 2 && button[0] == 'H' && button[1] >= '1' && button[1] < '1' + pitmod::kMaxHats)
        {
            for (int d = 0; d < 4; ++d)
                if (button.substr(2) == pitmod::kActionNames[d])
                    n = pitmod::kHatCode + (button[1] - '1') * 4 + d;
            if (n == 0)
                return false;
        }
        else if (button.size() == 3 && button[0] == 'A' && button[1] >= '1' && button[1] < '1' + pitmod::kMaxAxes && (button[2] == '+' || button[2] == '-'))
            n = pitmod::kAxisCode + (button[1] - '1') * 2 + (button[2] == '-' ? 1 : 0);
        else if (!number(button, &n) || n < 1 || n > pitmod::kMaxButtons)
            return false;
        *out = {pitmod::device_id(static_cast<uint16_t>(vid), static_cast<uint16_t>(pid)), n};
        return true;
    }
}

std::string pitmod::Binds::text(int action) const
{
    const auto &s = slot[static_cast<size_t>(action)];
    return token(s[0]) + " " + token(s[1]) + (s[kStartSlot].button != 0 ? " " + token(s[kStartSlot]) : "");
}

std::string pitmod::Binds::old_text(int action) const
{
    std::array<Bind, 2> old{};
    for (size_t i = 0; i < 2; ++i)
        if (const Bind &b = slot[static_cast<size_t>(action)][i]; b.device != kPadDevice && b.device != kKeyDevice && b.button <= kMaxButtons)
            old[i] = b;
    return token(old[0]) + " " + token(old[1]);
}

bool pitmod::Binds::set_text(int action, const std::string &text)
{
    std::array<Bind, kSlots> read{};
    std::istringstream in(text);
    std::string word;
    size_t n = 0;
    for (; in >> word; ++n)
        if (n == kSlots || (word != "-" && !read_token(word, &read[n])))
            return false;
    if (n == 0)
        return false;
    if (action != kPitAction)                                // a pedal is only for the pit button
        for (const Bind &b : read)
            if (b.device != kPadDevice && b.device != kKeyDevice && is_axis_code(b.button))
                return false;
    slot[static_cast<size_t>(action)] = read;
    return true;
}

void pitmod::Binds::move_up()
{
    for (auto &places : slot)
        std::stable_partition(places.begin(), places.end(), [](const Bind &b) { return b.button != 0; });
}

void pitmod::Binds::clear(int action, int at)
{
    slot[static_cast<size_t>(action)][static_cast<size_t>(at)] = {};
    move_up();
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

bool pitmod::Binds::adopt(uint32_t device, PadKind kind)
{
    if (kind == PadKind::other || !uses(device))
        return false;
    for (auto &places : slot)
        for (Bind &b : places)
            if (b.button != 0 && b.device == device)
            {
                int code = 0;
                if (b.button >= kHatCode)
                    code = b.button < kHatCode + 4 ? b.button : 0;
                else if (kind == PadKind::xinput)
                    code = b.button <= kPadRS ? b.button : 0;    // DirectInput has them in the same order
                else
                    for (int c = 1; c <= kPadButtons; ++c)
                        if (playstation_button(c) == b.button)
                            code = c;
                b = code != 0 ? Bind{kPadDevice, code} : Bind{};
            }
    drop_doubles();
    move_up();
    return true;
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

bool pitmod::Binds::uses(uint32_t device) const
{
    for (const auto &places : slot)
        for (const Bind &b : places)
            if (b.button != 0 && b.device == device)
                return true;
    return false;
}

pitmod::DeviceButtons pitmod::Binds::on(uint32_t device) const
{
    DeviceButtons out{};
    const bool plain = device != kPadDevice && device != kKeyDevice;
    for (size_t a = 0; a < kActions; ++a)
        for (size_t i = 0; i < kSlots; ++i)
        {
            const Bind &b = slot[a][i];
            if (b.device == device)
                out[a][i] = b.button;
            else if (int action = 0, at = 0; plain && b.device == kPadDevice && b.button >= kHatCode && !find({device, b.button}, &action, &at))
                out[a][i] = b.button;
        }
    return out;
}

bool pitmod::Binds::has_pit() const
{
    return slot[kPitAction] != std::array<Bind, kSlots>{};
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
        any = any || read.slot[static_cast<size_t>(a)] != std::array<Bind, kSlots>{};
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
    out.add_dpad();
    out.slot[kDamageAction] = slot[kDamageAction];           // not a part of the menu; a button the menu now uses again goes there
    out.drop_doubles();
    out.move_up();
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
            down = down || (d.id == m_held.device && d.track->state().down(m_held.button));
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
        for (int b = 1; b <= kMaxCodes; ++b)
        {
            uint32_t &seen = it->second[static_cast<size_t>(b - 1)];
            const uint32_t n = d.track->presses(b);
            const bool may = d.id == kPadDevice || !is_axis_code(b) || (m_action == kPitAction && (d.pedals >> (b - kAxisCode) & 1) != 0);
            if (!is_new && n > seen && may)
                pressed.push_back({d.id, b});
            seen = n;
        }
    }
    if (pressed.empty())
        return false;
    // Some wheels say the same pedal on two axes: then the first one.
    const bool pedals = std::all_of(pressed.begin(), pressed.end(), [](const Bind &b) { return b.device != kPadDevice && is_axis_code(b.button); });
    if (pressed.size() > 1 && !pedals)
    {
        m_message = "That was more than one button. Press only one.";
        return false;
    }
    return take(pressed[0], binds);
}

bool pitmod::BindPicker::press_key(int vk, const char *why, Binds *binds)
{
    if (m_state == State::idle)
        return false;
    if (why != nullptr)
    {
        m_message = why;
        return false;
    }
    return take({kKeyDevice, vk}, binds);
}

bool pitmod::BindPicker::take(const Bind &b, Binds *binds)
{
    m_found = b;
    m_held = b.device == kKeyDevice ? Bind{} : b;            // keys do nothing in EasyPit as long as ReShade's menu is open
    m_state = State::idle;
    m_message.clear();
    const bool plain = m_found.device != kPadDevice && m_found.device != kKeyDevice && m_found.button <= kMaxButtons;
    const std::string button = plain ? "Button " + std::to_string(m_found.button) : button_label(m_found);
    auto name = [](int action, int at) { return std::string(kActionNames[action]) + (at == 1 ? " (second)" : ""); };
    Bind &here = binds->slot[static_cast<size_t>(m_action)][static_cast<size_t>(m_slot)];
    int action = 0, at = 0;
    if (binds->find(m_found, &action, &at))
    {
        if (action == m_action && at == kStartSlot)          // it was there from the start: now it is the picked one
            binds->slot[static_cast<size_t>(action)][kStartSlot] = {};
        else if (action == m_action)                         // already on this box: nothing changes
        {
            m_note = std::string(kActionNames[action]) + " already uses " + button + ".";
            return false;
        }
        else
        {
            // On another box: it moves here, and that box loses it. No question (v0.28.2).
            std::array<Bind, kSlots> &there = binds->slot[static_cast<size_t>(action)];
            there[static_cast<size_t>(at)] = {};
            m_note = button + " was on " + name(action, at) + ", now moved to " + name(m_action, m_slot) + ".";
            if (there == std::array<Bind, kSlots>{})
                m_note += std::string(" ") + kActionNames[action] + " has no button now.";
        }
    }
    here = m_found;
    binds->move_up();
    return true;
}

bool pitmod::bind_gone(const Bind &b, bool gamepad, const std::vector<uint32_t> &devices)
{
    if (b.button == 0 || b.device == kKeyDevice || (b.device == kPadDevice && b.button >= kHatCode))
        return false;
    return b.device == kPadDevice ? !gamepad : std::find(devices.begin(), devices.end(), b.device) == devices.end();
}

std::string pitmod::pressed_on(const std::string &device_name) { return device_name.empty() ? "wheel" : device_name; }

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
            {
                out.pit = out.pit || pressed;
                if (pressed && (out.pit_code == 0 || is_axis_code(out.pit_code)))
                    out.pit_code = b;
            }
            else if (a > kPitAction)
                out.count[a] += new_presses;
            else if (pressed || track.state().down(b))
                out.menu |= bit[a];
        }
    return out;
}
