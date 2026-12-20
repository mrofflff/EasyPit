#include "tyre_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

using pitmod::Compound;
using pitmod::DPadDir;
using pitmod::FuelChoice;
using pitmod::LayoutBox;
using pitmod::LayoutPreset;
using pitmod::TyreLayout;
using pitmod::MenuOption;
using pitmod::MenuState;
using pitmod::TyreMenu;

const char *pitmod::compound_name(Compound c)
{
    switch (c)
    {
    case Compound::medium: return "Medium";
    case Compound::hard: return "Hard";
    case Compound::soft: return "Soft";
    case Compound::inter: return "Intermediate";
    case Compound::wet: return "Wet";
    case Compound::extreme: return "Extreme";
    }
    return "?";
}

const char *pitmod::menu_state_name(MenuState s)
{
    switch (s)
    {
    case MenuState::closed: return "closed";
    case MenuState::main: return "main";
    case MenuState::wet_sub: return "wet sub-menu";
    case MenuState::fuel: return "fuel";
    case MenuState::fuel_amount: return "fuel, own amount";
    case MenuState::confirmed: return "confirmed";
    }
    return "?";
}

const char *pitmod::menu_option_name(MenuOption o)
{
    switch (o)
    {
    case MenuOption::none: return "-";
    case MenuOption::medium: return "Medium";
    case MenuOption::hard: return "Hard";
    case MenuOption::soft: return "Soft";
    case MenuOption::inter: return "Intermediate";
    case MenuOption::wet: return "Wet";
    case MenuOption::wet_entry: return "Wet entry";
    case MenuOption::back: return "Back";
    case MenuOption::fuel_finish: return "To the finish";
    case MenuOption::fuel_rain: return "To the rain";
    case MenuOption::fuel_own: return "Own amount";
    case MenuOption::more: return "5 L more";
    case MenuOption::less: return "5 L less";
    case MenuOption::set_amount: return "Set";
    case MenuOption::extreme: return "Extreme";
    }
    return "?";
}

const char *pitmod::fuel_choice_name(FuelChoice c)
{
    return c == FuelChoice::finish ? "to the finish" : c == FuelChoice::rain ? "to the rain" : "own amount";
}

MenuOption TyreMenu::fuel_option(DPadDir dir)
{
    switch (dir)
    {
    case DPadDir::up: return MenuOption::fuel_finish;
    case DPadDir::left: return MenuOption::fuel_rain;
    case DPadDir::right: return MenuOption::fuel_own;
    case DPadDir::down: return MenuOption::none;
    }
    return MenuOption::none;
}

MenuOption TyreMenu::amount_option(DPadDir dir)
{
    switch (dir)
    {
    case DPadDir::up: return MenuOption::more;
    case DPadDir::down: return MenuOption::less;
    case DPadDir::left: return MenuOption::back;
    case DPadDir::right: return MenuOption::set_amount;
    }
    return MenuOption::none;
}

MenuOption TyreMenu::main_option(DPadDir dir)
{
    switch (dir)
    {
    case DPadDir::up: return MenuOption::medium;
    case DPadDir::left: return MenuOption::hard;
    case DPadDir::right: return MenuOption::soft;
    case DPadDir::down: return MenuOption::wet_entry;
    }
    return MenuOption::none;
}

MenuOption TyreMenu::compound_option(Compound c)
{
    switch (c)
    {
    case Compound::medium: return MenuOption::medium;
    case Compound::hard: return MenuOption::hard;
    case Compound::soft: return MenuOption::soft;
    case Compound::inter: return MenuOption::inter;
    case Compound::wet: return MenuOption::wet;
    case Compound::extreme: return MenuOption::extreme;
    }
    return MenuOption::none;
}

