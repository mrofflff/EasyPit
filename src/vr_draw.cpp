#include "vr_draw.h"
#include "damage_draw.h"

#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#ifndef PITMOD_PREVIEW  // tools/preview.cpp draws with its own ImGui, without ReShade
#include <reshade.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <vector>

namespace
{
    namespace vl = pitmod::vr_layout;
    using pitmod::vr_draw::State;

    // Both pictures are made on a canvas 720 wide and scaled to the window.
    constexpr float kW = 720, kSeatH = 460, kAboveH = 500;
    constexpr float kPi = 3.14159265f;

    ImU32 grey(int v, float a = 1.0f) { return IM_COL32(v, v, v, static_cast<int>(a * 255.0f + 0.5f)); }
    ImU32 white(float a) { return grey(255, a); }
    constexpr ImU32 kBoxColour[vl::kBoxes] = {IM_COL32(0x43, 0xc9, 0x57, 255), IM_COL32(0x4d, 0xb4, 0xff, 255), IM_COL32(0xff, 0x9e, 0x0d, 255)};

    // An outline made of lines and curves, on the canvas.
    struct Path
    {
        std::vector<ImVec2> p;
        Path &line(float x, float y)
        {
            p.push_back(ImVec2(x, y));
            return *this;
        }
        Path &quad(float ax, float ay, float x, float y)
        {
            const ImVec2 s = p.back();
            return cubic(s.x + (ax - s.x) * 2 / 3, s.y + (ay - s.y) * 2 / 3, x + (ax - x) * 2 / 3, y + (ay - y) * 2 / 3, x, y);
        }
        Path &cubic(float ax, float ay, float bx, float by, float x, float y)
        {
            const ImVec2 s = p.back();
            for (int i = 1; i <= 14; ++i)
            {
                const float t = static_cast<float>(i) / 14.0f, u = 1 - t;
                p.push_back(ImVec2(u * u * u * s.x + 3 * u * u * t * ax + 3 * u * t * t * bx + t * t * t * x,
                    u * u * u * s.y + 3 * u * u * t * ay + 3 * u * t * t * by + t * t * t * y));
            }
            return *this;
        }
    };
    Path rounded(float x, float y, float w, float h, float r)
    {
        Path q;
        const float cx[4] = {x + w - r, x + w - r, x + r, x + r}, cy[4] = {y + r, y + h - r, y + h - r, y + r};
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i <= 6; ++i)
            {
                const float a = kPi * 0.5f * (static_cast<float>(c) - 1.0f + static_cast<float>(i) / 6.0f);
                q.line(cx[c] + r * std::cos(a), cy[c] + r * std::sin(a));
            }
        return q;
    }

    // A shade of grey that changes evenly over the stops, left to right or top to bottom.
    struct Shade
    {
        std::initializer_list<int> stops;
        float from = 0, to = 1;
        bool down = false;
        int at(float v) const
        {
            const int n = static_cast<int>(stops.size());
            if (n == 1)
                return *stops.begin();
            const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f) * static_cast<float>(n - 1);
            const int i = std::min(static_cast<int>(t), n - 2);
            const int a = stops.begin()[i], b = stops.begin()[i + 1];
            return static_cast<int>(static_cast<float>(a) + static_cast<float>(b - a) * (t - static_cast<float>(i)) + 0.5f);
        }
    };

    struct Canvas
    {
        ImDrawList *dl;
        ImVec2 o;                       // top left in the window
        float k;                        // scale

        ImVec2 at(float x, float y) const { return ImVec2(o.x + x * k, o.y + y * k); }
        void line(float x0, float y0, float x1, float y1, ImU32 c, float w = 1.0f) const { dl->AddLine(at(x0, y0), at(x1, y1), c, std::max(w * k, 1.0f)); }
        void dashes(float x0, float y0, float x1, float y1, ImU32 c, float w, float on, float off) const
        {
            const float len = std::hypot(x1 - x0, y1 - y0);
            if (len < 1)
                return;
            const float dx = (x1 - x0) / len, dy = (y1 - y0) / len;
            for (float d = 0; d < len; d += on + off)
            {
                const float e = std::min(d + on, len);
                line(x0 + dx * d, y0 + dy * d, x0 + dx * e, y0 + dy * e, c, w);
            }
        }
        // Lit: a soft glow and a bright middle.
        void glow(float x0, float y0, float x1, float y1) const
        {
            line(x0, y0, x1, y1, white(0.16f), 9);
            line(x0, y0, x1, y1, white(0.30f), 5);
            line(x0, y0, x1, y1, white(1.0f), 2);
        }
        void outline(const Path &q, ImU32 c, float w, bool closed = true) const
        {
            std::vector<ImVec2> s;
            for (const ImVec2 &v : q.p)
                s.push_back(at(v.x, v.y));
            dl->AddPolyline(s.data(), static_cast<int>(s.size()), c, closed ? ImDrawFlags_Closed : 0, std::max(w * k, 1.0f));
        }
        // Any shape, in rows: ImGui has no shaded shapes of its own. The outline drawn over it hides the steps at the edge.
        void fill(const Path &q, const Shade &s) const
        {
            float top = 1e9f, bottom = -1e9f;
            for (const ImVec2 &v : q.p)
                top = std::min(top, v.y), bottom = std::max(bottom, v.y);
            const float y0 = std::floor(o.y + std::max(top, 0.0f) * k), y1 = o.y + bottom * k, row = 2.0f;
            for (float y = y0; y < y1; y += row)
            {
                const float cy = (y + row * 0.5f - o.y) / k;
                float x[8];
                int n = 0;
                for (size_t i = 0; i < q.p.size() && n < 8; ++i)
                {
                    const ImVec2 a = q.p[i], b = q.p[(i + 1) % q.p.size()];
                    if ((a.y <= cy) != (b.y <= cy))
                        x[n++] = a.x + (b.x - a.x) * (cy - a.y) / (b.y - a.y);
                }
                std::sort(x, x + n);
                for (int i = 0; i + 1 < n; i += 2)
                    span(x[i], x[i + 1], y, y + row, cy, s);
            }
        }
        void span(float a, float b, float y0, float y1, float cy, const Shade &s) const
        {
            if (s.down || s.stops.size() == 1)
            {
                dl->AddRectFilled(ImVec2(o.x + a * k, y0), ImVec2(o.x + b * k, y1), grey(s.at(cy)));
                return;
            }
            const float step = (s.to - s.from) / static_cast<float>(s.stops.size() - 1);
            float x = a;
            while (x < b - 0.01f)
            {
                const float next = std::min(b, s.from + (std::floor((x - s.from) / step + 0.001f) + 1.0f) * step);
                const ImU32 l = grey(s.at(x)), r = grey(s.at(next));
                dl->AddRectFilledMultiColor(ImVec2(o.x + x * k, y0), ImVec2(o.x + next * k, y1), l, r, r, l);
                x = next;
            }
        }
        void shape(const Path &q, const Shade &s, int edge, float w) const
        {
            fill(q, s);
            outline(q, grey(edge), w);
        }
        ImVec2 size(const char *t) const
        {
            const ImVec2 z = ImGui::CalcTextSize(t, nullptr, false, -1.0f);
            return ImVec2(z.x / k, z.y / k);
        }
        // Text with a dark edge, x is its left side or its middle.
        void text(float x, float y, const char *t, ImU32 c, bool middle) const
        {
            const ImVec2 z = size(t), p = at(middle ? x - z.x * 0.5f : x, y - z.y * 0.5f);
            for (const ImVec2 d : {ImVec2(-1, 0), ImVec2(1, 0), ImVec2(0, -1), ImVec2(0, 1)})
                dl->AddText(ImVec2(p.x + d.x, p.y + d.y), IM_COL32(16, 16, 16, 255), t, nullptr);
            dl->AddText(p, c, t, nullptr);
        }
        // The name on a white label, kept inside the picture. y: its lower edge.
        void label(float x, float y, const char *t) const
        {
            const ImVec2 z = size(t);
            const float w = z.x + 14 / k, h = z.y + 6 / k;
            x = std::clamp(x, w * 0.5f + 3, kW - w * 0.5f - 3);
            y = std::max(y, h + 3);
            dl->AddRectFilled(at(x - w * 0.5f, y - h), at(x + w * 0.5f, y), white(1.0f), 3.0f);
            const ImVec2 p = at(x - z.x * 0.5f, y - h * 0.5f - z.y * 0.5f);
            dl->AddText(p, IM_COL32(17, 17, 17, 255), t, nullptr);
        }
    };

    // ---- From the seat: 1 m to the side at 1 m ahead is kSeat on the canvas, the eyes look at (kCx, kCy).
    constexpr float kSeat = 430, kCx = 360, kCy = 190;

    void wheel_ahead(const Canvas &c, float s)
    {
        const float x = kCx + s * 262, y = kCy + 22, w = 104, h = 150, a = x - w * 0.5f;
        c.dl->AddEllipseFilled(c.at(x, y + h - 4), ImVec2(w * 0.68f * c.k, 13 * c.k), IM_COL32(0, 0, 0, 128), 0.0f, 32);
        const float i = x - s * w * 0.5f;
        c.shape(Path{}.line(i, y + 40).line(i - s * 9, y + 50).line(i - s * 9, y + 112).line(i, y + 124), {{27}}, 106, 1.5f);
        c.shape(rounded(a, y, w, h, 24), {{12, 66, 48, 12}, a, a + w}, 106, 1.5f);
        for (const float t : {0.27f, 0.5f, 0.73f})
            c.line(a + w * t, y + 1, a + w * t, y + h - 1, IM_COL32(0, 0, 0, 140), 3);
    }

    // The cockpit's edge: low, round the steering wheel, and wider the nearer it comes.
    Path cockpit(float wide, float top, float middle)
    {
        const float h = kSeatH + 1;
        Path q;
        q.line(kCx - wide, h).cubic(kCx - wide * 0.86f, kSeatH - 52, kCx - wide * 0.72f, kCy + top + 40, kCx - middle, kCy + top + 12);
        q.quad(kCx, kCy + top - 12, kCx + middle, kCy + top + 12);
        q.cubic(kCx + wide * 0.72f, kCy + top + 40, kCx + wide * 0.86f, kSeatH - 52, kCx + wide, h);
        return q;
    }

    void seat_picture(const Canvas &c)
    {
        const float cx = kCx, cy = kCy, h = kSeatH;
        // Sky, hills, ground, road.
        c.dl->AddRectFilledMultiColor(c.at(0, 0), c.at(kW, cy * 0.5f), grey(25), grey(25), grey(43), grey(43));
        c.dl->AddRectFilledMultiColor(c.at(0, cy * 0.5f), c.at(kW, cy), grey(43), grey(43), grey(90), grey(90));
        c.fill(Path{}.line(0, cy).line(0, cy - 22).quad(60, cy - 40, 130, cy - 22).quad(210, cy - 4, 270, cy - 14).quad(330, cy - 24, 420, cy - 20)
            .quad(510, cy - 16, 560, cy - 30).quad(640, cy - 46, kW, cy - 16).line(kW, cy), {{38}});
        c.dl->AddRectFilledMultiColor(c.at(0, cy), c.at(kW, h), grey(60), grey(60), grey(26), grey(26));
        c.fill(Path{}.line(cx - 7, cy).line(cx + 7, cy).line(kW + 330, h).line(-330, h), {{74, 34}, cy, h, true});
        for (const float s : {-1.0f, 1.0f})
        {
            c.dl->AddQuadFilled(c.at(cx + s * 7, cy), c.at(cx + s * 8, cy), c.at(cx + s * 690, h), c.at(cx + s * 655, h), grey(189));
            for (int i = 0; i < 7; ++i)                 // kerbs
            {
                const float a = 1.0f / (1.0f + static_cast<float>(i) * 0.9f), b = 1.0f / (1.35f + static_cast<float>(i) * 0.9f);
                const float ya = cy + a * (h - cy), yb = cy + b * (h - cy);
                c.dl->AddQuadFilled(c.at(cx + s * (8 + 690 * a), ya), c.at(cx + s * (8 + 760 * a), ya), c.at(cx + s * (8 + 760 * b), yb), c.at(cx + s * (8 + 690 * b), yb), grey(138));
            }
        }
        // Front wheels, their arms, the nose.
        for (const float s : {-1.0f, 1.0f})
        {
            wheel_ahead(c, s);
            constexpr float kArms[3][4] = {{36, 92, 208, 70}, {54, 132, 208, 98}, {64, 150, 208, 112}};
            for (const auto &a : kArms)
            {
                c.line(cx + s * a[0], cy + a[1], cx + s * a[2], cy + a[3], grey(13), 9);
                c.line(cx + s * a[0], cy + a[1], cx + s * a[2], cy + a[3], grey(122), 4);
            }
        }
        // The nose and the chassis are one piece: the nose's line runs on into the cockpit's edge.
        c.shape(Path{}.line(cx - 345, h).cubic(cx - 305, cy + 242, cx - 262, cy + 215, cx - 185, cy + 186).cubic(cx - 110, cy + 158, cx - 62, cy + 104, cx - 26, cy + 38)
            .quad(cx, cy + 28, cx + 26, cy + 38).cubic(cx + 62, cy + 104, cx + 110, cy + 158, cx + 185, cy + 186).cubic(cx + 262, cy + 215, cx + 305, cy + 242, cx + 345, h),
            {{20, 62, 134, 62, 20}, cx - 300, cx + 300}, 160, 2);
        // Mirrors.
        for (const float s : {-1.0f, 1.0f})
        {
            c.line(cx + s * 205, cy + 206, cx + s * 262, cy + 122, grey(13), 9);
            c.line(cx + s * 205, cy + 206, cx + s * 262, cy + 122, grey(119), 3);
            const float x = cx + s * 276;
            c.shape(rounded(x - 50, cy + 84, 100, 42, 13), {{28}}, 138, 2);
            c.fill(rounded(x - 42, cy + 90, 84, 30, 9), {{119, 58}, cy + 90, cy + 120, true});
        }
        c.shape(cockpit(304, 168, 114), {{58, 27}, cy + 160, h, true}, 106, 1.2f);
        c.shape(cockpit(242, 178, 106), {{16, 3}, cy + 178, h, true}, 90, 1.5f);
        // The steering wheel.
        const float y = cy + 186;
        c.shape(Path{}.line(cx - 96, y).quad(cx, y - 12, cx + 96, y).quad(cx + 128, y + 6, cx + 130, y + 50).line(cx + 122, h + 1).line(cx - 122, h + 1)
            .line(cx - 130, y + 50).quad(cx - 128, y + 6, cx - 96, y), {{60, 26}, y, h, true}, 176, 2);
        c.shape(rounded(cx - 44, y + 12, 88, 42, 5), {{10}}, 138, 1.5f);
        for (const float s : {-1.0f, 1.0f})
            c.outline(Path{}.line(cx + s * 96, y + 3).quad(cx + s * 78, y + 36, cx + s * 88, h), grey(106), 1.5f, false);
    }

    // A simple picture of a box as it looks in the headset; x, y: its middle.
    void face(const Canvas &c, int box, float x, float y, float w, float h, bool selected)
    {
        ImDrawList *dl = c.dl;
        const float a = x - w * 0.5f, b = y - h * 0.5f;
        if (box == vl::damage)
        {
            const float s = w * c.k / 90.0f;            // the real one, damage_draw.h
            pitmod::damage_draw::draw_box(dl, c.at(a, b), s, 0.94f, {.visible = true, .on = true, .damaged = true}, 0);
            if (selected)
                dl->AddRect(c.at(a, b), c.at(a + w, b + h), white(1.0f), 10 * s, 0, 2.5f);
            return;
        }
        const auto words = [&](float px, float py, float high, const char *t) {
            const float f = std::max(high * c.k, 6.0f);
            const ImVec2 z = ImGui::CalcTextSize(t, nullptr, false, -1.0f), p = c.at(px, py);
            const float r = f / ImGui::GetFontSize();
            dl->AddText(ImGui::GetFont(), f, ImVec2(p.x - z.x * r * 0.5f, p.y - z.y * r * 0.5f), white(1.0f), t, nullptr, 0.0f, nullptr);
        };
        const float round = std::min(10.0f, h * 0.1f) * c.k;
        dl->AddRectFilled(c.at(a, b), c.at(a + w, b + h), IM_COL32(15, 17, 19, 240), round);
        dl->AddRect(c.at(a, b), c.at(a + w, b + h), white(selected ? 1.0f : 0.4f), round, 0, selected ? 2.5f : 1.0f);
        if (box == vl::bar)
        {
            words(x, b + h * 0.25f, std::clamp(h * 0.17f, 11.0f, 26.0f), "about 8.1 laps");
            const float q = a + w * 0.06f, m = w * 0.88f, t = b + h * 0.5f, k = h * 0.24f;
            dl->AddRectFilled(c.at(q, t), c.at(q + m * 0.5f, t + k), IM_COL32(0x8d, 0x2b, 0x2b, 255));
            dl->AddRectFilled(c.at(q + m * 0.5f, t), c.at(q + m * 0.56f, t + k), IM_COL32(0xc9, 0xa2, 0x27, 255));
            dl->AddRectFilled(c.at(q + m * 0.56f, t), c.at(q + m, t + k), IM_COL32(0x2f, 0x8f, 0x42, 255));
            c.line(q + m * 0.54f, t - 3, q + m * 0.54f, t + k + 3, white(1.0f), 2);
            return;
        }
        struct Tyre { float x, y; const char *name; ImU32 colour; };
        for (const Tyre &t : {Tyre{0, -0.31f, "Soft", IM_COL32(0xe0, 0x41, 0x3a, 255)}, Tyre{-0.33f, 0, "Hard", IM_COL32(0xdd, 0xdd, 0xdd, 255)},
                 Tyre{0.33f, 0, "Wet", IM_COL32(0x4a, 0x8c, 0xff, 255)}, Tyre{0, 0.31f, "Medium", IM_COL32(0xe6, 0xc1, 0x2f, 255)}})
        {
            const float mx = x + w * t.x, my = y + h * t.y, bw = w * 0.32f, bh = h * 0.27f;
            dl->AddRectFilled(c.at(mx - bw * 0.5f, my - bh * 0.5f), c.at(mx + bw * 0.5f, my + bh * 0.5f), IM_COL32(41, 43, 48, 255), 4 * c.k);
            dl->AddRect(c.at(mx - bw * 0.5f, my - bh * 0.5f), c.at(mx + bw * 0.5f, my + bh * 0.5f), t.colour, 4 * c.k, 0, 1.5f);
            words(mx, my, bh * 0.62f, t.name);
        }
    }

    // The lines are never drawn closer than 4 cm; a finer grid still snaps to every step.
    float line_step(int cm)
    {
        int k = cm;
        while (k < 4)
            k += cm;
        return static_cast<float>(k) / 100.0f;
    }

    // Kept inside the picture: a place from an older version can be outside it (vl::kKeptRight ...), and must still be there to grab.
    ImVec2 seat_middle(const vl::Place &p) { return ImVec2(std::clamp(kCx + p.right * kSeat, 20.0f, kW - 20.0f), std::clamp(kCy - p.up * kSeat, 20.0f, kSeatH - 20.0f)); }

    void draw_seat(const Canvas &c, const State &s, bool box_lit, bool grid_lit, bool size_lit)
    {
        seat_picture(c);
        const vl::Place &p = s.layout.at[s.selected];
        if (s.grid)
        {
            const float g = line_step(s.grid_cm) * kSeat;
            const auto ink = [&](int n) { return n == 0 ? white(grid_lit ? 1.0f : 0.40f) : white(grid_lit ? 0.55f : 0.09f); };
            for (int n = -20; n <= 20; ++n)
            {
                const float x = kCx + static_cast<float>(n) * g, y = kCy - static_cast<float>(n) * g;
                if (x >= 0 && x <= kW)
                    c.line(x, 0, x, kSeatH, ink(n), grid_lit ? 1.6f : 1.0f);
                if (y >= 0 && y <= kSeatH)
                    c.line(0, y, kW, y, ink(n), grid_lit ? 1.6f : 1.0f);
            }
        }
        const ImVec2 m = seat_middle(p);
        if (box_lit)                                    // also with the grid off: to line boxes up by eye
        {
            c.glow(m.x, 0, m.x, kSeatH);
            c.glow(0, m.y, kW, m.y);
        }
        if (vl::centred(p))
            c.dashes(kCx, 0, kCx, kSeatH, white(1.0f), 2, 7, 5);
        for (int i = 0; i <= vl::kBoxes; ++i)           // the selected one last
        {
            const int b = i == vl::kBoxes ? s.selected : i;
            if (i < vl::kBoxes && i == s.selected)
                continue;
            const vl::Place &q = s.layout.at[b];
            const ImVec2 at = seat_middle(q);
            const vl::Extent e = vl::extent(b);
            face(c, b, at.x, at.y, e.w * q.size * kSeat, e.h * q.size * kSeat, b == s.selected);
        }
        char name[64];
        if (size_lit)
            std::snprintf(name, sizeof(name), "%s, %d%%", vl::kNames[s.selected], static_cast<int>(p.size * 100.0f + 0.5f));
        else
            std::snprintf(name, sizeof(name), "%s%s", vl::kNames[s.selected], vl::centred(p) ? ", in the middle" : "");
        c.label(m.x, m.y - vl::extent(s.selected).h * p.size * kSeat * 0.5f - 6, name);
        c.text(12, 10 + c.size("x").y * 0.5f, "From the seat", grey(204), false);
    }

    // ---- From above: the eyes at (kCx, kEyes), 1 m is kAbove.
    constexpr float kAbove = 200, kEyes = 440;
    ImVec2 above(float x, float z) { return ImVec2(kCx + x * kAbove, kEyes - z * kAbove); }
    ImVec2 above_middle(const vl::Place &p)
    {
        const ImVec2 m = above(p.right * p.depth, p.depth);
        return ImVec2(std::clamp(m.x, 20.0f, kW - 20.0f), m.y);
    }

    void above_picture(const Canvas &c)
    {
        const auto add = [](Path &q, float x, float z) { const ImVec2 v = above(x, z); q.line(v.x, v.y); };
        const auto curve = [](Path &q, float ax, float az, float bx, float bz, float x, float z) {
            const ImVec2 a = above(ax, az), b = above(bx, bz), e = above(x, z);
            q.cubic(a.x, a.y, b.x, b.y, e.x, e.y);
        };
        // Front wing: one piece from side to side, under the nose.
        Path wing;
        add(wing, -0.74f, 1.92f);
        curve(wing, -0.5f, 1.99f, -0.25f, 2.0f, 0, 2.0f);
        curve(wing, 0.25f, 2.0f, 0.5f, 1.99f, 0.74f, 1.92f);
        add(wing, 0.74f, 1.79f);
        curve(wing, 0.5f, 1.86f, 0.25f, 1.87f, 0, 1.87f);
        curve(wing, -0.25f, 1.87f, -0.5f, 1.86f, -0.74f, 1.79f);
        c.shape(wing, {{48}}, 154, 1.5f);
        for (const float s : {-1.0f, 1.0f})
        {
            constexpr float kArms[2][4] = {{0.20f, 1.0f, 0.75f, 1.32f}, {0.15f, 1.45f, 0.75f, 1.42f}};
            for (const auto &a : kArms)
            {
                const ImVec2 u = above(s * a[0], a[1]), v = above(s * a[2], a[3]);
                c.line(u.x, u.y, v.x, v.y, grey(125), 3);
            }
            const ImVec2 t = above(s * 0.86f - 0.13f, 1.66f);
            c.shape(rounded(t.x, t.y, 0.26f * kAbove, 0.56f * kAbove, 9), {{20, 51, 20}, t.x, t.x + 0.26f * kAbove}, 125, 2);
            const ImVec2 e = above(s * 0.755f - 0.02f, 1.95f);
            c.shape(rounded(e.x, e.y, 0.04f * kAbove, 0.23f * kAbove, 3), {{74}}, 160, 1.3f);
        }
        // Body and nose in one line, cockpit, steering wheel.
        Path body, tub;
        add(body, -0.33f, -0.29f);
        add(body, -0.37f, 0.1f);
        curve(body, -0.33f, 0.7f, -0.17f, 1.0f, -0.12f, 1.88f);
        curve(body, -0.115f, 2.03f, -0.07f, 2.07f, 0, 2.07f);
        curve(body, 0.07f, 2.07f, 0.115f, 2.03f, 0.12f, 1.88f);
        curve(body, 0.17f, 1.0f, 0.33f, 0.7f, 0.37f, 0.1f);
        add(body, 0.33f, -0.29f);
        c.shape(body, {{28, 61, 28}, kCx - 75, kCx + 75}, 154, 2);
        for (const ImVec2 v : {ImVec2(-0.24f, -0.27f), ImVec2(-0.27f, 0.2f), ImVec2(-0.2f, 0.52f), ImVec2(0.2f, 0.52f), ImVec2(0.27f, 0.2f), ImVec2(0.24f, -0.27f)})
            add(tub, v.x, v.y);
        c.shape(tub, {{12}}, 125, 2);
        const ImVec2 w = above(-0.15f, 0.47f);
        c.shape(rounded(w.x, w.y, 0.3f * kAbove, 0.05f * kAbove, 4.9f), {{85}}, 176, 1.5f);
    }

    void draw_above(const Canvas &c, const State &s, bool box_lit, bool grid_lit)
    {
        c.dl->AddRectFilled(c.at(0, 0), c.at(kW, kAboveH), grey(18));
        const vl::Place &p = s.layout.at[s.selected];
        if (s.grid)                                     // depth lines, and lines of sight like the seat picture's upright ones
        {
            const float g = line_step(s.grid_cm);
            const ImU32 ink = white(grid_lit ? 0.40f : 0.08f);
            for (float z = g; z <= 2.19f; z += g)
                c.line(0, above(0, z).y, kW, above(0, z).y, ink);
            for (int n = -15; n <= 15; ++n)
            {
                const ImVec2 far_end = above(static_cast<float>(n) * g * 2.2f, 2.2f);
                c.line(kCx, kEyes, far_end.x, far_end.y, n == 0 ? white(0.5f) : ink);
            }
        }
        above_picture(c);
        const float text_w = c.size("200 cm").x;
        for (const int cm : {50, 100, 150, 200})
        {
            const float y = above(0, static_cast<float>(cm) / 100.0f).y;
            c.dashes(16 + text_w, y, kW - 12, y, white(0.35f), 1, 4, 6);
            char t[16];
            std::snprintf(t, sizeof(t), "%d cm", cm);
            c.text(8, y, t, grey(187), false);
        }
        const ImVec2 m = above_middle(p);
        if (box_lit)
        {
            const ImVec2 a = above(p.right * 0.2f, 0.2f), b = above(p.right * 2.2f, 2.2f);
            c.glow(0, m.y, kW, m.y);
            c.glow(a.x, a.y, b.x, b.y);
        }
        // The driver: a round head with a box in front.
        c.shape(rounded(kCx - 17, kEyes - 36, 34, 24, 4), {{26}}, 255, 2.5f);
        c.dl->AddCircleFilled(c.at(kCx, kEyes), 21 * c.k, grey(44), 32);
        c.dl->AddCircle(c.at(kCx, kEyes), 21 * c.k, white(1.0f), 32, 2.5f * c.k);
        const float text_h = c.size("x").y;
        for (int i = 0; i <= vl::kBoxes; ++i)
        {
            const int b = i == vl::kBoxes ? s.selected : i;
            const bool selected = b == s.selected;
            if (i < vl::kBoxes && selected)
                continue;
            const vl::Place &q = s.layout.at[b];
            const ImVec2 at = above_middle(q);
            if (selected)
                c.dashes(kCx, kEyes - 38, at.x, at.y, white(1.0f), 1.5f, 6, 5);
            const float w = std::max(14.0f, vl::extent(b).w * q.size * q.depth * kAbove) * 0.5f, a = std::atan(q.right), cs = std::cos(a), sn = std::sin(a);
            const auto corner = [&](float x, float y) { return c.at(at.x + x * cs - y * sn, at.y + x * sn + y * cs); };
            const ImVec2 quad[4] = {corner(-w, -9), corner(w, -9), corner(w, 9), corner(-w, 9)};
            c.dl->AddQuadFilled(quad[0], quad[1], quad[2], quad[3], kBoxColour[b]);
            c.dl->AddQuad(quad[0], quad[1], quad[2], quad[3], selected ? white(1.0f) : grey(11), selected ? 3.0f : 1.5f);
            if (!selected)
                c.text(at.x, at.y + 14 + text_h * 0.5f, vl::kNames[b], grey(232), true);
        }
        char name[64];
        std::snprintf(name, sizeof(name), "%s, %d cm", vl::kNames[s.selected], static_cast<int>(p.depth * 100.0f + 0.5f));
        c.label(m.x, m.y - 14, name);
        c.text(12, kAboveH - 10 - text_h * 1.7f, "From above", grey(204), false);
        c.text(12, kAboveH - 10 - text_h * 0.5f, "drag up = further away", grey(204), false);
    }

    // ---- The mouse
    int hit(const State &s, bool seat, float x, float y)
    {
        const auto on = [&](int b, float smallest, float margin) {
            const vl::Place &p = s.layout.at[b];
            const vl::Extent e = vl::extent(b);
            const ImVec2 m = seat ? seat_middle(p) : above_middle(p);
            const float w = seat ? e.w * p.size * kSeat : e.w * p.size * p.depth * kAbove, h = seat ? e.h * p.size * kSeat : 24;
            return std::fabs(x - m.x) <= std::max(w * 0.5f, smallest) + margin && std::fabs(y - m.y) <= std::max(h * 0.5f, smallest * 0.6f) + margin;
        };
        if (on(vl::damage, 0, 0))                       // the small one can lie on a big one
            return vl::damage;
        if (on(s.selected, 20, 5))
            return s.selected;
        for (int b = vl::kBoxes - 1; b >= 0; --b)
            if (on(b, 20, 5))
                return b;
        return -1;
    }

    // The picture's area takes the mouse: a click picks a box, a drag moves it. True when the drag ends.
    bool drag(const char *id, State &s, bool seat, ImVec2 o, float k, float h)
    {
        static ImVec2 grab;                             // from the box's middle to the mouse; only one can be dragged at a time
        static bool held = false, moved = false;
        ImGui::SetCursorScreenPos(o);
        ImGui::InvisibleButton(id, ImVec2(kW * k, h * k), ImGuiButtonFlags_MouseButtonLeft);
        const ImVec2 at = ImGui::GetIO().MousePos;
        const float x = (at.x - o.x) / k, y = (at.y - o.y) / k;
        if (ImGui::IsItemActivated())
        {
            moved = false;
            const int b = hit(s, seat, x, y);
            held = b >= 0;
            if (held)
            {
                s.selected = b;
                const ImVec2 m = seat ? seat_middle(s.layout.at[b]) : above_middle(s.layout.at[b]);
                grab = ImVec2(x - m.x, y - m.y);
            }
        }
        const bool active = ImGui::IsItemActive();
        if ((active && held) || (!active && ImGui::IsItemHovered(0) && hit(s, seat, x, y) >= 0))
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        if (active && held && (moved || ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)))
        {
            moved = true;                               // a click alone never moves a box
            const int g = s.grid ? s.grid_cm : 0;
            vl::Place &p = s.layout.at[s.selected];
            const float mx = x - grab.x, my = y - grab.y;
            if (seat)
            {
                p.right = std::clamp(vl::snap((mx - kCx) / kSeat, g), -vl::kMaxRight, vl::kMaxRight);
                p.up = std::clamp(vl::snap((kCy - my) / kSeat, g), vl::kMinUp, vl::kMaxUp);
            }
            else
            {
                p.depth = std::clamp(vl::snap((kEyes - my) / kAbove, g), vl::kMinDepth, vl::kMaxDepth);
                p.right = std::clamp(vl::snap((mx - kCx) / kAbove / p.depth, g), -vl::kMaxRight, vl::kMaxRight);
            }
            s.lit_box = ImGui::GetTime();
        }
        if (!ImGui::IsItemDeactivated())
            return false;
        const bool done = held && moved;
        held = moved = false;
        return done;
    }

    // One value in whole cm or %. True when it is let go.
    bool slider(const char *name, float &v, float low, float high, const char *format, int step, bool *changed)
    {
        int n = static_cast<int>(std::lround(v * 100.0f));
        if (ImGui::SliderInt(name, &n, static_cast<int>(std::lround(low * 100.0f)), static_cast<int>(std::lround(high * 100.0f)), format, ImGuiSliderFlags_AlwaysClamp))
        {
            v = std::clamp(vl::snap(static_cast<float>(n) / 100.0f, step), low, high);
            *changed = true;
        }
        return ImGui::IsItemDeactivatedAfterEdit();
    }
}

