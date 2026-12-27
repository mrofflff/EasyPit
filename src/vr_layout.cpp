#include "vr_layout.h"

#include <algorithm>
#include <cmath>

namespace
{
    float clean(float v, float low, float high, float otherwise) { return std::isfinite(v) ? std::clamp(v, low, high) : otherwise; }
}

pitmod::vr_layout::Extent pitmod::vr_layout::extent(int box)
{
    switch (box)
    {
    case menu: return {0.341f, 0.182f};
    case damage: return {0.107f, 0.090f};
    default: return {0.533f, 0.200f};
    }
}

pitmod::vr_layout::Place pitmod::vr_layout::standard(int box)
{
    switch (box)
    {
    case menu: return {-0.45f, -0.05f, 0.85f, 1.0f};
    case damage: return {0.40f, -0.05f, 0.85f, 1.0f};
    default: return {0.0f, -0.05f, 1.0f, 1.0f};
    }
}

pitmod::vr_layout::Layout pitmod::vr_layout::standard()
{
    Layout l;
    for (int i = 0; i < kBoxes; ++i)
        l.at[i] = standard(i);
    return l;
}

pitmod::vr_layout::Place pitmod::vr_layout::checked(Place p, int box)
{
    const Place s = standard(box);
    p.right = clean(p.right, -kKeptRight, kKeptRight, s.right);
    p.up = clean(p.up, kKeptDown, kKeptUp, s.up);
    p.depth = clean(p.depth, kKeptNear, kMaxDepth, s.depth);
    p.size = clean(p.size, kKeptSmall, kKeptBig, s.size);
    return p;
}

pitmod::vr_layout::Place pitmod::vr_layout::from_old_menu(int x_cm, int y_cm, int z_cm)
{
    // The old numbers were the middle of a picture 0.8 m wide; the menu's own middle was 0.1225 m under it. It was always 0.8 m wide,
    // so further away it looked smaller; size 1 is how big it looked at the old default, 0.85 m.
    const float z = static_cast<float>(std::clamp(z_cm, 30, 200)) / 100.0f;
    return checked({static_cast<float>(x_cm) / 100.0f / z, (static_cast<float>(y_cm) / 100.0f - 0.1225f) / z, z, 0.85f / z}, menu);
}

pitmod::vr_layout::Place pitmod::vr_layout::old_bar()
{
    // The middle of its picture was 0.12 m under the eyes at 1 m, the bar's own middle 0.1 m above that.
    return {0.0f, -0.02f, 1.0f, 1.0f};
}

float pitmod::vr_layout::snap(float metres, int grid_cm)
{
    if (grid_cm <= 0)
        return metres;
    const float g = static_cast<float>(grid_cm) / 100.0f;
    return std::round(metres / g) * g;
}

pitmod::vr_layout::Pose pitmod::vr_layout::pose(const Place &p, float off_right, float off_up)
{
    const float x = p.right * p.depth, y = p.up * p.depth, z = -p.depth;
    const float far_away = std::sqrt(x * x + y * y + z * z), flat = std::sqrt(x * x + z * z);
    const float n[3] = {-x / far_away, -y / far_away, -z / far_away};       // to the eyes
    const float r[3] = {-z / flat, 0, x / flat};                            // level: never tipped to one side
    const float u[3] = {n[1] * r[2] - n[2] * r[1], n[2] * r[0] - n[0] * r[2], n[0] * r[1] - n[1] * r[0]};
    const float at[3] = {x, y, z};
    Pose out;
    out.grow = p.depth * p.size;
    for (int i = 0; i < 3; ++i)
    {
        out.m[i][0] = r[i];
        out.m[i][1] = u[i];
        out.m[i][2] = n[i];
        out.m[i][3] = at[i] - (r[i] * off_right + u[i] * off_up) * out.grow;
    }
    return out;
}
