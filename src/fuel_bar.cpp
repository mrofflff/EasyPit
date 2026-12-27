#include "fuel_bar.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

using pitmod::FuelBar;
using pitmod::FuelModel;

namespace
{
    constexpr uint32_t kRaceRacing = 2, kPitInBox = 2, kSessionRace = 5;   // ams2 enums, checked in monitor.cpp
}

void FuelBar::set_hint(const char *text, bool ready)
{
    std::snprintf(m_view.hint, sizeof(m_view.hint), "%s", text);
    m_view.hint_ready = ready;
    // "Fuel stopped, changing tyres, 8 s left" (crew_log::button_text) -> a box "FUEL STOPPED" and "Changing tyres  8 s" under it.
    static constexpr char kStopped[] = "Fuel stopped";
    m_view.fuel_stopped = std::strncmp(text, kStopped, sizeof(kStopped) - 1) == 0;
    m_view.stopped_detail[0] = '\0';
    if (!m_view.fuel_stopped)
        return;
    const char *rest = text + sizeof(kStopped) - 1;
    while (*rest == ',' || *rest == ' ')
        ++rest;
    char what[48] = "";
    int left = -1;
    const char *comma = std::strrchr(rest, ',');
    const char *secs = comma != nullptr ? comma + 1 : rest;
    while (*secs == ' ')
        ++secs;
    int n = 0, used = 0;
    if (std::sscanf(secs, "%d s left%n", &n, &used) == 1 && used > 0 && secs[used] == '\0')
    {
        left = n;
        const size_t len = comma != nullptr ? static_cast<size_t>(comma - rest) : 0;
        std::snprintf(what, sizeof(what), "%.*s", static_cast<int>(std::min(len, sizeof(what) - 1)), rest);
    }
    else
        std::snprintf(what, sizeof(what), "%s", rest);
    if (what[0] == '\0' && left >= 0)
        std::snprintf(what, sizeof(what), "car goes in");
    what[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(what[0])));
    if (left >= 0)
        std::snprintf(m_view.stopped_detail, sizeof(m_view.stopped_detail), "%s  %d s", what, left);
    else
        std::snprintf(m_view.stopped_detail, sizeof(m_view.stopped_detail), "%s", what);
}

void FuelBar::set_repair(bool box, float seconds, bool pressed, bool message)
{
    m_view.repairing = box;
    m_view.repair_blink = box && pressed;
    m_view.repair_detail[0] = '\0';
    if (!box)
        return;
    if (message || seconds < 0.0f)
        std::snprintf(m_view.repair_detail, sizeof(m_view.repair_detail), "%s", pressed ? "Repair not finished, the crew finishes" : "The crew repairs");
    else
        std::snprintf(m_view.repair_detail, sizeof(m_view.repair_detail), "Repairing for %.1f s", static_cast<double>(seconds));
}

void pitmod::PitTimer::update(uint64_t ms, bool in_box, bool crew_known, bool work, bool released)
{
    if (in_box && !m_in)
    {
        *this = PitTimer{};
        m_first = true;   // what the crew said is from the last stop until it hears of this one
    }
    else
        m_first = false;
    m_in = in_box;
    if (in_box && !m_started && (!crew_known || (work && !m_first)))
    {
        m_started = true;
        m_from = ms;
    }
    // v0.49.1: "released" is only believed once it was false in this stop. The crew's state of the last stop (the mod's release,
    // or the crew's own end after a press) stays until the crew begins the new one, which can be after the first fuel.
    if (in_box && !released)
        m_fresh = true;
    if (m_started && !m_done && ((released && m_fresh) || !in_box))
    {
        m_done = true;
        m_to = ms;
    }
}

float pitmod::PitTimer::seconds(uint64_t ms) const
{
    if (!m_started)
        return -1.0f;
    return static_cast<float>((m_done ? m_to : std::max(ms, m_from)) - m_from) / 1000.0f;
}

int pitmod::digits(int n)
{
    int d = n < 0 ? 2 : 1;
    for (n = n < 0 ? -n : n; n >= 10; n /= 10)
        ++d;
    return d;
}