MenuOption TyreMenu::car_option(uint32_t available, DPadDir dir)
{
    // From right to left. Two dry ones keep the order of the normal menu: the harder one on the left.
    constexpr Compound kOrder[kCompoundCount] = {Compound::soft, Compound::medium, Compound::hard, Compound::inter, Compound::wet, Compound::extreme};
    MenuOption has[kCompoundCount] = {};
    int n = 0;
    for (const Compound c : kOrder)
        if ((available & compound_bit(c)) != 0)
            has[n++] = compound_option(c);
    if (n == 2)
        return dir == DPadDir::right ? has[0] : dir == DPadDir::left ? has[1] : MenuOption::none;

    const MenuOption o = main_option(dir);
    if (o == MenuOption::wet_entry)
    {
        // Two or more wet ones: the sub-menu. Only one: that one on Down itself.
        const uint32_t wets = available & kWetCompounds;
        if ((wets & (wets - 1)) != 0)
            return o;
        for (const Compound c : {Compound::inter, Compound::wet, Compound::extreme})
            if (wets == compound_bit(c))
                return compound_option(c);
        return MenuOption::none;
    }
    Compound c;
    return option_compound(o, &c) && (available & compound_bit(c)) != 0 ? o : MenuOption::none;
}

MenuOption TyreMenu::wet_option(DPadDir dir)
{
    switch (dir)
    {
    case DPadDir::up: return MenuOption::none;
    case DPadDir::left: return MenuOption::inter;
    case DPadDir::right: return MenuOption::wet;
    case DPadDir::down: return MenuOption::back;
    }
    return MenuOption::none;
}

bool TyreMenu::option_compound(MenuOption o, Compound *out)
{
    switch (o)
    {
    case MenuOption::medium: *out = Compound::medium; return true;
    case MenuOption::hard: *out = Compound::hard; return true;
    case MenuOption::soft: *out = Compound::soft; return true;
    case MenuOption::inter: *out = Compound::inter; return true;
    case MenuOption::wet: *out = Compound::wet; return true;
    case MenuOption::extreme: *out = Compound::extreme; return true;
    default: return false;
    }
}

bool TyreMenu::option_available(MenuOption o) const
{
    Compound c;
    if (option_compound(o, &c))
        return available(c);
    if (o == MenuOption::wet_entry)
        return (m_available & kWetCompounds) != 0;
    switch (o)
    {
    case MenuOption::fuel_finish: return m_fuel.finish >= 0;
    case MenuOption::fuel_rain: return m_fuel.rain >= 0;
    case MenuOption::fuel_own: return m_fuel.capacity > 0;
    case MenuOption::more: return m_own < m_fuel.capacity;
    case MenuOption::less: return m_own > 0;
    case MenuOption::back: case MenuOption::set_amount: return true;
    default: return false;
    }
}

bool TyreMenu::custom_choice(MenuOption o)
{
    for (const MenuOption c : kCustomChoices)
        if (c == o)
            return true;
    return false;
}

const char *TyreMenu::custom_key(MenuOption o)
{
    switch (o)
    {
    case MenuOption::medium: return "Medium";
    case MenuOption::hard: return "Hard";
    case MenuOption::soft: return "Soft";
    case MenuOption::wet_entry: return "WetMenu";
    case MenuOption::inter: return "Intermediate";
    case MenuOption::wet: return "Wet";
    case MenuOption::extreme: return "Extreme";
    default: return "None";
    }
}

bool TyreMenu::custom_from_key(const char *key, MenuOption *out)
{
    if (key == nullptr)
        return false;
    for (const MenuOption c : kCustomChoices)
        if (std::strcmp(key, custom_key(c)) == 0)
        {
            *out = c;
            return true;
        }
    return false;
}

const char *TyreMenu::custom_label(MenuOption o)
{
    if (o == MenuOption::wet_entry)
        return "Wet tyres (sub-menu)";
    if (o == MenuOption::none)
        return "Nothing";
    return menu_option_name(o);
}

const char *pitmod::layout_preset_name(LayoutPreset p)
{
    switch (p)
    {
    case LayoutPreset::cross: return "Cross (A)";
    case LayoutPreset::row: return "One row (B)";
    case LayoutPreset::two_two: return "2 + 2 (C)";
    case LayoutPreset::six: return "All 6 tyres (D)";
    case LayoutPreset::custom: return "Custom";
    }
    return "?";
}

