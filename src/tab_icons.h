// EasyPit tab symbols, drawn with plain ImGui calls. Every symbol lives on a 16 x 16 grid (1 unit = 1 px at font size 13).
// at = top left corner, u = pixels per unit (font size / 13), ink = colour.
#pragma once
#include "imgui.h"
#include <cmath>
#include <initializer_list>
namespace tab_icons
{
    struct Pen
    {
        ImDrawList *dl; ImVec2 at; float u; ImU32 ink;
        ImVec2 p(float x, float y) const { return ImVec2(at.x + x * u, at.y + y * u); }
        void line(std::initializer_list<ImVec2> pts, float w, bool closed = false) const
        { ImVec2 q[24]; int n = 0; for (const ImVec2 &v : pts) q[n++] = p(v.x, v.y); dl->AddPolyline(q, n, ink, closed ? ImDrawFlags_Closed : 0, w * u); }
        void fill(std::initializer_list<ImVec2> pts) const
        { ImVec2 q[32]; int n = 0; for (const ImVec2 &v : pts) q[n++] = p(v.x, v.y); dl->AddConcavePolyFilled(q, n, ink); }
        void rect(float x0, float y0, float x1, float y1, float r = 0) const { dl->AddRectFilled(p(x0, y0), p(x1, y1), ink, r * u); }
        void box(float x0, float y0, float x1, float y1, float r, float w) const { dl->AddRect(p(x0, y0), p(x1, y1), ink, r * u, 0, w * u); }
        void ring(float x, float y, float r, float w) const { dl->AddCircle(p(x, y), r * u, ink, 0, w * u); }
        void dot(float x, float y, float r) const { dl->AddCircleFilled(p(x, y), r * u, ink, 0); }
    };
    constexpr float kPi = 3.14159265f;
    inline void wheel_round(const Pen &d) { d.ring(8, 8, 6.6f, 1.8f); d.dot(8, 8, 2.2f); d.line({{2, 8}, {14, 8}}, 1.8f); d.line({{8, 8}, {8, 14}}, 1.8f); }
    inline void move_box(const Pen &d)
    {
        d.box(5, 5, 11, 11, 0.5f, 1.6f);
        for (int i = 0; i < 4; ++i)
        {
            const float c = (float)((i == 0) - (i == 2)), s = (float)((i == 1) - (i == 3));
            const auto r = [&](float a, float b) { return d.p(8 + a * c - b * s, 8 + a * s + b * c); };
            const ImVec2 t[3] = {r(8, 0), r(5, 2.8f), r(5, -2.8f)};
            d.dl->AddConcavePolyFilled(t, 3, d.ink);
        }
    }
    inline void vr_outline(const Pen &d)
    {
        d.line({{3.6f, 4}, {12.4f, 4}, {13.6f, 5.2f}, {13.6f, 11}, {12.4f, 12.2f}, {10.3f, 12.2f}, {9, 10}, {7, 10}, {5.7f, 12.2f}, {3.6f, 12.2f}, {2.4f, 11}, {2.4f, 5.2f}}, 1.5f, true);
        d.rect(0, 6.4f, 1.8f, 9.8f, 0.5f); d.rect(14.2f, 6.4f, 16, 9.8f, 0.5f);
    }
    inline void car_wrench(const Pen &d)
    {
        d.fill({{0.4f, 13}, {0.4f, 9.6f}, {3.4f, 9}, {5.2f, 6.4f}, {10.4f, 6.4f}, {12.6f, 9}, {15.6f, 9.8f}, {15.6f, 13}});
        d.dot(4, 13, 2); d.dot(12, 13, 2);
        d.rect(4.6f, 1.6f, 10, 3.4f);
        d.fill({{9.2f, 1.2f}, {10.4f, 0}, {12.6f, 0}, {12.6f, 1.5f}, {11.2f, 1.5f}, {11.2f, 3.5f}, {12.6f, 3.5f}, {12.6f, 5}, {10.4f, 5}, {9.2f, 3.8f}});
    }
    inline void gear(const Pen &d, int teeth, float half, float ring_r, float ring_w)
    {
        d.ring(8, 8, ring_r, ring_w);
        const float in = ring_r + ring_w * 0.5f - 0.7f, out = 7.9f;
        for (int i = 0; i < teeth; ++i)
        {
            const float a = 2 * kPi * i / teeth - kPi / 2, c = std::cos(a), s = std::sin(a);
            const auto r = [&](float x, float y) { return d.p(8 + x * c - y * s, 8 + x * s + y * c); };
            const ImVec2 q[4] = {r(in, -half * 1.25f), r(out, -half * 0.8f), r(out, half * 0.8f), r(in, half * 1.25f)};
            d.dl->AddConvexPolyFilled(q, 4, d.ink);
        }
    }
    inline void gear_eight(const Pen &d) { gear(d, 8, 1.35f, 4.1f, 3.2f); }
    inline void cone(const Pen &d)
    {
        d.fill({{7, 1}, {9, 1}, {10, 4.6f}, {6, 4.6f}});
        d.fill({{5.6f, 6.1f}, {10.4f, 6.1f}, {11.2f, 9}, {4.8f, 9}});
        d.fill({{4.4f, 10.5f}, {11.6f, 10.5f}, {12.2f, 12.8f}, {3.8f, 12.8f}});
        d.rect(1.4f, 12.6f, 14.6f, 14.8f, 0.6f);
    }
    // v1.1.20: the road sign for "be careful": red, whatever the text colour; the '!' in the text colour. Both follow its alpha (greyed out).
    inline void warning_triangle(const Pen &d)
    {
        Pen red = d;
        red.ink = ImGui::ColorConvertFloat4ToU32(ImVec4(0.90f, 0.22f, 0.20f, ImGui::ColorConvertU32ToFloat4(d.ink).w));
        red.fill({{7.2f, 1.4f}, {8.8f, 1.4f}, {15.6f, 13.4f}, {14.8f, 14.8f}, {1.2f, 14.8f}, {0.4f, 13.4f}});
        d.rect(7.1f, 5.4f, 8.9f, 10.2f, 0.4f);
        d.rect(7.1f, 11.4f, 8.9f, 13.2f, 0.4f);
    }
    inline void tyre(const Pen &d) { d.ring(8, 8, 6.2f, 3.0f); d.ring(8, 8, 2.4f, 1.3f); }
    inline void fuel_pump(const Pen &d)
    {
        d.box(2.4f, 1.8f, 9.4f, 14, 0.8f, 1.6f);
        d.rect(2, 7, 9.8f, 14.4f, 0.5f); d.rect(0.8f, 13.4f, 11, 15);
        d.line({{9.8f, 8.4f}, {11.6f, 8.4f}, {11.6f, 11.6f}, {12.7f, 12.7f}, {13.8f, 11.6f}, {13.8f, 5.4f}, {11.4f, 3}}, 1.4f);
    }
    inline void rain(const Pen &d)
    {
        d.dot(4.6f, 7, 2.9f); d.dot(8.6f, 5, 3.8f); d.dot(12.2f, 7.2f, 2.7f); d.rect(4.6f, 6, 12.2f, 9.9f);
        for (const float x : {4.8f, 8.4f, 12.0f}) d.line({{x, 11.4f}, {x - 1.4f, 15}}, 1.5f);
    }
    inline void pit_button(const Pen &d)
    {
        d.rect(1.6f, 11, 14.4f, 14.4f, 1);
        d.rect(4, 8.2f, 12, 10.2f, 0.8f);
        d.rect(7.1f, 1, 8.9f, 4.4f); d.fill({{4.8f, 3.8f}, {11.2f, 3.8f}, {8, 7.2f}});
    }
}