std::string pitmod::laps_text(int tenths)
{
    if (tenths == 0)
        return "Checkered flag";
    std::string out = std::to_string(tenths / 10);
    if (tenths % 10 != 0)
        out += "." + std::to_string(tenths % 10);
    return out + (tenths == 10 ? " lap" : " laps");
}

pitmod::Ruler pitmod::Ruler::make(const Input &in)
{
    Ruler r;
    const float w = in.x1 - in.x0;
    if (w <= 0.0f || !(in.minutes > 0.0f))
        return r;
    const float ppm = w / in.minutes;
    const int last = static_cast<int>(std::floor(in.minutes + 1e-3f));
    const float label_w = static_cast<float>(digits(in.clock_at >= 0.0f ? static_cast<int>(in.clock_at) : last)) * in.char_w;
    static constexpr int kSteps[][2] = {{1, 5}, {5, 10}, {5, 15}, {10, 30}, {15, 60}, {30, 60}, {30, 120}, {60, 240}};
    r.step = kSteps[std::size(kSteps) - 1][0];
    r.big_step = kSteps[std::size(kSteps) - 1][1];
    for (const auto &k : kSteps)
        if (static_cast<float>(k[0]) * ppm >= in.min_tick_px && static_cast<float>(k[1]) * ppm >= label_w + in.label_gap)
        {
            r.step = k[0];
            r.big_step = k[1];
            break;
        }

    // The numbers next to the signs, and "finish NN >".
    if (in.flag_x >= 0.0f && in.flag_min >= 0)
    {
        const float tw = static_cast<float>(digits(in.flag_min)) * in.sym_char_w;
        r.flag = {in.flag_x + in.flag_w + in.gap, in.flag_x + in.flag_w + in.gap + tw};
        if (r.flag.x1 > in.x1 + 4.0f)
            r.flag = {in.flag_x - in.gap - tw, in.flag_x - in.gap};
    }
    // v0.45: "0:00" over the race clock's end, centred, or ending a gap left of the flag's pole when that is near; never past x0.
    if (in.clock_x >= 0.0f)
    {
        const float tw = in.clock_w > 0.0f ? in.clock_w : 4.0f * in.sym_char_w;
        float x1 = in.clock_x + tw * 0.5f;
        if (in.flag_x >= 0.0f && in.flag_x > in.clock_x)
            x1 = std::min(x1, in.flag_x - 2.0f * in.gap);
        x1 = std::max(x1, in.x0 + tw);
        r.clock = {x1 - tw, x1};
        // "last lap" in the middle of what is left between "0:00" and the flag (or the bar's end), if it fits.
        // If it has no room, "0:00" moves to end at its tick, which gives it half the label more.
        const float end = in.flag_x >= 0.0f ? in.flag_x - 2.0f * in.gap : in.x1;
        for (int left = 0; left < 2 && r.section.x0 < 0.0f && in.section_w > 0.0f; ++left)
        {
            Box c = r.clock;
            if (left == 1)
            {
                const float x = std::max(in.clock_x, in.x0 + tw);
                c = {x - tw, x};
            }
            const float start = std::max(c.x1, in.clock_x) + 2.0f * in.gap;
            if (end - start >= in.section_w)
            {
                const float mid = (start + end) * 0.5f;
                r.clock = c;
                r.section = {mid - in.section_w * 0.5f, mid + in.section_w * 0.5f};
            }
        }
    }
    if (in.rain_x >= 0.0f)
    {
        const float tw = in.rain_min >= 0 ? static_cast<float>(digits(in.rain_min)) * in.sym_char_w : 0.0f;
        r.rain = {in.rain_x + in.rain_w + in.gap, in.rain_x + in.rain_w + in.gap + tw};
        const bool hits_flag = in.flag_x >= 0.0f && (touch(r.rain.x0, r.rain.x1, r.flag.x0, r.flag.x1, in.gap) ||
            touch(r.rain.x0, r.rain.x1, in.flag_x, in.flag_x + in.flag_w, in.gap));
        const bool hits_clock = touch(r.rain.x0, r.rain.x1, r.clock.x0, r.clock.x1, in.gap) || touch(r.rain.x0, r.rain.x1, r.section.x0, r.section.x1, in.gap);
        if (r.rain.x1 > in.x1 + 4.0f || hits_flag || hits_clock)
            r.rain = {in.rain_x - in.rain_w - in.gap - tw, in.rain_x - in.rain_w - in.gap};
        // The cloud itself over "last lap": that text goes (the cloud matters more).
        if (touch(r.section.x0, r.section.x1, in.rain_x - in.rain_w, in.rain_x + in.rain_w) || touch(r.section.x0, r.section.x1, r.rain.x0, r.rain.x1))
            r.section = {};
    }
    if (in.finish_beyond >= 0.0f)
    {
        const int m = static_cast<int>(std::floor(in.finish_beyond));
        const float tw = in.beyond_w > 0.0f ? in.beyond_w : static_cast<float>(9 + digits(m)) * in.sym_char_w;   // "finish " + digits + " >"
        r.beyond = {in.x1 - tw, in.x1};
    }

    // v0.49.4: a timed race: ticks at whole minutes of the race clock (0:00 at clock_at, counting up to the left); they move with the clock.
    const bool clock_mode = in.clock_at >= 0.0f;
    const int first = clock_mode ? std::max(0, static_cast<int>(std::ceil((in.clock_at - in.minutes) / static_cast<float>(r.step) - 1e-3f))) * r.step : 0;
    const int end = clock_mode ? static_cast<int>(std::floor(in.clock_at + 1e-3f)) : last;
    for (int m = first; m <= end; m += r.step)
    {
        const float x = in.x0 + (clock_mode ? in.clock_at - static_cast<float>(m) : static_cast<float>(m)) * ppm;
        if (clock_mode && x < in.x0 - 0.5f)
            continue;
        if (in.ticks_to >= 0.0f && x > in.ticks_to + 0.5f)
            break;   // v0.45: past the clock's 0:00 (or the flag) the ruler is the last lap, not minutes
        const bool big = m % r.big_step == 0;
        r.ticks.push_back({x, big});
        if (!big)
            continue;
        const float tw = static_cast<float>(digits(m)) * in.char_w;
        Label l{x - tw * 0.5f, x + tw * 0.5f, m, false};
        l.hidden = touch(l.x0, l.x1, r.flag.x0, r.flag.x1) || touch(l.x0, l.x1, r.rain.x0, r.rain.x1) || touch(l.x0, l.x1, r.beyond.x0, r.beyond.x1) ||
            touch(l.x0, l.x1, r.clock.x0, r.clock.x1);
        // v0.34: also a number under the flag or the cloud itself ("1" left of the flag where "15" was half covered).
        if (in.flag_x >= 0.0f)
            l.hidden = l.hidden || touch(l.x0, l.x1, in.flag_x, in.flag_x + in.flag_w);
        if (in.rain_x >= 0.0f)
            l.hidden = l.hidden || touch(l.x0, l.x1, in.rain_x - in.rain_w, in.rain_x + in.rain_w);
        // v0.49.5: the live race clock at the start of the bar ("24:37") wins over a number under it.
        if (clock_mode && in.now_w > 0.0f)
            l.hidden = l.hidden || l.x0 < in.x0 + in.now_w + in.gap;
        r.labels.push_back(l);
    }
    return r;
}