const char *pitmod::layout_preset_key(LayoutPreset p)
{
    switch (p)
    {
    case LayoutPreset::cross: return "Cross";
    case LayoutPreset::row: return "Row";
    case LayoutPreset::two_two: return "TwoTwo";
    case LayoutPreset::six: return "Six";
    case LayoutPreset::custom: return "Custom";
    }
    return "?";
}

bool pitmod::layout_preset_from_key(const char *key, LayoutPreset *out)
{
    if (key == nullptr)
        return false;
    for (int i = 0; i < kLayoutPresets; ++i)
        if (std::strcmp(key, layout_preset_key(static_cast<LayoutPreset>(i))) == 0)
        {
            *out = static_cast<LayoutPreset>(i);
            return true;
        }
    return false;
}

namespace
{
    constexpr int8_t kUp = 0, kDown = 1, kLeft = 2, kRight = 3;
    constexpr const char *kDirWords[pitmod::kDPadDirCount] = {"Up", "Down", "Left", "Right"};
}

TyreLayout TyreLayout::make(LayoutPreset p, uint32_t available)
{
    using O = MenuOption;
    TyreLayout l;
    l.preset = p == LayoutPreset::custom ? LayoutPreset::cross : p;
    auto put = [&l](int i, O o, float x, float y, int8_t dir) { l.box[i] = {o, x, y, dir}; };
    switch (l.preset)
    {
    case LayoutPreset::cross:            // as the usual menu; Move right goes round: Up, Right, Down, Left
        l.count = 4;
        put(0, O::medium, 1, 0, kUp);
        put(1, O::soft, 2, 1, kRight);
        put(2, O::wet_entry, 1, 2, kDown);
        put(3, O::hard, 0, 1, kLeft);
        break;
    case LayoutPreset::two_two:          // the cross turned by 45 degrees: the D-pad does the same as in the cross
        l.count = 4;
        put(0, O::medium, 0, 0, kUp);
        put(1, O::soft, 1, 0, kRight);
        put(2, O::wet_entry, 1, 1, kDown);
        put(3, O::hard, 0, 1, kLeft);
        break;
    case LayoutPreset::six:              // dry on top, wet below; no D-pad direction: Left / Right move, Up picks
        l.count = 6;
        put(0, O::soft, 0, 0, -1);
        put(1, O::medium, 1, 0, -1);
        put(2, O::hard, 2, 0, -1);
        put(3, O::inter, 0, 1, -1);
        put(4, O::wet, 1, 1, -1);
        put(5, O::extreme, 2, 1, -1);
        break;
    case LayoutPreset::row:
    default:
    {
        l.count = 0;
        for (const Compound c : {Compound::soft, Compound::medium, Compound::hard, Compound::inter, Compound::wet, Compound::extreme})
            if ((available & compound_bit(c)) != 0)
            {
                put(l.count, TyreMenu::compound_option(c), static_cast<float>(l.count), 0, -1);
                ++l.count;
            }
        if (l.count == 0)
            return make(LayoutPreset::row, kUsualCompounds);
        break;
    }
    }
    return l;
}

TyreLayout TyreLayout::cross(const MenuOption (&at)[kDPadDirCount])
{
    TyreLayout l = make(LayoutPreset::cross);
    for (int i = 0; i < l.count; ++i)
    {
        const MenuOption o = at[l.box[i].dir];
        l.box[i].option = TyreMenu::custom_choice(o) ? o : MenuOption::none;
    }
    return l;
}

TyreLayout TyreLayout::for_car(uint32_t available) const
{
    return preset == LayoutPreset::row ? make(LayoutPreset::row, available) : *this;
}

int TyreLayout::box_at_dir(DPadDir d) const
{
    for (int i = 0; i < count; ++i)
        if (box[i].dir == static_cast<int8_t>(d))
            return i;
    return -1;
}

