#include "repair_control.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "crew_stop.h"

namespace
{
    constexpr const char *kWheel[4] = {"FL", "FR", "RL", "RR"};

    pitmod::repair::Decision decide(const pitmod::repair::Settings &s, const pitmod::repair::Part &p, const char *what, const char *question, float damage, bool known)
    {
        using pitmod::repair::Mode;
        pitmod::repair::Decision d;
        if (!s.changes_answers())
            return d;
        char number[24] = "not known", t[160];
        if (known)
            std::snprintf(number, sizeof(number), "%.3f", damage);
        if (!s.on)
        {
            d.skip = true;
            std::snprintf(t, sizeof(t), "Repair control: %s %s, repairs OFF -> skipped (%s no)", what, number, question);
        }
        else if (p.mode == Mode::never)
        {
            d.skip = true;
            std::snprintf(t, sizeof(t), "Repair control: %s %s, never repair -> skipped (%s no)", what, number, question);
        }
        else if (p.mode == Mode::automatic && known && std::isfinite(p.limit))
        {
            d.skip = damage < p.limit;
            std::snprintf(t, sizeof(t), d.skip ? "Repair control: %s %s < limit %.2f -> skipped (%s no)" : "Repair control: %s %s >= limit %.2f -> repaired (%s yes)",
                what, number, p.limit, question);
        }
        else
            std::snprintf(t, sizeof(t), "Repair control: %s %s, %s -> repaired (%s yes)", what, number,
                p.mode == Mode::always ? "always repair" : "limit can't be used", question);
        d.text = t;
        return d;
    }

    void add(std::string *out, const char *what, float before, float now, bool skipped)
    {
        const bool kept = now >= before - 0.005f;
        char t[128];
        std::snprintf(t, sizeof(t), "%s%s %.3f -> %.3f (%s)", out->empty() ? "" : ", ", what, before, now,
            skipped ? kept ? "skipped, still damaged" : "skipped, BUT IT WAS REPAIRED" : kept ? "NOT repaired" : "repaired");
        *out += t;
    }
}

pitmod::repair::Mode pitmod::repair::mode_from(int ini)
{
    return ini == 0 ? Mode::automatic : ini == 2 ? Mode::never : Mode::always;
}

const char *pitmod::repair::not_here(bool full_mode, bool single_player, int game_mode)
{
    return !full_mode              ? "only on a game version EasyPit knows"
         : !single_player          ? "only in single player, on the track"
         : game_mode == kOnline    ? "not online"
         : game_mode != kOffline   ? "the game does not say that this is offline"
                                   : "";
}

pitmod::repair::Decision pitmod::repair::aero(const Settings &s, float damage, bool known)
{
    return decide(s, s.aero, "aero", "#4", damage, known);
}

pitmod::repair::Decision pitmod::repair::suspension(const Settings &s, int wheel, float damage, bool known)
{
    if (wheel < 0 || wheel > 3)
        return {};
    char what[24], question[8];
    std::snprintf(what, sizeof(what), "suspension %s", kWheel[wheel]);
    std::snprintf(question, sizeof(question), "#14(%d)", wheel);
    return decide(s, s.suspension[wheel], what, question, damage, known);
}

std::string pitmod::repair::result(const Stop &s, float aero_now, const float (&suspension_now)[4])
{
    std::string out;
    if (s.aero_asked)
        add(&out, "aero", s.aero, aero_now, s.aero_skipped);
    for (int i = 0; i < 4; ++i)
        if (s.wheels_asked & 1u << i)
        {
            char what[24];
            std::snprintf(what, sizeof(what), "suspension %s", kWheel[i]);
            add(&out, what, s.suspension[i], suspension_now[i], (s.wheels_skipped & 1u << i) != 0);
        }
    return "Repair control: after the stop: " + out + (s.parts_off ? "; a body part had come off" : "");
}

bool pitmod::repair::damaged(float aero_now, const float (&suspension_now)[4])
{
    bool any = aero_now > 0;
    for (float s : suspension_now)
        any |= s > 0;
    return any;
}

pitmod::repair::BoxView pitmod::repair::box_view(const Settings &s, float aero_now, const float (&suspension_now)[4])
{
    BoxView v;
    v.on = s.on;
    v.damaged = damaged(aero_now, suspension_now);
    v.alert = v.damaged && !s.on;
    return v;
}

bool pitmod::repair::box_open(const TyreMenu::Inputs &in, bool menu_open, bool driving_in)
{
    return in.playing && in.guard_active && (menu_open || driving_in);
}

bool pitmod::repair::box_shown(bool always, const TyreMenu::Inputs &in, bool in_garage, bool menu_open, bool driving_in, bool damaged)
{
    if (always)
        return in.playing && in.guard_active && !in_garage;
    return damaged && box_open(in, menu_open, driving_in);
}

int pitmod::repair::show_step(float seconds)
{
    if (!(seconds > 0.0f && seconds <= 20.0f))
        return kShowAlways;
    const int step = static_cast<int>(seconds * 2.0f + 0.5f);
    return step < 1 ? 1 : step;
}

std::string pitmod::repair::show_text(int step)
{
    if (step >= kShowAlways)
        return "Always show";
    return std::to_string(step / 2) + (step % 2 != 0 ? ".5 s" : " s");
}

void pitmod::repair::BoxFade::update(unsigned long long now_ms, bool open, bool held, bool damaged)
{
    if (open && (!m_open || (damaged && !m_damaged)))
        wake(now_ms);
    m_open = open;
    m_damaged = damaged;
    m_held = open && held;
    if (m_held)
        m_held_at = now_ms;
}

float pitmod::repair::BoxFade::level(unsigned long long now_ms, unsigned long long show) const
{
    if (show == 0 || m_held)
        return 1.0f;
    const unsigned long long end = m_woke + show > m_held_at ? m_woke + show : m_held_at;
    if (now_ms <= end)
        return 1.0f;
    return now_ms - end >= kFadeMs ? 0.0f : 1.0f - static_cast<float>(now_ms - end) / static_cast<float>(kFadeMs);
}
