#include "other_crews.h"

#include <algorithm>
#include <cstdio>

using pitmod::OtherCrews;

void OtherCrews::add(int crew, uint64_t ms, int request, int wheel, float value, float answer)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_count >= kMaxStops || (m_work.size() >= 128 && m_work.find(crew) == m_work.end()))
        return;
    Work &w = m_work[crew];
    switch (request)
    {
    case 24:
        if (w.begun)
            finish(crew, w, 0);                 // the stop before never ended
        w = {};
        break;
    case 3: w.tyres = static_cast<int>(answer); break;
    case 0: w.litres = std::max(w.litres, answer); break;
    case 28:
        w.begun = true;
        w.began = ms;
        break;
    default:
        if (!w.begun)
            return;                             // listening began in the middle of this stop
    }
    if (request == 30)
    {
        if (value > w.lift + 0.0001f)
        {
            if (w.up_from == 0)
                w.up_from = ms;
            w.up_to = ms;
            w.down_from = 0;
        }
        else if (value < w.lift - 0.0001f && w.down_from == 0)
            w.down_from = ms;
        w.lift = value;
    }
    else if (request == 31 && wheel >= 0 && wheel < 4)
        w.tyre[wheel] = ms;
    else if (request == 36 && value > 0)
    {
        if (w.fuel_from == 0)
            w.fuel_from = ms;
        w.fuel_to = ms;
        w.filled += value;
    }
    else if (request == 29)
    {
        finish(crew, w, ms);
        w = {};
    }
}

void OtherCrews::finish(int crew, const Work &w, uint64_t done)
{
    const auto s = [&](uint64_t t) {
        char c[24] = "-";
        if (t != 0)
            std::snprintf(c, sizeof(c), "%.2f", (static_cast<double>(t) - static_cast<double>(w.began)) / 1000.0);
        return std::string(c);
    };
    char litres[64];
    std::snprintf(litres, sizeof(litres), "asked %.1f L, %.1f L in", w.litres, w.filled);
    m_stops.push_back({crew, "tyres " + std::to_string(w.tyres) + ", " + litres + "; s after the begin: up " + s(w.up_from) + " to " + s(w.up_to) + ", fuel " + s(w.fuel_from) + " to " +
        s(w.fuel_to) + ", tyres on " + s(w.tyre[0]) + " " + s(w.tyre[1]) + " " + s(w.tyre[2]) + " " + s(w.tyre[3]) + ", down from " + s(w.down_from) + ", done " + s(done)});
    if (++m_count == kMaxStops)
        m_stops.push_back({crew, "(too many stops, the rest of this session is not written)"});
}

std::vector<OtherCrews::Stop> OtherCrews::take()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<Stop> out;
    out.swap(m_stops);
    return out;
}

void OtherCrews::reset()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_work.clear();
    m_stops.clear();
    m_count = 0;
}