bool TyreLayout::any_dir() const
{
    for (int i = 0; i < count; ++i)
        if (box[i].dir >= 0)
            return true;
    return false;
}

int TyreLayout::find(MenuOption o) const
{
    for (int i = 0; i < count; ++i)
        if (o != MenuOption::none && box[i].option == o)
            return i;
    return -1;
}

void TyreLayout::set_option(int i, MenuOption o)
{
    if (i < 0 || i >= count || !TyreMenu::custom_choice(o) || box[i].option == o)
        return;
    if (preset == LayoutPreset::row)
        preset = LayoutPreset::custom;   // the row follows the car's tyres; with a tyre of the driver's own it is frozen
    if (const int other = find(o); other >= 0)
        box[other].option = box[i].option;
    box[i].option = o;
}

void TyreLayout::set_dir(int i, int dir)
{
    if (i < 0 || i >= count || dir < -1 || dir >= kDPadDirCount || box[i].dir == dir)
        return;
    if (dir >= 0)
        if (const int other = box_at_dir(static_cast<DPadDir>(dir)); other >= 0)
            box[other].dir = box[i].dir;
    box[i].dir = static_cast<int8_t>(dir);
}

bool TyreLayout::move(int i, float x, float y)
{
    if (i < 0 || i >= count || !std::isfinite(x) || !std::isfinite(y))
        return false;
    x = std::clamp(std::round(x / kSnap) * kSnap, 0.0f, kMaxX);
    y = std::clamp(std::round(y / kSnap) * kSnap, 0.0f, kMaxY);
    if (x == box[i].x && y == box[i].y)
        return false;
    // A box is one wide and one high, its gap included; two boxes may touch, not overlap.
    for (int o = 0; o < count; ++o)
        if (o != i && std::fabs(box[o].x - x) < 0.999f && std::fabs(box[o].y - y) < 0.999f)
            return false;
    box[i].x = x;
    box[i].y = y;
    preset = LayoutPreset::custom;
    return true;
}

void TyreLayout::bounds(float *x0, float *y0, float *x1, float *y1) const
{
    *x0 = *y0 = 0;
    *x1 = *y1 = 1;
    for (int i = 0; i < count; ++i)
    {
        if (i == 0 || box[i].x < *x0) *x0 = box[i].x;
        if (i == 0 || box[i].y < *y0) *y0 = box[i].y;
        if (i == 0 || box[i].x + 1 > *x1) *x1 = box[i].x + 1;
        if (i == 0 || box[i].y + 1 > *y1) *y1 = box[i].y + 1;
    }
}

std::string TyreLayout::text() const
{
    std::string out;
    for (int i = 0; i < count; ++i)
    {
        char one[64];
        std::snprintf(one, sizeof(one), "%s%s %g %g %s", i == 0 ? "" : "; ", TyreMenu::custom_key(box[i].option), box[i].x, box[i].y,
            box[i].dir >= 0 ? kDirWords[box[i].dir] : "-");
        out += one;
    }
    return out;
}

bool TyreLayout::set_text(const std::string &text)
{
    TyreLayout read = *this;
    read.count = 0;
    std::istringstream all(text);
    std::string part;
    while (std::getline(all, part, ';'))
    {
        std::istringstream in(part);
        std::string option, dir, rest;
        float x = 0, y = 0;
        if (!(in >> option >> x >> y >> dir) || (in >> rest) || read.count == kMaxBoxes)
            return false;
        LayoutBox b;
        int8_t d = -1;
        for (int8_t k = 0; k < kDPadDirCount; ++k)
            if (dir == kDirWords[k])
                d = k;
        if (!TyreMenu::custom_from_key(option.c_str(), &b.option) || (d < 0 && dir != "-") || !std::isfinite(x) || !std::isfinite(y) ||
            x < 0 || y < 0 || x > kMaxX || y > kMaxY)
            return false;
        b.x = x;
        b.y = y;
        b.dir = d;
        // A tyre or a direction that is already in a box before this one is left out here.
        if (read.find(b.option) >= 0)
            b.option = MenuOption::none;
        if (d >= 0 && read.box_at_dir(static_cast<DPadDir>(d)) >= 0)
            b.dir = -1;
        read.box[read.count++] = b;
    }
    if (read.count == 0)
        return false;
    for (int i = read.count; i < kMaxBoxes; ++i)
        read.box[i] = {};
    *this = read;
    return true;
}

