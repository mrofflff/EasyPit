#include "rear_tyres.h"

#include <cmath>

using pitmod::RearShare;
using pitmod::RearTyres;

bool RearTyres::valid(const RearShare &s)
{
    const auto ok = [](float f) { return std::isfinite(f) && f > 0.2f && f <= 1.0f; };
    return s.compound > 0 && s.compound < 1024 && ok(s.front) && ok(s.rear);
}

const RearShare *RearTyres::find(const std::vector<RearShare> &list, int compound, float front)
{
    for (const RearShare &s : list)
        if (s.compound == compound && std::fabs(s.front - front) <= kSame)
            return &s;
    return nullptr;
}

RearTyres::RearTyres()
{
    // The crew's own numbers (1 Hard, 2 Medium, 4 Soft, 16 Wet).
    m_list = {
        {"BMW M8 GTE", {1, 0.745f, 0.795f}}, {"BMW M8 GTE", {2, 0.745f, 0.795f}}, {"BMW M8 GTE", {4, 0.745f, 0.795f}},
        {"Ferrari 296 GT3 CF", {4, 0.745f, 0.795f}},
        {"Porsche 911 GT1-98", {4, 0.691f, 0.673f}}, {"Porsche 911 GT1-98", {16, 0.790f, 0.800f}},
        {"Chip Ganassi Racing", {4, 0.691f, 0.673f}}, {"Chip Ganassi Racing", {16, 0.691f, 0.673f}},
        {"Porsche 963", {1, 0.610f, 0.630f}}, {"Porsche 963", {4, 0.732f, 0.766f}},
        {"Porsche 963 - Low Downforce", {4, 0.732f, 0.766f}},
    };
}

std::vector<RearShare> RearTyres::of(const std::string &car) const
{
    std::vector<RearShare> out;
    for (const Entry &e : m_list)
        if (e.car == car)
            out.push_back(e.share);
    return out;
}

bool RearTyres::learn(const std::string &car, const RearShare &s)
{
    if (car.empty() || car.find_first_of("\r\n") != std::string::npos || !valid(s))
        return false;
    for (Entry &e : m_list)
        if (e.car == car && e.share.compound == s.compound && std::fabs(e.share.front - s.front) <= kSame)
        {
            if (std::fabs(e.share.rear - s.rear) <= kSame)
                return false;
            e.share = s;                            // the crew does it differently now: the newest counts
            return true;
        }
    m_list.push_back({car, s});
    return true;
}
