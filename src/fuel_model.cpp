#include "fuel_model.h"

#include <algorithm>
#include <cmath>

using pitmod::FuelModel;

namespace
{
    // ams2 enum values used here (SharedMemory.h; checked against it in monitor.cpp when the model is wired in).
    constexpr uint32_t kSessionRace = 5;
    constexpr uint32_t kRaceRacing = 2;
    constexpr uint32_t kPitNone = 0;
    constexpr uint32_t kFlagRed = 5, kFlagDoubleYellow = 7;   // 5 red, 6 yellow, 7 double yellow

    constexpr float kMaxSpeed = 140.0f;       // m/s; a bigger step in lap distance is a jump (garage, restart)
    constexpr float kMaxGapSeconds = 5.0f;    // a longer gap between samples breaks the lap
    constexpr float kRefuelStep = 0.05f;      // litres gained between two samples
    constexpr float kLineSlack = 0.02f;       // part of a lap: how exact "the same moment at the line" is

    constexpr float kPitLap = 1.1f;           // a lap this much slower than the best is not the normal pace

    bool caution(const FuelModel::Sample &s) { return (s.flag >= kFlagRed && s.flag <= kFlagDoubleYellow) || s.yellow_state > 0; }
    bool local_yellow(const FuelModel::Sample &s) { return s.flag > kFlagRed && s.flag <= kFlagDoubleYellow && s.yellow_state <= 0; }
    float fraction(float dist, float len) { return len > 1.0f ? std::clamp(dist / len, 0.0f, 1.0f) : 0.0f; }
}

void FuelModel::reset()
{
    const Settings keep = m_settings;
    *this = FuelModel{};
    m_settings = keep;
}

void FuelModel::update(const Sample &s)
{
    if (m_have && (s.session != m_prev.session || s.track_len != m_prev.track_len || s.laps < m_prev.laps || s.ms < m_prev.ms ||
                      (s.race_state < kRaceRacing && m_prev.race_state >= kRaceRacing)))
        reset();
    if (!m_have)
    {
        m_have = true;
        m_prev = s;
        return;
    }

    const Sample p = m_prev;
    m_prev = s;
    const float dt = static_cast<float>(s.ms - p.ms) / 1000.0f;

    // Race clock. With a clock in the game it is duration - time left; a lap race is timed by us.
    if (s.race_state == kRaceRacing && p.race_state < kRaceRacing)
    {
        m_saw_start = true;
        m_race_seconds = 0;
    }
    else if (s.playing && s.race_state == kRaceRacing)
        m_race_seconds += dt;
    if (s.duration > 0 && s.time_left >= 0)
    {
        m_race_seconds = std::max(0.0f, s.duration - s.time_left);
        m_saw_start = true;
    }
    if (s.duration > 0 && s.time_left < 0 && p.time_left >= 0 && s.race_state == kRaceRacing)
    {
        m_expired = true;
        m_leader_finish = p.leader_laps + 1 + static_cast<uint32_t>(std::max(0, s.add_laps));
    }

    const bool on_track = s.race_state == kRaceRacing && p.race_state == kRaceRacing && s.pit_mode == kPitNone && p.pit_mode == kPitNone;
    const bool new_lap = s.laps == p.laps + 1;
    float step = s.lap_dist - p.lap_dist;
    // At the line the distance and the lap count may change in different reads, so go by the distance alone.
    if (step < -0.5f * s.track_len)
        step += s.track_len;
    const float used = p.fuel - s.fuel;
    const bool normal = on_track && s.track_len > 1.0f && dt <= kMaxGapSeconds && step >= -5.0f && step <= kMaxSpeed * dt + 30.0f &&
        used > -kRefuelStep && s.laps <= p.laps + 1;
    const bool steady = normal && !caution(s);

    if (s.leader_last_lap > 1.0f && (m_leader_best < 0 || s.leader_last_lap < m_leader_best))
        m_leader_best = s.leader_last_lap;
    // A new lap time of the leader (also of a new leader). Silverstone 2026-12-15: 126.5 s and then 128.6 s made the finish a lap
    // nearer, and the laps to go under the fuel bar went from 15 to 13 in one lap.
    if (s.leader_last_lap > 1.0f && s.leader_last_lap != p.leader_last_lap)
    {
        m_leader_laps.push_back(s.leader_last_lap);
        if (m_leader_laps.size() > kLapWindow)
            m_leader_laps.pop_front();
    }

    if (!s.playing && !p.playing)
        return;   // paused: nothing moves, the lap stays as it is

    if (steady && step > 0.0f)
    {
        m_est_fuel += std::max(0.0f, used);
        m_est_dist += step;
        m_est_seconds += dt;
    }
    if (normal && step > 0.0f)
    {
        m_any_fuel += std::max(0.0f, used);
        m_any_dist += step;
        m_any_seconds += dt;
    }

    const bool short_yellow = normal && local_yellow(s) && m_lap_yellow_seconds + dt <= kMaxYellowSeconds;
    if (short_yellow)
        m_lap_yellow_seconds += dt;
    if (!steady && !short_yellow)
        m_lap_clean = false;
    else if (m_lap_clean)
        m_lap_seconds += dt;

    if (s.laps != p.laps)
    {
        if (m_lap_clean && new_lap)
        {
            const float lap_fuel = m_lap_fuel_start - s.fuel;
            if (lap_fuel > 0.0f)
            {
                m_laps.push_back({lap_fuel, m_lap_seconds});
                if (m_laps.size() > kLapWindow)
                    m_laps.pop_front();
            }
        }
        m_lap_clean = normal && (steady || local_yellow(s));   // false for a lap that starts in the pit lane
        m_lap_fuel_start = s.fuel;
        m_lap_seconds = m_lap_yellow_seconds = 0;
    }
}