void TyreMenu::set_custom_layout(bool on, const MenuOption (&at)[kDPadDirCount])
{
    set_layout(on, TyreLayout::cross(at));
}

void TyreMenu::set_layout(bool on, const TyreLayout &layout)
{
    m_custom = on;
    m_layout = layout;
    m_layout.count = std::clamp(m_layout.count, 0, kMaxBoxes);
    for (int i = 0; i < m_layout.count; ++i)
        if (!custom_choice(m_layout.box[i].option))
            m_layout.box[i].option = MenuOption::none;
}

MenuOption TyreMenu::option_at(DPadDir dir) const
{
    if (m_state == MenuState::main && m_custom)
    {
        const TyreLayout l = layout();
        const int i = l.box_at_dir(dir);
        return i >= 0 ? l.box[i].option : MenuOption::none;
    }
    if (m_state == MenuState::main)
        return m_follow && m_known ? car_option(m_available, dir) : main_option(dir);
    if (m_state == MenuState::wet_sub)
        return dir == DPadDir::up ? (available(Compound::extreme) ? MenuOption::extreme : MenuOption::none) : wet_option(dir);
    if (m_state == MenuState::fuel)
        return fuel_option(dir);
    if (m_state == MenuState::fuel_amount)
        return amount_option(dir);
    return MenuOption::none;
}

void TyreMenu::open_menu(const char *reason, Events &ev)
{
    m_state = MenuState::main;
    m_highlight = MenuOption::none;
    m_fuel_picked = false;
    m_choice = FuelChoice::finish;
    m_was_closed_by_game = false;
    Event e{Event::Type::opened};
    e.reason = reason;
    e.new_request = m_new_request;
    m_new_request = false;
    ev.push_back(e);
}

void TyreMenu::close(const char *reason, Events &ev)
{
    if (m_state == MenuState::closed)
        return;
    m_state = MenuState::closed;
    m_highlight = MenuOption::none;
    Event e{Event::Type::closed};
    e.reason = reason;
    ev.push_back(e);
}

TyreMenu::Events TyreMenu::update(const Inputs &in, uint64_t now_ms)
{
    Events ev;
    m_eligible = in.playing && in.guard_active;
    m_new_request = m_new_request || in.no_request;

    const bool requested_edge = in.pit_requested && !m_prev_requested;
    const bool cleared_edge = !in.pit_requested && m_prev_requested;
    m_prev_requested = in.pit_requested;

    if (cleared_edge)
    {
        m_armed = false;
        m_was_closed_by_game = false;
        // A confirm message that is already showing finishes on its own (tick); an open menu closes now.
        if (consuming())
            close("pit request cleared", ev);
    }
    if (in.no_request)
        m_in_box = m_stop_over = false;
    else if (m_eligible)                // during a pause or a restart the pit mode says nothing about the stop
    {
        m_stop_over = in.leaving && (m_stop_over || m_in_box);
        // Silverstone 2026-12-15: nothing picked, and the menu covered the screen for the whole 45 s stop. Once the car stands in
        // the box the crew works from what the game has; a pick now would only count for the next stop.
        if (!m_in_box && in.in_box)
        {
            m_armed = m_was_closed_by_game = false;
            if (consuming())
                close("the car stopped in the box", ev);
        }
        if (m_in_box && !in.in_box)
        {
            m_armed = m_was_closed_by_game = false;
            m_new_request = true;
            if (consuming())
                close("the stop is done", ev);
        }
        m_in_box = in.in_box;
    }
    if (requested_edge && !m_stop_over)
        m_armed = true;

    // Not eligible: pause, garage/results menu, guard passive (multiplayer, replay, lost shared memory).
    if (!m_eligible && m_state != MenuState::closed)
    {
        const bool reopen = consuming() && m_armed;
        close(!in.guard_active ? "session guard passive" : "game not playing", ev);
        m_was_closed_by_game = reopen;
    }

    if (m_eligible && m_armed && m_state == MenuState::closed)
        open_menu(requested_edge ? "pit requested" : (m_was_closed_by_game ? "playing again, pit request still pending" : "pit request pending"), ev);

    time_out(now_ms, ev);   // can also run out between frames; handled here as well as in tick()
    return ev;
}