FuelBar::Event FuelBar::update(const FuelModel &model, const FuelModel::Sample &s, float rain_minute, bool aim_for_rain, bool raining)
{
    Event e;
    const bool running = s.playing && s.race_state == kRaceRacing;
    const bool in_box = s.race_state == kRaceRacing && s.pit_mode == kPitInBox;
    if (in_box && !m_in_box)
    {
        m_view = View{};
        m_view.arrived = s.fuel;
        m_frozen = false;
        m_crew_litres = -1;
        e.type = Event::Type::stopped;
    }
    else if (!in_box && m_in_box)
    {
        m_left_at = s.ms;
        e.type = Event::Type::left;
    }
    m_in_box = in_box;

    const bool linger = !in_box && m_left_at != 0 && s.ms - m_left_at < kLingerMs;
    m_view.visible = running && (in_box || linger);
    if (in_box || e.type == Event::Type::left)
    {
        fill(model, s, rain_minute, aim_for_rain);
        m_view.raining = raining;
    }
    return e;
}

void FuelBar::fill(const FuelModel &model, const FuelModel::Sample &s, float rain_minute, bool aim_for_rain)
{
    View &v = m_view;
    v.capacity = s.capacity;
    v.fuel = s.fuel;

    FuelModel::Outlook finish = model.outlook();
    // v0.45: the finish stays as it was when the car stopped (the first tick that knew it); only the zone follows the fuel.
    // Switching the safety margin in the box counts at once, as for the litres.
    if (m_frozen && finish.quality == m_finish.quality && m_frozen_margin == model.settings().safety_margin)
    {
        finish.has_target = m_finish.has_target;
        finish.target_laps = m_finish.target_laps;
        finish.needed = m_finish.needed;
        finish.red_below = m_finish.red_below;
        finish.green_above = m_finish.green_above;
        finish.margin = m_finish.margin;
        finish.zone = s.fuel < finish.red_below ? FuelModel::Zone::red : s.fuel <= finish.green_above ? FuelModel::Zone::yellow : FuelModel::Zone::green;
    }
    else if (finish.has_target)
    {
        m_frozen = true;
        m_frozen_margin = model.settings().safety_margin;
        m_finish = finish;
    }
    const float now = model.race_seconds();
    const bool rain_ahead = rain_minute > 0 && now >= 0 && now < rain_minute * 60.0f;
    const FuelModel::Outlook rain = rain_ahead ? model.outlook(-1, rain_minute) : FuelModel::Outlook{};
    // Rain after the end of the race changes nothing.
    const bool show_rain = rain.has_target && (!finish.has_target || rain.target_laps < finish.target_laps);
    v.target_is_rain = show_rain && aim_for_rain;
    v.now = v.target_is_rain ? rain : finish;
    v.finish_at = finish.has_target ? finish.needed : -1;
    v.finish_box_from = v.finish_box_to = -1;
    v.rain_at = show_rain ? rain.needed : -1;
    v.rain_minute = show_rain ? rain_minute : -1;
    v.short_from = v.short_to = -1;
    v.more_stops = 0;
    v.long_race = false;

    const FuelModel::Outlook &o = v.now;
    // v0.45: the ruler is driving time (see View::per_minute), so time and fuel meet at the flag.
    v.per_minute = o.quality != FuelModel::Quality::none && o.lap_time > 0.0f ? o.per_lap / o.lap_time * 60.0f : 0.0f;
    // v1.1.21: the flag sits exactly at the fuel to the finish (the driver: stop there and the car runs out over the line); the margin is
    // the small section after it, up to where the green starts.
    // v0.45: its minute is the driving time to the real finish: the clock's time left and the rest of the lap(s) after 0:00, from
    // where the car is now (the model's laps to go x the lap time). The white box comes after the margin: cooldown_laps more,
    // so it ends at "Back to pits", which is also what the stop asks for (FuelModel::kAskToBackToPits). Only when this tank reaches the
    // end of the last lap (short fuel has its own box).
    v.rain_minutes = show_rain && now >= 0.0f ? std::max(0.0f, rain_minute - now / 60.0f) : -1.0f;
    v.flag_at = v.finish_minutes = v.clock_minutes = -1;
    v.last_lap[0] = '\0';
    if (finish.has_target && v.per_minute > 0.0f)
    {
        v.flag_at = finish.needed;
        v.finish_minutes = v.flag_at / v.per_minute;
        // The race clock's 0:00 on the same ruler: you drive on after it until you cross the line (and the extra laps).
        const float clock = s.duration > 0.0f && s.time_left >= 0.0f ? s.time_left / 60.0f : -1.0f;
        if (clock >= 0.0f && clock < v.finish_minutes - 0.01f)
        {
            v.clock_minutes = clock;
            const float laps = (v.finish_minutes - clock) * 60.0f / o.lap_time;
            const int n = std::max(1, static_cast<int>(std::ceil(laps - 0.05f)));
            if (n == 1)
                std::snprintf(v.last_lap, sizeof(v.last_lap), "last lap");
            else
                std::snprintf(v.last_lap, sizeof(v.last_lap), "last %d laps", n);
        }
    }
    if (v.flag_at >= 0.0f && finish.needed < s.capacity)
    {
        // Where the fuel stops: what the crew was told, else what a request now would ask for. Less than the margin: the box is gone.
        const float stop = m_crew_litres >= 0.0f ? std::min(v.capacity, v.arrived + m_crew_litres) : model.back_to_pits(finish);
        v.finish_box_to = std::max(v.flag_at, stop);
        v.finish_box_from = std::clamp(finish.green_above, v.flag_at, v.finish_box_to);
        // "Checkered flag": no white box, so a little more than the margin is still the margin.
        if (model.settings().cooldown_laps <= 0.0f && finish.margin > 0.0f)
            v.finish_box_from = v.finish_box_to;
    }
    v.no_estimate = v.safety_car = false;
    if (o.quality == FuelModel::Quality::none)
    {
        // v0.36: an estimate from safety car laps only is too low (Brands Hatch: 1.55 L/lap against about 3): say why there is none.
        v.safety_car = s.session == kSessionRace && model.safety_car_estimate();
        std::snprintf(v.above, sizeof(v.above), v.safety_car ? "Safety car laps only: not trusted" : "Fuel");
        std::snprintf(v.below, sizeof(v.below), "%.0f L", v.fuel);
        if (s.session != kSessionRace)
        {
            std::snprintf(v.note, sizeof(v.note), "Fuel use not known yet: drive a lap first");
            return;
        }
        // A race and no estimate yet (a stop on lap 0): the ruler needs the fuel use, so the race clock is a text.
        v.no_estimate = true;
        std::snprintf(v.note, sizeof(v.note), "NO FUEL ESTIMATE");
        if (s.duration > 0.0f && s.time_left >= 0.0f)
        {
            const int left = static_cast<int>(std::ceil(s.time_left / 60.0f));   // rounded up: never less time than there is
            if (s.time_left >= 60.0f)
                std::snprintf(v.below, sizeof(v.below), "Race: %d min left", left);
            else
                std::snprintf(v.below, sizeof(v.below), "Race: under 1 min left");
        }
        else if (s.laps_in_event > s.laps)
            std::snprintf(v.below, sizeof(v.below), "Race: %u laps left", s.laps_in_event - s.laps);
        return;
    }

    const bool estimate = o.quality == FuelModel::Quality::estimated;
    const char *about = estimate ? "about " : "";
    // Rounded down: never promise a lap the fuel does not cover.
    std::snprintf(v.above, sizeof(v.above), "%s%.1f laps", about, std::floor(o.laps * 10.0f) / 10.0f);
    std::snprintf(v.below, sizeof(v.below), "Fuel for %s%d min", about, static_cast<int>(std::floor(o.laps * o.lap_time / 60.0f + 0.05f)));

    if (!o.has_target)
    {
        v.note[0] = '\0';
        return;
    }
    if (!v.target_is_rain && fill_short(model))
        return;
    const char *goal = v.target_is_rain ? "the rain" : "the finish";
    const float short_laps = std::ceil((o.target_laps - o.laps) * 10.0f) / 10.0f;
    // The big line: how far from the target, so the driver can see when to press the pit button.
    if (short_laps > 0)
        std::snprintf(v.below, sizeof(v.below), "%s%.1f laps short of %s", about, short_laps, goal);
    else
        std::snprintf(v.below, sizeof(v.below), "%s + %s%.1f laps", v.target_is_rain ? "Rain" : "Finish", about, std::floor((o.laps - o.target_laps) * 10.0f) / 10.0f);
    switch (o.zone)
    {
    case FuelModel::Zone::red:
        if (o.needed > v.capacity)
            std::snprintf(v.note, sizeof(v.note), "A full tank does not reach %s", goal);
        else
            v.note[0] = '\0';
        break;
    case FuelModel::Zone::yellow:
        if (estimate)
            std::snprintf(v.note, sizeof(v.note), short_laps > 0 ? "Probably not enough for %s" : "Probably enough for %s", goal);
        else if (short_laps > 0)
            std::snprintf(v.note, sizeof(v.note), "Reaches %s if you save fuel", goal);
        else
            std::snprintf(v.note, sizeof(v.note), "Just reaches %s", goal);
        break;
    case FuelModel::Zone::green:
    {
        const float extra = model.settings().cooldown_laps;
        if (estimate && !model.settings().safety_margin)     // no margin over a guess: never a promise
            std::snprintf(v.note, sizeof(v.note), "Probably enough for %s", goal);
        else if (v.target_is_rain || extra <= 0.0f || v.fuel < o.needed + extra * o.per_lap - 0.05f)
            std::snprintf(v.note, sizeof(v.note), "Enough for %s", goal);
        else if (extra == 1.0f)
            std::snprintf(v.note, sizeof(v.note), "Enough for %s and a cooldown lap", goal);
        else
            std::snprintf(v.note, sizeof(v.note), "Enough for %s and %.1f laps more", goal, extra);
        break;
    }
    case FuelModel::Zone::unknown: v.note[0] = '\0'; break;
    }
    // The last stop, and only a few laps of fuel needed in it.
    const float need = model.pit_target();
    if (!v.target_is_rain && need > 0.0f && need <= v.capacity && o.per_lap > 0.0f && need > v.arrived && (need - v.arrived) / o.per_lap <= kSplashLaps)
        std::snprintf(v.note, sizeof(v.note), o.zone == FuelModel::Zone::green ? "Splash and dash: enough for the finish" : "Splash and dash");
}

