#include "damage_log.h"

#include <cmath>
#include <cstdio>

namespace
{
    long long milli(float f) { return std::isfinite(f) ? std::llround(static_cast<double>(f) * 1000.0) : -1; }
    std::string num(float f)
    {
        char s[24];
        std::snprintf(s, sizeof(s), "%.3f", f);
        return s;
    }
    constexpr const char *kWheel[4] = {"FL", "FR", "RL", "RR"};
}

bool pitmod::damage::same(const Values &a, const Values &b)
{
    if (a.crash != b.crash || milli(a.aero) != milli(b.aero) || milli(a.engine) != milli(b.engine))
        return false;
    for (int i = 0; i < 4; ++i)
        if (milli(a.suspension[i]) != milli(b.suspension[i]) || milli(a.brake[i]) != milli(b.brake[i]))
            return false;
    return true;
}

std::string pitmod::damage::text(const Values &v)
{
    char s[256];
    std::snprintf(s, sizeof(s), "crash %u, aero %.3f, engine %.3f, suspension %.3f %.3f %.3f %.3f, brake %.3f %.3f %.3f %.3f", v.crash, v.aero, v.engine,
        v.suspension[0], v.suspension[1], v.suspension[2], v.suspension[3], v.brake[0], v.brake[1], v.brake[2], v.brake[3]);
    return s;
}

std::string pitmod::damage::changes(const Values &from, const Values &to)
{
    std::string out;
    const auto add = [&](const std::string &what, float a, float b) {
        if (milli(a) != milli(b))
            out += (out.empty() ? "" : ", ") + what + " " + num(a) + " -> " + num(b);
    };
    if (from.crash != to.crash)
        out += "crash " + std::to_string(from.crash) + " -> " + std::to_string(to.crash);
    add("aero", from.aero, to.aero);
    add("engine", from.engine, to.engine);
    for (int i = 0; i < 4; ++i)
        add(std::string("suspension ") + kWheel[i], from.suspension[i], to.suspension[i]);
    for (int i = 0; i < 4; ++i)
        add(std::string("brake ") + kWheel[i], from.brake[i], to.brake[i]);
    return out;
}

bool pitmod::damage::repair_request(int request)
{
    if ((request >= 4 && request <= 18) || request == 21 || request == 34 || request == 35 || request == 37)
        return true;
    switch (request)    // named in crew_stop.h: fuel, compound, tyres, questions, pressure, stop begins / done, jack, tyre on, fuel step
    {
    case 0: case 2: case 3: case 24: case 25: case 28: case 29: case 30: case 31: case 32: case 33: case 36: return false;
    default: return request >= 0;
    }
}

std::string pitmod::damage::DamageLog::when(uint64_t now_ms) const
{
    char s[48];
    if (!m_stopped || now_ms < m_box_at)
        return "not in the box";
    const double t = static_cast<double>(now_ms - m_box_at) / 1000.0;
    std::snprintf(s, sizeof(s), m_mode == kInPit ? "%6.2f s" : "%6.2f s (out of the box)", t);
    return s;
}

void pitmod::damage::DamageLog::line(std::vector<std::string> *out, std::string s)
{
    if (m_lines >= kMaxLines)
        return;
    if (++m_lines == kMaxLines)
        s = "Damage: too many lines in this pit stop, the rest is not written";
    out->push_back(std::move(s));
}

std::vector<std::string> pitmod::damage::DamageLog::update(uint64_t now_ms, unsigned pit_mode, unsigned pit_schedule, const Values &v)
{
    std::vector<std::string> out;
    const bool watch = pit_schedule != kScheduleNone || pit_mode == kDrivingIn || pit_mode == kInPit || pit_mode == kDrivingOut;
    if (!m_known)
    {
        m_known = true;
        m_mode = pit_mode;
        m_schedule = pit_schedule;
        m_last = v;
        if (watch)
        {
            m_watching = true;
            m_lines = 0;
            m_stopped = false;
            line(&out, "Damage: not in the box  already in a pit stop when the log began: " + text(v));
        }
        return out;
    }
    const bool requested = m_schedule == kScheduleNone && pit_schedule != kScheduleNone;
    const bool entered = m_mode != kDrivingIn && pit_mode == kDrivingIn;
    const bool stopped = m_mode != kInPit && pit_mode == kInPit;
    const bool left = m_mode == kInPit && pit_mode != kInPit;
    if (watch && !m_watching)
    {
        m_watching = true;
        m_lines = 0;
        m_stopped = false;
    }
    if (m_watching && !same(m_last, v))
        line(&out, "Damage: " + when(now_ms) + "  CHANGE " + changes(m_last, v) + " | " + text(v));
    m_last = v;
    if (requested && m_watching)
        line(&out, "Damage: " + when(now_ms) + "  at the pit request: " + text(v));
    if (entered && m_watching)
        line(&out, "Damage: " + when(now_ms) + "  at the pit-lane entry: " + text(v));
    if (stopped)
    {
        m_mode = pit_mode;
        m_stopped = true;
        m_box_at = now_ms;
        line(&out, "Damage:   0.00 s  the car stopped in the box: " + text(v));
    }
    if (left)
    {
        char s[64];
        std::snprintf(s, sizeof(s), "Damage: %6.2f s  the car left the box: ", static_cast<double>(now_ms - m_box_at) / 1000.0);
        line(&out, s + text(v));
    }
    m_mode = pit_mode;
    m_schedule = pit_schedule;
    if (!watch && m_watching)
    {
        line(&out, "Damage: " + when(now_ms) + "  pit stop over: " + text(v));
        m_watching = false;
        m_stopped = false;
    }
    return out;
}

void pitmod::damage::DamageLog::reset()
{
    m_watching = m_known = m_stopped = false;
    m_mode = kPitNone;
    m_schedule = kScheduleNone;
    m_box_at = 0;
    m_last = {};
    m_lines = 0;
}