TyreMenu::Events TyreMenu::tick(uint64_t now_ms)
{
    Events ev;
    time_out(now_ms, ev);
    return ev;
}

void TyreMenu::time_out(uint64_t now_ms, Events &ev)
{
    if (m_state == MenuState::confirmed && now_ms - m_confirmed_at >= kConfirmMessageMs)
        close("confirm message shown", ev);
    else if (m_state == MenuState::fuel_amount && now_ms - m_fuel_press_at >= kFuelMs)
        pick_fuel(FuelChoice::own, m_own, now_ms, ev);
    else if (m_state == MenuState::fuel && now_ms - m_fuel_press_at >= kFuelMs)
        close("no fuel picked, it stays as it was set with the tyre", ev);
}

void TyreMenu::pick_fuel(FuelChoice c, int litres, uint64_t now_ms, Events &ev)
{
    m_state = MenuState::confirmed;
    m_confirmed_at = now_ms;
    m_fuel_picked = true;
    m_choice = c;
    m_picked_litres = litres;
    Event e{Event::Type::fuel};
    e.fuel = c;
    e.litres = litres;
    ev.push_back(e);
}

bool TyreMenu::ready(uint64_t now_ms)
{
    if (!consuming() || !m_eligible)
        return false;
    if (m_state == MenuState::fuel || m_state == MenuState::fuel_amount)
        m_fuel_press_at = now_ms;
    return true;
}

void TyreMenu::ignore(const char *reason, Event::Input input, DPadDir dir, int box, MenuOption opt, Events &ev)
{
    Event e{Event::Type::ignored};
    e.input = input;
    e.dir = dir;
    e.box = box;
    e.option = opt;
    e.reason = reason;
    ev.push_back(e);
}

bool TyreMenu::press(DPadDir dir, uint64_t now_ms, Events *events)
{
    Events local;
    Events &ev = events != nullptr ? *events : local;
    if (!ready(now_ms))
        return false;
    if (m_state == MenuState::main && m_custom)
    {
        const TyreLayout l = layout();
        if (!l.any_dir())
        {
            // No box answers to the D-pad: Left / Right move the highlight, Up picks it.
            if (dir == DPadDir::left || dir == DPadDir::right)
            {
                MenuOption list[kMaxBoxes];
                const int n = view_options(list);
                if (n == 0)
                {
                    ignore("nothing to pick", Event::Input::dir, dir, -1, MenuOption::none, ev);
                    return true;
                }
                int at = -1;
                for (int i = 0; i < n; ++i)
                    if (list[i] == m_highlight)
                        at = i;
                const int delta = dir == DPadDir::right ? 1 : -1;
                at = at < 0 ? (delta > 0 ? 0 : n - 1) : (at + delta + n) % n;
                m_highlight = list[at];
                Event e{Event::Type::highlight};
                e.option = m_highlight;
                e.dir = dir;
                e.box = l.find(m_highlight);
                ev.push_back(e);
                return true;
            }
            if (dir == DPadDir::up)
            {
                if (m_highlight == MenuOption::none || l.find(m_highlight) < 0)
                    ignore("nothing lit", Event::Input::dir, dir, -1, MenuOption::none, ev);
                else
                    choose(m_highlight, Event::Input::dir, dir, l.find(m_highlight), now_ms, ev);
                return true;
            }
            ignore("nothing in this direction", Event::Input::dir, dir, -1, MenuOption::none, ev);
            return true;
        }
        const int i = l.box_at_dir(dir);
        return take(i >= 0 ? l.box[i].option : MenuOption::none, Event::Input::dir, dir, i, now_ms, ev);
    }
    return take(option_at(dir), Event::Input::dir, dir, -1, now_ms, ev);
}