bool FuelBar::fill_short(const FuelModel &model)
{
    View &v = m_view;
    FuelModel::Outlook &o = v.now;
    // To the finish and the cooldown lap. The margin goes on what this stop needs, not on the whole race (v1.1.21: nor on the cooldown lap).
    const float cooldown = model.settings().cooldown_laps * o.per_lap;
    const float need = o.needed + cooldown;
    const float margin = o.needed > 0.0f ? std::max(0.0f, o.green_above / o.needed - 1.0f) : 0.0f;
    if (!(need > v.capacity) || v.capacity <= 0.0f || o.per_lap <= 0.0f)
        return false;
    const char *about = o.quality == FuelModel::Quality::estimated ? "about " : "";
    if (need > kReachTanks * v.capacity + 0.01f)
    {
        // Far away: the only thing that matters now is a full tank.
        v.long_race = true;
        o.red_below = v.capacity * 0.9f;
        o.green_above = v.capacity - 1.0f;
        o.zone = v.fuel < o.red_below ? FuelModel::Zone::red : v.fuel < o.green_above ? FuelModel::Zone::yellow : FuelModel::Zone::green;
        if (v.fuel >= o.green_above)
            std::snprintf(v.below, sizeof(v.below), "Full tank");
        else
            std::snprintf(v.below, sizeof(v.below), "%.1f laps to a full tank", std::ceil((v.capacity - v.fuel) / o.per_lap * 10.0f) / 10.0f);
        std::snprintf(v.note, sizeof(v.note), "Finish is far away: fill up");
        return true;
    }
    // Short fuel: k more stops with a full tank each, so this one needs only what is left over.
    const int k = static_cast<int>(std::ceil(need / v.capacity - 1e-4f)) - 1;
    const float left = need - static_cast<float>(k) * v.capacity;
    const float least = std::min(v.capacity, left + std::max(0.0f, left - cooldown) * margin);
    v.more_stops = k;
    v.short_from = least;
    v.short_to = least + o.per_lap;
    o.green_above = least;
    o.red_below = least - std::max(least * model.settings().yellow_below, 0.5f * o.per_lap);
    o.zone = v.fuel < o.red_below ? FuelModel::Zone::red : v.fuel < o.green_above ? FuelModel::Zone::yellow : FuelModel::Zone::green;
    if (v.fuel >= least)
        std::snprintf(v.below, sizeof(v.below), "Next stop + %s%.1f laps", about, std::floor((v.fuel - least) / o.per_lap * 10.0f) / 10.0f);
    else
        std::snprintf(v.below, sizeof(v.below), "%s%.1f laps short of the minimum", about, std::ceil((least - v.fuel) / o.per_lap * 10.0f) / 10.0f);
    if (k == 1)
        std::snprintf(v.note, sizeof(v.note), "Short fuel: 1 more stop, full tank to the finish");
    else
        std::snprintf(v.note, sizeof(v.note), "Short fuel: %d more stops, full tanks to the finish", k);
    return true;
}