bool pitmod::vr_draw::draw(State &s)
{
    const float fs = ImGui::GetFontSize(), room = ImGui::GetContentRegionAvail().x, gap = fs * 0.5f;
    const double now = ImGui::GetTime();
    const bool box_lit = now - s.lit_box < kLitS, grid_lit = now - s.lit_grid < kLitS, size_lit = now - s.lit_size < kLitS;
    s.selected = std::clamp(s.selected, 0, static_cast<int>(vl::kBoxes) - 1);
    bool save = false, moved = false;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 start = ImGui::GetCursorScreenPos();

    // Each picture with its own sliders right under it, so that the picture is in sight while they are moved. Next to each other in a
    // wide window, else under each other. The seat picture is the big one: it shows how big a box looks.
    const bool wide = room >= fs * 80.0f;
    const float seat_w = std::floor(std::clamp(wide ? (room - gap) * 0.58f : room, fs * 16.0f, fs * 56.0f));
    const float above_w = std::floor(std::clamp(wide ? (room - gap) * 0.42f : room, fs * 16.0f, fs * 40.0f));
    const float bar = std::min(seat_w, room) - fs * 9.0f, above_bar = wide ? above_w - fs * 9.0f : bar;
    const int g = s.grid ? s.grid_cm : 0;
    ImGui::PushID("vrplace");
    ImGui::BeginGroup();
    {
        const float k = seat_w / kW;
        save = drag("##seat", s, true, start, k, kSeatH) || save;
        dl->PushClipRect(start, ImVec2(start.x + seat_w, start.y + kSeatH * k), true);
        draw_seat({dl, start, k}, s, box_lit, grid_lit, size_lit);
        dl->PopClipRect();
        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + kSeatH * k + gap));

        vl::Place &p = s.layout.at[s.selected];
        bool sized = false;
        ImGui::TextUnformatted(vl::kNames[s.selected]);
        ImGui::PushItemWidth(bar);
        save = slider("Size", p.size, vl::kMinSize, vl::kMaxSize, "%d%%", 0, &sized) || save;
        save = slider("Left / right", p.right, -vl::kMaxRight, vl::kMaxRight, "%d cm", g, &moved) || save;
        save = slider("Down / up", p.up, vl::kMinUp, vl::kMaxUp, "%d cm", g, &moved) || save;
        ImGui::PopItemWidth();
        if (sized)
            s.lit_size = now;

        if (ImGui::Checkbox("##grid", &s.grid))
            save = true;
        if (ImGui::IsItemHovered(0))
            ImGui::SetTooltip("%s", "On: the grid shows and a box jumps from line to line.\nOff: move freely. The lines of the box you move still light up.");
        ImGui::SameLine();
        ImGui::BeginDisabled(!s.grid);
        ImGui::SetNextItemWidth(bar - (ImGui::GetCursorScreenPos().x - start.x));
        if (ImGui::SliderInt("Grid size", &s.grid_cm, kMinGrid, kMaxGrid, "%d cm", ImGuiSliderFlags_AlwaysClamp))
            s.lit_grid = now;
        save = ImGui::IsItemDeactivatedAfterEdit() || save;
        ImGui::EndDisabled();
    }
    ImGui::EndGroup();

    const ImVec2 next = ImGui::GetCursorScreenPos(), b = wide ? ImVec2(start.x + seat_w + gap, start.y) : ImVec2(start.x, next.y + gap);
    ImGui::SetCursorScreenPos(b);
    ImGui::BeginGroup();
    {
        const float k = above_w / kW;
        save = drag("##above", s, false, b, k, kAboveH) || save;
        dl->PushClipRect(b, ImVec2(b.x + above_w, b.y + kAboveH * k), true);
        draw_above({dl, b, k}, s, box_lit, grid_lit);
        dl->PopClipRect();
        ImGui::SetCursorScreenPos(ImVec2(b.x, b.y + kAboveH * k + gap));

        vl::Place &p = s.layout.at[s.selected];
        ImGui::SetNextItemWidth(above_bar);
        save = slider("Depth", p.depth, vl::kMinDepth, vl::kMaxDepth, "%d cm", g, &moved) || save;
        if (ImGui::IsItemHovered(0))
            ImGui::SetTooltip("%s", "How far away the box seems. It stays at the same spot and looks as big as before.");
        if (ImGui::Button("Place in the middle"))
        {
            p.right = 0;
            moved = save = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("All at this depth"))
        {
            for (vl::Place &q : s.layout.at)
                q.depth = p.depth;
            moved = save = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset all"))
        {
            s.layout = vl::standard();
            moved = save = true;
        }
    }
    ImGui::EndGroup();
    if (wide && ImGui::GetCursorScreenPos().y < next.y)     // below the longer one of the two
    {
        ImGui::SetCursorScreenPos(next);
        ImGui::Dummy(ImVec2(0, 0));
    }
    if (moved)
        s.lit_box = now;
    ImGui::PopID();
    return save;
}