bool TyreMenu::press_box(int i, uint64_t now_ms, Events *events)
{
    Events local;
    Events &ev = events != nullptr ? *events : local;
    if (!ready(now_ms))
        return false;
    if (m_state != MenuState::main || !m_custom)
    {
        ignore(m_custom ? "box buttons only pick in the tyre view" : "the own tyre layout is off", Event::Input::box, DPadDir::up, i, MenuOption::none, ev);
        return true;
    }
    const TyreLayout l = layout();
    if (i < 0 || i >= l.count)
    {
        ignore("this layout has no such box", Event::Input::box, DPadDir::up, i, MenuOption::none, ev);
        return true;
    }
    const DPadDir dir = l.box[i].dir >= 0 ? static_cast<DPadDir>(l.box[i].dir) : DPadDir::up;
    return take(l.box[i].option, Event::Input::box, dir, i, now_ms, ev);
}

int TyreMenu::view_options(MenuOption (&out)[kMaxBoxes]) const
{
    int n = 0;
    if (m_state == MenuState::main && m_custom)
    {
        const TyreLayout l = layout();
        for (int i = 0; i < l.count && n < kMaxBoxes; ++i)
            if (l.box[i].option != MenuOption::none && option_available(l.box[i].option))
                out[n++] = l.box[i].option;
        return n;
    }
    for (const DPadDir d : {DPadDir::up, DPadDir::right, DPadDir::down, DPadDir::left})   // round, as a knob turns
    {
        const MenuOption o = option_at(d);
        if (o != MenuOption::none && option_available(o))
            out[n++] = o;
    }
    return n;
}

bool TyreMenu::step(int delta, uint64_t now_ms, Events *events)
{
    Events local;
    Events &ev = events != nullptr ? *events : local;
    const Event::Input input = delta < 0 ? Event::Input::move_left : Event::Input::move_right;
    if (!ready(now_ms))
        return false;
    MenuOption list[kMaxBoxes];
    const int n = view_options(list);
    if (n == 0 || delta == 0)
    {
        ignore("nothing to pick", input, DPadDir::up, -1, MenuOption::none, ev);
        return true;
    }
    int at = -1;
    for (int i = 0; i < n; ++i)
        if (list[i] == m_highlight)
            at = i;
    const int d = delta > 0 ? 1 : -1;
    at = at < 0 ? (d > 0 ? 0 : n - 1) : (at + d + n) % n;
    m_highlight = list[at];
    Event e{Event::Type::highlight};
    e.input = input;
    e.option = m_highlight;
    e.box = m_state == MenuState::main && m_custom ? layout().find(m_highlight) : -1;
    ev.push_back(e);
    return true;
}

bool TyreMenu::confirm(uint64_t now_ms, Events *events)
{
    Events local;
    Events &ev = events != nullptr ? *events : local;
    if (!ready(now_ms))
        return false;
    MenuOption list[kMaxBoxes];
    const int n = view_options(list);
    bool shown = false;
    for (int i = 0; i < n; ++i)
        shown = shown || list[i] == m_highlight;
    if (m_highlight == MenuOption::none || !shown)
    {
        ignore("nothing lit", Event::Input::confirm, DPadDir::up, -1, MenuOption::none, ev);
        return true;
    }
    choose(m_highlight, Event::Input::confirm, DPadDir::up, m_state == MenuState::main && m_custom ? layout().find(m_highlight) : -1, now_ms, ev);
    return true;
}

