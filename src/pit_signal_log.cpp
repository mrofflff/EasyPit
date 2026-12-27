// The log part of pit_signals.h (test PL1). Dev build only.
#include "pit_signals.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

using namespace pitmod::pit_signals;

namespace
{
    const char *const kNames[signal_count] = {
        "A valid", "A main track", "A pit lane", "A pit spot", "A special path", "A path 999", "A node+158", "A node+58", "A node+4C", "A path",
        "B valid", "B main track", "B pit lane", "B pit spot", "B special path", "B path 999", "B node+158", "B node+58", "B node+4C", "B path",
        "game state", "in-pits flag", "too fast", "limiter"};

    std::string format(const char *f, ...)
    {
        char s[400];
        va_list args;
        va_start(args, f);
        std::vsnprintf(s, sizeof(s), f, args);
        va_end(args);
        return s;
    }

    const char *mode_name(unsigned m)
    {
        static const char *const names[] = {"NONE", "DRIVING_INTO_PITS", "IN_PIT", "DRIVING_OUT_OF_PITS", "IN_GARAGE", "DRIVING_OUT_OF_GARAGE"};
        return m < 6 ? names[m] : "?";
    }
}

const char *pitmod::pit_signals::signal_name(int s) { return s >= 0 && s < signal_count ? kNames[s] : "?"; }

std::string pitmod::pit_signals::text(const Road &r)
{
    if (!r.ok)
        return format("Pit signals: no pit road in the track map (nodes %d, line node %d, other node %d)", r.nodes, r.line, r.other);
    return format("Pit signals: pit road in the track map: %.0f m from its start (x %.0f, z %.0f) to the pit line node %d (x %.0f, z %.0f); %d nodes back, path id %d, other node %d, %d nodes in all",
        r.length, r.start_at[0], r.start_at[2], r.line, r.line_at[0], r.line_at[2], r.steps, r.branch, r.other, r.nodes);
}

std::string pitmod::pit_signals::csv(const Map &m)
{
    std::string s = format("# line %d branch %d\nindex,id,previous,x,y,z\n", m.line, m.branch);
    for (size_t i = 0; i < m.nodes.size(); ++i)
    {
        const Node &n = m.nodes[i];
        s += format("%d,%d,%d,%.2f,%.2f,%.2f\n", static_cast<int>(i), n.id, n.previous, n.at[0], n.at[1], n.at[2]);
    }
    return s;
}

void SignalLog::reset() { *this = SignalLog{}; }

bool SignalLog::due(uint64_t ms, unsigned pit_mode) const { return !m_known || pit_mode != m_mode || ms - m_ms >= kEveryMs; }

void SignalLog::line(std::vector<std::string> *out, std::string s)
{
    if (m_lines >= kMaxLines)
        return;
    if (++m_lines == kMaxLines)
        s = "Pit signals: too many lines, no more in this session";
    out->push_back(std::move(s));
}

std::string SignalLog::where(const Moment &m) const
{
    return format("at %.0f m, %.0f km/h, %s%s, x %.0f z %.0f", m.lap_distance, m.speed * 3.6f, mode_name(m.pit_mode), m.pit_schedule != 0 ? ", stop asked for" : "", m.x, m.z);
}

void SignalLog::summary(const Moment &m, const Values &v, std::vector<std::string> *out) const
{
    std::vector<int> order;
    for (int s = 0; s < signal_count; ++s)
        if (m_track[s].changed && m.ms - m_track[s].changed_ms <= kLookBackMs)
            order.push_back(s);
    std::stable_sort(order.begin(), order.end(), [this](int a, int b) { return m_track[a].changed_ms < m_track[b].changed_ms; });
    std::string s = "Pit signals: PIT ENTRY " + where(m) + ". Last changes before it, earliest first: ";
    for (size_t i = 0; i < order.size(); ++i)
    {
        const Track &t = m_track[order[i]];
        s += format("%s%s %d -> %d %.1f s / %.0f m before", i != 0 ? "; " : "", kNames[order[i]], t.from, v.v[order[i]],
            static_cast<double>(m.ms - t.changed_ms) / 1000.0, m_driven - t.changed_at);
    }
    out->push_back(s + (order.empty() ? "none" : ""));
}

std::vector<std::string> SignalLog::update(const Moment &m, const Values &v)
{
    std::vector<std::string> out;
    if (!v.ok || !due(m.ms, m.pit_mode))
        return out;
    if (!m_known)
    {
        std::string s = "Pit signals: start " + where(m) + ":";
        for (int i = 0; i < signal_count; ++i)
            s += format("%s %s %d", i != 0 ? "," : "", kNames[i], v.v[i]);
        line(&out, s);
    }
    else
    {
        m_driven += static_cast<double>(m.speed) * static_cast<double>(m.ms - m_ms) / 1000.0;
        std::string changed;
        for (int i = 0; i < signal_count; ++i)
        {
            if (v.v[i] == m_last.v[i])
                continue;
            Track &t = m_track[i];
            t.changed = true;
            t.changed_ms = m.ms;
            t.changed_at = m_driven;
            t.from = m_last.v[i];
            if (++t.changes <= kMaxPerSignal)
                changed += format("%s%s %d -> %d%s", changed.empty() ? "" : ", ", kNames[i], t.from, v.v[i], t.changes == kMaxPerSignal ? " (changes too often, not written any more)" : "");
        }
        if (!changed.empty())
            line(&out, "Pit signals: " + where(m) + format(", segment %d: ", v.segment) + changed);
        if (m.pit_mode != m_mode)
            line(&out, format("Pit signals: pit mode %s -> ", mode_name(m_mode)) + where(m));
    }
    const bool entry = m_known && m.pit_mode == 1 && m_mode != 1;
    if (entry)
    {
        std::vector<std::string> s;
        summary(m, v, &s);
        line(&out, s[0]);
    }
    // On the pit lane's path without any pit mode: a false alarm if our box opened on it.
    for (int c = 0; c < 2; ++c)
    {
        Stay &stay = m_stay[c];
        const int s = c == 0 ? a_pit_lane : b_pit_lane;
        const bool on = v.v[s] != 0;
        if (on && !stay.on)
            stay = {true, false, m.ms, m_driven, m.lap_distance};
        if (stay.on && (m.pit_mode != 0 || (m_known && m_mode != 0)))
            stay.pit_mode_seen = true;
        if (!on && stay.on)
        {
            stay.on = false;
            if (!stay.pit_mode_seen)
                line(&out, format("Pit signals: %s was 1 for %.1f s / %.0f m WITHOUT a pit entry, from %.0f m to ", kNames[s], static_cast<double>(m.ms - stay.since_ms) / 1000.0,
                    m_driven - stay.since_at, stay.lap_distance) + where(m).substr(3));
        }
    }
    m_known = true;
    m_ms = m.ms;
    m_mode = m.pit_mode;
    m_last = v;
    return out;
}
