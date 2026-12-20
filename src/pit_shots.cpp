#include "pit_shots.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

using pitmod::ShotPlan;

std::string ShotPlan::update(const Facts &f)
{
    const bool arrived = f.in_box && !m_was_in_box, left = !f.in_box && m_was_in_box;
    m_was_in_box = f.in_box;
    if (!f.on)
    {
        m_running = false;
        return "";
    }
    std::string name;
    const auto add = [&](const char *what) { name += (name.empty() ? "" : "+") + std::string(what); };
    if (arrived)
    {
        *this = ShotPlan{};
        m_running = m_was_in_box = true;
        m_start = m_now = m_last = f.now_ms;
        // What is left of the last stop does not count: the button is still "pressed" and "released" for a few frames.
        m_prev = f;
        m_prev.lift = 0;
        m_prev.crew_tyres = m_prev.mod_tyres = m_prev.fuel_calls = 0;
        m_count = 1;
        return "stopped";
    }
    if (!m_running)
        return "";
    m_now = f.now_ms;
    if (f.in_box)
    {
        if (f.pressed && !m_prev.pressed)
        {
            add("pressed");
            m_pressed_at = f.now_ms;
        }
        else if (m_pressed_at != 0 && f.now_ms >= m_pressed_at + 500)
        {
            add("after_press");
            m_pressed_at = 0;
        }
        if (f.crew_tyres > m_prev.crew_tyres)
            add("crew_tyres");
        if (f.mod_tyres > m_prev.mod_tyres)
            add("mod_tyres");
        if (!m_up && f.lift > 0)
        {
            m_up = true;
            add("jack_up");
        }
        m_top = std::max(m_top, f.lift);
        if (m_up && !m_lowering && f.lift < m_top - 0.002f)
        {
            m_lowering = true;
            add("jack_down");
        }
        if (!m_fuel_over && f.fuel_calls > 0 && f.now_ms >= f.fuel_ms + kFuelEndMs)
        {
            m_fuel_over = true;
            add("crew_fuel_end");
        }
        if (!m_go && ((f.done && !m_prev.done) || (f.released && !m_prev.released)))
        {
            m_go = true;
            add("go");
        }
    }
    if (left)
    {
        m_left_at = f.now_ms;
        add("left");
    }
    m_prev = f;
    if (m_left_at != 0 && !left)
    {
        const uint64_t after = f.now_ms - m_left_at;
        if (m_after == 0 && after >= 1000)
        {
            m_after = 1;
            add("left_1s");
        }
        else if (m_after == 1 && after >= 2000)
        {
            m_running = false;
            add("left_2s");
        }
    }
    if (name.empty() && f.in_box && m_timed < kTimedMax && f.now_ms >= m_last + (m_timed < kEverySecond ? 1000u : 3000u))
    {
        ++m_timed;
        add("wait");
    }
    if (name.empty() || m_count >= kMax)
        return "";
    ++m_count;
    m_last = f.now_ms;
    return name;
}

std::string pitmod::shot_folder(const std::string &time, const std::string &car, int stop)
{
    std::string s;
    for (const char c : car.substr(0, 40))
        if (std::isalnum(static_cast<unsigned char>(c)) && static_cast<unsigned char>(c) < 128)
            s += c;
        else if (!s.empty() && s.back() != '_')
            s += '_';
    while (!s.empty() && s.back() == '_')
        s.pop_back();
    return time + "_" + (s.empty() ? "car" : s) + "_stop" + std::to_string(stop);
}

std::string pitmod::shot_file(double seconds, const std::string &what)
{
    char t[32];
    std::snprintf(t, sizeof(t), "%06.2fs_", seconds);
    return t + what + ".jpg";
}

namespace
{
    // '0' in the pattern: a digit
    bool starts_like(const std::string &name, const char *pattern)
    {
        size_t i = 0;
        for (; pattern[i] != '\0'; ++i)
            if (i >= name.size() || (pattern[i] == '0' ? name[i] < '0' || name[i] > '9' : name[i] != pattern[i]))
                return false;
        return true;
    }
}

bool pitmod::is_shot_folder(const std::string &name)
{
    const size_t stop = name.rfind("_stop");
    return starts_like(name, "00000000_000000_") && stop != std::string::npos && stop >= 16 && stop + 5 < name.size() &&
        name.find_first_not_of("0123456789", stop + 5) == std::string::npos;
}

bool pitmod::is_shot_file(const std::string &name)
{
    return starts_like(name, "000.00s_") && name.size() > 12 && name.compare(name.size() - 4, 4, ".jpg") == 0;
}

std::vector<std::string> pitmod::shots_to_delete(std::vector<ShotFolder> folders, size_t keep, uint64_t max_bytes)
{
    std::erase_if(folders, [](const ShotFolder &f) { return !is_shot_folder(f.name); });
    std::sort(folders.begin(), folders.end(), [](const ShotFolder &a, const ShotFolder &b) { return a.name > b.name; });    // newest first
    std::vector<std::string> out;
    uint64_t sum = 0;
    for (size_t i = 0; i < folders.size(); ++i)
    {
        sum += folders[i].bytes;
        if (i > 0 && (i >= keep || sum > max_bytes))
            out.push_back(folders[i].name);
    }
    return out;
}