bool TyreMenu::take(MenuOption opt, Event::Input input, DPadDir dir, int box, uint64_t now_ms, Events &ev)
{
    const bool fuel = m_state == MenuState::fuel || m_state == MenuState::fuel_amount;
    if (opt == MenuOption::none)
    {
        ignore(input == Event::Input::box ? "nothing in this box" : "nothing in this direction", input, dir, box, opt, ev);
        return true;
    }
    if (!option_available(opt))
    {
        ignore(fuel ? "not possible now" : "not available for this car", input, dir, box, opt, ev);
        return true;
    }
    // One press each in the own amount, and for Back; with double press off, everywhere.
    if (m_state == MenuState::fuel_amount || opt == MenuOption::back || !m_double || m_highlight == opt)
    {
        choose(opt, input, dir, box, now_ms, ev);
        return true;
    }
    m_highlight = opt;
    Event e{Event::Type::highlight};
    e.input = input;
    e.option = opt;
    e.dir = dir;
    e.box = box;
    ev.push_back(e);
    return true;
}

void TyreMenu::choose(MenuOption opt, Event::Input input, DPadDir dir, int box, uint64_t now_ms, Events &ev)
{
    if (m_state == MenuState::fuel_amount)
    {
        // The amount is on the screen before it is set.
        if (opt == MenuOption::set_amount)
        {
            pick_fuel(FuelChoice::own, m_own, now_ms, ev);
            return;
        }
        Event e{opt == MenuOption::back ? Event::Type::fuel_back : Event::Type::fuel_amount};
        e.input = input;
        if (opt == MenuOption::back)
        {
            m_state = MenuState::fuel;
            m_highlight = MenuOption::none;
        }
        else
        {
            // To the next multiple of 5 in that direction.
            m_own = opt == MenuOption::more ? (m_own / kFuelStep + 1) * kFuelStep : (m_own + kFuelStep - 1) / kFuelStep * kFuelStep - kFuelStep;
            m_own = std::clamp(m_own, 0, m_fuel.capacity);
        }
        e.litres = m_own;
        ev.push_back(e);
        return;
    }

    if (opt == MenuOption::back)
    {
        // Back goes straight to the main menu: nothing highlighted there.
        m_state = MenuState::main;
        m_highlight = MenuOption::none;
        Event e{Event::Type::wet_sub_back};
        e.input = input;
        ev.push_back(e);
        return;
    }

    if (opt == MenuOption::wet_entry)
    {
        m_state = MenuState::wet_sub;
        m_highlight = MenuOption::none;
        Event e{Event::Type::wet_sub_open};
        e.input = input;
        ev.push_back(e);
        return;
    }

    if (opt == MenuOption::fuel_finish || opt == MenuOption::fuel_rain)
    {
        const bool rain = opt == MenuOption::fuel_rain;
        pick_fuel(rain ? FuelChoice::rain : FuelChoice::finish, rain ? m_fuel.rain : m_fuel.finish, now_ms, ev);
        return;
    }
    if (opt == MenuOption::fuel_own)
    {
        m_state = MenuState::fuel_amount;
        m_highlight = MenuOption::none;
        m_own = std::clamp(m_fuel.finish >= 0 ? m_fuel.finish : kFuelStart, 0, m_fuel.capacity);
        Event e{Event::Type::fuel_amount};
        e.input = input;
        e.litres = m_own;
        ev.push_back(e);
        return;
    }

    Compound c = Compound::medium;
    option_compound(opt, &c);
    m_fuel_picked = false;
    m_state = MenuState::confirmed;
    m_highlight = opt;
    m_has_confirmed = true;
    m_confirmed = c;
    m_confirmed_at = now_ms;
    m_armed = false;   // no reopen until the pit request is cleared and made again
    Event e{Event::Type::confirm};
    e.input = input;
    e.option = opt;
    e.compound = c;
    e.dir = dir;
    e.box = box;
    ev.push_back(e);
    if (m_fuel.ask && m_fuel.capacity > 0)
    {
        m_state = MenuState::fuel;
        m_highlight = MenuOption::none;
        m_fuel_press_at = now_ms;
        ev.push_back(Event{Event::Type::fuel_open});
    }
}
