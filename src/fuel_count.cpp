#include "fuel_count.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using pitmod::FuelCount;

void FuelCount::reset() { *this = FuelCount{}; }

void FuelCount::target(float litres)
{
    if (std::isfinite(litres) && litres > 0 && litres < 1000)
        m_target = litres;
}

void FuelCount::step(uintptr_t at, uintptr_t from, const uint8_t *window, size_t size, float litres)
{
    if (!std::isfinite(litres) || litres <= 0 || litres > 50)
        return;                                         // not a fuel step the crew counts (0 after its count, odd values)
    const float before = m_sum, after = m_sum + litres, previous = m_last_step > 0 ? m_last_step : litres;
    m_sum = after;
    m_last_step = litres;
    ++m_steps;
    if (window == nullptr || from > at || at - from > kBelow || size > kSize)
        return;
    // The places are kept by their distance from the step's value; if that value is somewhere else now, they start over.
    const uintptr_t start = at - kBelow;
    if (at != m_at)
    {
        if (m_at != 0)
            ++m_moved;
        for (Place &p : m_places)
            p = Place{};
        m_kind = Kind::none;
        m_address = 0;
        m_at = at;
    }
    m_from = from;
    // Within a third of a step, plus what a long sum of floats can be off.
    const float tol = 0.3f * litres + 1e-5f * after;
    const auto near = [tol](float v, float a, float b) { return std::fabs(v - a) <= tol || std::fabs(v - b) <= tol; };
    const size_t first = static_cast<size_t>(from - start);
    bool kept = false;
    for (size_t i = 2; i < kPlaces; ++i)                // a float at byte 4i, its value's type at 4i - 7
    {
        const size_t off = i * 4;
        Place &p = m_places[i];
        if (off < first + 8 || off + 4 > first + size || off == kBelow + 8)
        {
            p = Place{};
            continue;
        }
        const uint8_t *q = window + (off - first);
        float v;
        std::memcpy(&v, q, 4);
        if (q[-7] != 3 || !std::isfinite(v))
        {
            p = Place{};
            continue;
        }
        p.added = near(v, before, after) ? p.added + 1 : 0;
        p.left = m_target > 0 && near(v, m_target - before, m_target - after) ? p.left + 1 : 0;
        if (p.seen && v != p.last && p.added == 0 && p.left == 0)
        {
            // In step with this step, or with the one before (counted before or after the call): both are followed.
            const float r = (v - p.last) / litres, r0 = (v - p.last) / previous;
            const auto same = [](float x, float y) { return std::fabs(x - y) <= 0.05f * std::fabs(y); };
            p.other = p.other > 0 && same(r, p.ratio) ? p.other + 1 : 1;
            p.other0 = p.other0 > 0 && same(r0, p.ratio0) ? p.other0 + 1 : 1;
            p.ratio = r;
            p.ratio0 = r0;
        }
        else
            p.other = p.other0 = 0;
        p.last = v;
        p.seen = true;
        const uintptr_t address = start + off;
        if (m_kind != Kind::none && address == m_address)
            kept = (m_kind == Kind::added ? p.added : p.left) > 0;
    }
    if (m_kind != Kind::none && !kept)
    {
        m_kind = Kind::none;                            // it stopped following the fuel: look again
        m_address = 0;
    }
    if (m_kind != Kind::none)
        return;
    for (size_t i = 2; i < kPlaces; ++i)                // litres so far first, then litres left
        if (m_places[i].added >= kConfirm)
        {
            m_kind = Kind::added;
            m_address = start + i * 4;
            return;
        }
    for (size_t i = 2; i < kPlaces; ++i)
        if (m_places[i].left >= kConfirm)
        {
            m_kind = Kind::left;
            m_address = start + i * 4;
            return;
        }
}

float FuelCount::expected() const
{
    return m_kind == Kind::added ? m_sum : m_kind == Kind::left ? m_target - m_sum : 0.0f;
}

float FuelCount::end_value() const
{
    if (m_kind == Kind::left)
        return 0.0f;
    if (m_kind == Kind::added && m_target > 0)
        return m_target;
    return NAN;                                         // litres so far, but not what it counts to: can't be ended
}

std::string FuelCount::describe() const
{
    char s[256];
    if (found())
    {
        const long long off = static_cast<long long>(m_address) - static_cast<long long>(m_at);
        std::snprintf(s, sizeof(s), "%s at %s0x%llX from the fuel step's value, %.2f of %.2f L, after %d steps", m_kind == Kind::added ? "litres so far" : "litres left",
            off < 0 ? "-" : "+", static_cast<unsigned long long>(off < 0 ? -off : off), m_sum, m_target, m_steps);
        return s;
    }
    std::string out = "not found after " + std::to_string(m_steps) + " steps (" + std::to_string(m_sum).substr(0, 5) + " of " +
        std::to_string(m_target).substr(0, 5) + " L" + (m_moved > 0 ? ", the values moved " + std::to_string(m_moved) + " times" : "") + ")";
    int listed = 0;
    for (size_t i = 2; i < kPlaces && listed < 6; ++i)
        if (std::max(m_places[i].other, m_places[i].other0) >= kConfirm)
        {
            const long long off = static_cast<long long>(i * 4) - static_cast<long long>(kBelow);
            std::snprintf(s, sizeof(s), "%s%s0x%llX %.4f per litre, now %.3f", listed == 0 ? "; follow the fuel otherwise: " : ", ", off < 0 ? "-" : "+",
                static_cast<unsigned long long>(off < 0 ? -off : off), m_places[i].other >= kConfirm ? m_places[i].ratio : m_places[i].ratio0, m_places[i].last);
            out += s;
            ++listed;
        }
    return out;
}