bool FuelModel::steady_estimate() const
{
    return m_prev.track_len > 1.0f && m_est_dist >= kMinEstimateLaps * m_prev.track_len && m_est_fuel > 0.0f;
}

bool FuelModel::start_estimate() const
{
    return m_laps.empty() && !steady_estimate() && m_prev.track_len > 1.0f && m_any_dist >= kMinStartEstimateLaps * m_prev.track_len &&
        m_any_fuel >= kMinStartEstimateFuel;
}

// The green part is m_est_dist (it only grows while there is no flag). Under 0.25 laps of it, or the steady estimate would be used.
bool FuelModel::from_start() const { return start_estimate() && m_est_dist >= kMinGreenShare * m_any_dist; }

bool FuelModel::safety_car_estimate() const { return start_estimate() && m_est_dist < kMinGreenShare * m_any_dist; }

FuelModel::Quality FuelModel::quality() const
{
    if (!m_laps.empty())
        return Quality::measured;
    return steady_estimate() || from_start() ? Quality::estimated : Quality::none;
}

float FuelModel::per_lap() const
{
    switch (quality())
    {
    case Quality::measured:
    {
        float sum = 0;
        for (const Lap &l : m_laps)
            sum += l.fuel;
        return sum / static_cast<float>(m_laps.size());
    }
    case Quality::estimated: return est_fuel() / est_dist() * m_prev.track_len;
    case Quality::none: break;
    }
    return 0;
}

float FuelModel::lap_time() const
{
    switch (quality())
    {
    case Quality::measured:
    {
        float sum = 0;
        for (const Lap &l : m_laps)
            sum += l.seconds;
        return sum / static_cast<float>(m_laps.size());
    }
    case Quality::estimated: return est_seconds() / est_dist() * m_prev.track_len;
    case Quality::none: break;
    }
    return 0;
}

float FuelModel::race_seconds() const { return m_saw_start ? m_race_seconds : -1.0f; }

float FuelModel::leader_pace() const
{
    // The fastest of the last laps: a lap in traffic, with a pit stop or of a new leader is slower, never faster. On the safe side:
    // a faster leader means more laps, so more fuel.
    float best = -1.0f;
    for (const float t : m_leader_laps)
        if (best < 0 || t < best)
            best = t;
    return best;
}

float FuelModel::laps_to_go() const
{
    const Sample &s = m_prev;
    if (!m_have || s.session != kSessionRace)
        return -1;
    const float here = static_cast<float>(s.laps) + fraction(s.lap_dist, s.track_len);
    const float leader = std::max(here, static_cast<float>(s.leader_laps) + fraction(s.leader_dist, s.track_len));
    const float mine = lap_time();
    float theirs = leader_pace();
    if (theirs < 1.0f)
        theirs = s.leader_last_lap > 1.0f ? s.leader_last_lap : mine;
    if (m_leader_best > 1.0f && theirs > m_leader_best * kPitLap)
        theirs = m_leader_best;   // the leader's last lap had a pit stop in it
    const float add = static_cast<float>(std::max(0, s.add_laps));

    float leader_end = 0;   // the leader's lap count at the flag
    if (s.laps_in_event > 0)
        leader_end = static_cast<float>(s.laps_in_event);
    else if (s.duration > 0 && m_expired)
        leader_end = static_cast<float>(m_leader_finish);
    else if (s.duration > 0 && s.time_left >= 0 && theirs > 1.0f)
        leader_end = std::floor(leader + s.time_left / theirs) + 1.0f + add;
    else
        return -1;   // no limit, or we joined after the clock ran out

    // A car that is behind finishes at its own next line crossing after the leader finished.
    float end = leader_end;
    if (mine > 1.0f && theirs > 1.0f && leader - here > kLineSlack)
        end = std::min(leader_end, std::ceil(here + std::max(0.0f, leader_end - leader) * theirs / mine - kLineSlack));
    return std::max(0.0f, end - here);
}

FuelModel::Outlook FuelModel::outlook(float fuel, float target_race_minutes) const
{
    Outlook o;
    o.quality = quality();
    if (o.quality == Quality::none)
        return o;
    if (fuel < 0)
        fuel = m_prev.fuel;
    o.per_lap = per_lap();
    o.lap_time = lap_time();
    o.laps = fuel / o.per_lap;
    const float now = race_seconds();
    if (now >= 0)
        o.race_minutes = (now + o.laps * o.lap_time) / 60.0f;

    float to_go = laps_to_go();
    if (target_race_minutes >= 0)
    {
        to_go = -1;
        const float seconds = target_race_minutes * 60.0f - now;
        if (now >= 0 && seconds <= 0)
            to_go = 0;
        else if (now >= 0 && o.lap_time > 0)
        {
            // The car can only pit at the end of a lap, so the lap the target falls in has to be finished.
            const float here = fraction(m_prev.lap_dist, m_prev.track_len);
            to_go = std::max(0.0f, std::ceil(here + seconds / o.lap_time - kLineSlack) - here);
        }
    }
    if (to_go < 0)
        return o;
    o.has_target = true;
    o.target_laps = to_go;
    o.needed = to_go * o.per_lap;
    o.red_below = o.needed * (1.0f - m_settings.yellow_below);
    const float margin = !m_settings.safety_margin ? 0.0f : o.quality == Quality::measured ? m_settings.margin
        : est_dist() >= m_prev.track_len ? m_settings.estimate_margin_lap : m_settings.estimate_margin;
    o.margin = margin;
    o.green_above = o.needed * (1.0f + margin);
    o.zone = fuel < o.red_below ? Zone::red : fuel <= o.green_above ? Zone::yellow : Zone::green;
    return o;
}

float FuelModel::back_to_pits(const Outlook &o) const
{
    return o.has_target ? o.green_above + std::max(0.0f, m_settings.cooldown_laps) * o.per_lap : -1.0f;
}

float FuelModel::pit_target() const
{
    const Outlook o = outlook();
    if (!o.has_target)
        return -1.0f;
    if (kAskToBackToPits)
        return back_to_pits(o);
    return std::max(o.needed + m_settings.cooldown_laps * o.per_lap, o.green_above);
}

int FuelModel::pit_litres() const
{
    if (!m_have || m_prev.session != kSessionRace || m_prev.capacity < 1.0f)
        return -1;
    const int full = static_cast<int>(m_prev.capacity);
    const float wanted = pit_target();
    if (!(wanted >= 0.0f && wanted < 10000.0f))
        return full;
    return std::clamp(static_cast<int>(std::ceil(wanted - m_prev.fuel)), 0, full);
}

int FuelModel::pit_litres_rain(float race_minute) const
{
    const int finish = pit_litres();
    const float now = race_seconds();
    if (finish < 0 || !(race_minute > 0.0f) || now < 0 || now >= race_minute * 60.0f)
        return -1;
    const Outlook o = outlook(-1, race_minute);
    if (!o.has_target)
        return -1;
    const Outlook end = outlook();
    if (end.has_target && end.target_laps <= o.target_laps)
        return -1;   // it starts in the last lap or later: that is the finish
    return std::clamp(static_cast<int>(std::ceil(std::min(o.green_above, 10000.0f) - m_prev.fuel)), 0, finish);
}

const char *pitmod::fuel_zone_name(FuelModel::Zone z)
{
    switch (z)
    {
    case FuelModel::Zone::unknown: return "-";
    case FuelModel::Zone::red: return "red";
    case FuelModel::Zone::yellow: return "yellow";
    case FuelModel::Zone::green: return "green";
    }
    return "?";
}

const char *pitmod::fuel_quality_name(FuelModel::Quality q)
{
    switch (q)
    {
    case FuelModel::Quality::none: return "none";
    case FuelModel::Quality::estimated: return "estimated";
    case FuelModel::Quality::measured: return "measured";
    }
    return "?";
}
