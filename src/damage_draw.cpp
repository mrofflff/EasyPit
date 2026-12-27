#include "damage_draw.h"
#include "button_widget.h"

#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#ifndef PITMOD_PREVIEW  // tools/preview.cpp draws with its own ImGui, without ReShade
#include <reshade.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>

namespace
{
    using namespace pitmod::damage_draw;
    namespace bw = pitmod::button_widget;

    ImU32 col(float r, float g, float b, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); }

    void text_centred(ImDrawList *dl, ImVec2 c, ImU32 ink, const char *text)
    {
        const ImVec2 size = ImGui::CalcTextSize(text, nullptr, false, -1.0f);
        dl->AddText(ImVec2(c.x - size.x * 0.5f, c.y - size.y * 0.5f), ink, text, nullptr);
    }

    // Green (0) over yellow (half) to red (1); grey when there is no number.
    ImU32 fill(float damage, bool hover)
    {
        if (damage < 0)
            return hover ? col(0.28f, 0.30f, 0.34f, 0.95f) : col(0.16f, 0.17f, 0.19f, 0.95f);
        const float d = std::clamp(damage, 0.0f, 1.0f), more = hover ? 0.08f : 0.0f;
        const float r = d < 0.5f ? 0.10f + d * 1.00f : 0.60f, g = d < 0.5f ? 0.38f + d * 0.10f : 0.43f - (d - 0.5f) * 0.70f;
        return col(r + more, g + more, 0.10f + more, 0.95f);
    }

    bool click(int part, int piece, ImVec2 a, ImVec2 b, bool *hover)
    {
        ImGui::PushID(part * 8 + piece);
        ImGui::SetCursorScreenPos(a);
        const bool hit = ImGui::InvisibleButton("part", ImVec2(b.x - a.x, b.y - a.y), 0);
        *hover = ImGui::IsItemHovered(0) || *hover;
        ImGui::PopID();
        return hit;
    }

    // Title, damage and setting in a box.
    void words(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *title, const Part &p, bool on)
    {
        const float fs = ImGui::GetFontSize(), h = b.y - a.y, x = (a.x + b.x) * 0.5f;
        const bool free = p.setting.empty();
        char number[16] = "-";
        if (p.damage >= 0)
            std::snprintf(number, sizeof(number), "%.0f%%", p.damage * 100.0f);
        dl->PushClipRect(a, b, true);
        if (h < fs * 3.0f)              // a small box: one line
        {
            text_centred(dl, ImVec2(x, a.y + h * 0.5f), col(1.0f, 1.0f, 1.0f, 0.45f), (std::string(title) + "  " + number).c_str());
            dl->PopClipRect();
            return;
        }
        text_centred(dl, ImVec2(x, a.y + h * 0.5f - fs * 1.2f), col(1.0f, 1.0f, 1.0f, free ? 0.45f : 0.75f), title);
        text_centred(dl, ImVec2(x, a.y + h * 0.5f), col(1.0f, 1.0f, 1.0f, free ? 0.45f : 1.0f), number);
        text_centred(dl, ImVec2(x, a.y + h * 0.5f + fs * 1.2f), col(1.0f, 1.0f, 1.0f, free || !on ? 0.40f : 0.85f), free ? "game decides" : p.setting.c_str());
        dl->PopClipRect();
    }

    void edge(ImDrawList *dl, ImVec2 a, ImVec2 b, float round, bool selected, bool hover)
    {
        dl->AddRect(a, b, selected ? col(0.95f, 0.45f, 0.10f, 1.0f) : col(1.0f, 1.0f, 1.0f, hover ? 0.45f : 0.12f), round, 0, selected ? 2.5f : 1.0f);
    }

    // A car from the side with a wrench over it, in a button_widget box.
    void car_and_wrench(ImDrawList *dl, ImVec2 at, float s, ImU32 ink, bool crossed)
    {
        const float line = 2.0f * s;
        const auto stroke = [&](std::initializer_list<ImVec2> points) {
            ImVec2 p[12];
            int n = 0;
            for (const ImVec2 &q : points)
                p[n++] = ImVec2(at.x + (45.0f + q.x * 0.55f) * s, at.y + (28.0f + q.y * 0.55f) * s);
            dl->AddPolyline(p, n, ink, 0, line);
            for (int i = 0; i < n; ++i)                                 // round joins and ends
                dl->AddCircleFilled(p[i], line * 0.5f, ink, 0);
        };
        stroke({{-25, 10}, {-34, 10}, {-34, -2}, {-20, -5}, {-11, -17}, {11, -17}, {21, -5}, {34, -1}, {34, 10}, {27, 10}});
        stroke({{-11, 10}, {13, 10}});
        for (const float x : {-18.0f, 20.0f})
            dl->AddCircle(ImVec2(at.x + (45.0f + x * 0.55f) * s, at.y + (28.0f + 5.5f) * s), 6.5f * 0.55f * s, ink, 0, line);

        // The wrench lies flat, its open jaw at the right.
        ImVec2 w[40];
        int n = 0;
        const auto add = [&](float x, float y) { w[n++] = ImVec2(at.x + (45.0f + x * 0.33f) * s, at.y + (11.0f + y * 0.33f) * s); };
        const auto arc = [&](float cx, float cy, float r, float from, float to) {
            for (int i = 0; i <= 10; ++i)
            {
                const float v = from + (to - from) * static_cast<float>(i) / 10.0f;
                add(cx + r * std::cos(v), cy + r * std::sin(v));
            }
        };
        arc(16.56f, -0.90f, 11.0f, -2.857f, -0.828f);                   // (6,-4) over the top to (24,-9)
        add(15, -4);
        add(15, 4);
        arc(16.56f, 0.90f, 11.0f, 0.828f, 2.857f);                      // (24,9) under it to (6,4)
        arc(-22, 0, 4.0f, 1.5708f, 4.7124f);                            // the round end of the handle
        dl->AddConcavePolyFilled(w, n, ink);

        if (!crossed)
            return;
        const ImVec2 from(at.x + 25.5f * s, at.y + 39.5f * s), to(at.x + 64.5f * s, at.y + 9.0f * s);
        dl->AddLine(from, to, bw::kPanel, 5.0f * s);
        dl->AddLine(from, to, ink, line);
        dl->AddCircleFilled(from, line * 0.5f, ink, 0);
        dl->AddCircleFilled(to, line * 0.5f, ink, 0);
    }
}

const char *pitmod::damage_draw::name(int part)
{
    static constexpr const char *names[kParts] = {"Aero (front + rear)", "Suspension FL", "Suspension FR", "Suspension RL", "Suspension RR", "Engine",
        "Brake FL", "Brake FR", "Brake RL", "Brake RR"};
    return part >= 0 && part < kParts ? names[part] : "";
}

int pitmod::damage_draw::draw(const View &view)
{
    int pick = -1;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float fs = ImGui::GetFontSize(), pad = fs * 0.9f, gap = fs * 0.6f, round = fs * 0.45f;
    const float cw = fs * 10.5f, bw = fs * 11.0f, wing = fs * 4.4f, sh = fs * 4.4f, br = fs * 1.8f;
    const float row = sh + fs * 0.25f + br, middle = 2.0f * row + 2.0f * fs;        // suspension with its brake under it, twice
    const float w = 2.0f * cw + bw + 2.0f * gap, h = 2.0f * wing + 2.0f * gap + middle;
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), size(w + 2.0f * pad, h + 2.0f * pad + fs * 1.5f), p1(p0.x + size.x, p0.y + size.y);
    dl->AddRectFilled(p0, p1, col(0.06f, 0.065f, 0.075f, 0.95f), fs * 0.7f, 0);
    dl->AddRect(p0, p1, col(1.0f, 1.0f, 1.0f, 0.10f), fs * 0.7f, 0, 1.0f);
    dl->AddRectFilled(ImVec2(p0.x, p0.y + fs * 0.7f), ImVec2(p0.x + 3.0f, p1.y - fs * 0.7f), col(0.95f, 0.45f, 0.10f, 1.0f), 0.0f, 0);
    dl->AddText(ImVec2(p0.x + pad, p0.y + pad * 0.7f), col(1.0f, 1.0f, 1.0f, 0.95f), "YOUR CAR", nullptr);
    const char *hint = "front is up, click a part";
    dl->AddText(ImVec2(p1.x - pad - ImGui::CalcTextSize(hint, nullptr, false, -1.0f).x, p0.y + pad * 0.7f), col(1.0f, 1.0f, 1.0f, 0.40f), hint, nullptr);
    const float x0 = p0.x + pad, y0 = p0.y + pad + fs * 1.5f;

    // Engine first: it lies on the body, so it has to get its clicks before the aero does.
    const float bx = x0 + cw + gap, my = y0 + wing + gap;
    const ImVec2 ea(bx + fs * 0.7f, my + row + fs * 1.2f), eb(bx + bw - fs * 0.7f, ea.y + fs * 4.4f);
    bool engine_hover = false;
    if (click(kEngine, 0, ea, eb, &engine_hover))
        pick = kEngine;

    // Aero: front wing, body and rear wing, one part.
    const ImVec2 fa(x0, y0), fb(x0 + w, y0 + wing), ra(x0, y0 + h - wing), rb(x0 + w, y0 + h), ba(bx, fb.y), bb(bx + bw, ra.y);
    bool aero_hover = false;
    bool aero_hit = click(kAero, 0, fa, fb, &aero_hover);
    aero_hit = click(kAero, 1, ra, rb, &aero_hover) || aero_hit;
    aero_hit = (click(kAero, 2, ba, bb, &aero_hover) && !engine_hover) || aero_hit;
    if (aero_hit && pick < 0)
        pick = kAero;
    aero_hover = aero_hover && !engine_hover;
    const ImU32 aero = fill(view.part[kAero].damage, aero_hover);
    const ImVec2 outline[12] = {fa, {fb.x, fa.y}, fb, {bb.x, fb.y}, {bb.x, ra.y}, {rb.x, ra.y}, rb, {ra.x, rb.y}, ra, {ba.x, ra.y}, {ba.x, fb.y}, {fa.x, fb.y}};
    dl->AddRectFilled(fa, fb, aero, 0.0f, 0);
    dl->AddRectFilled(ra, rb, aero, 0.0f, 0);
    dl->AddRectFilled(ba, bb, aero, 0.0f, 0);
    const bool aero_on = view.selected == kAero;
    for (int i = 0; i < 12; ++i)
        dl->AddLine(outline[i], outline[(i + 1) % 12], aero_on ? col(0.95f, 0.45f, 0.10f, 1.0f) : col(1.0f, 1.0f, 1.0f, aero_hover ? 0.45f : 0.12f), aero_on ? 2.5f : 1.0f);
    words(dl, fa, fb, name(kAero), view.part[kAero], view.on);
    text_centred(dl, ImVec2((ra.x + rb.x) * 0.5f, (ra.y + rb.y) * 0.5f), col(1.0f, 1.0f, 1.0f, 0.55f), "rear wing: same part as the front");

    dl->AddRectFilled(ea, eb, col(0.13f, 0.14f, 0.16f, 0.95f), round, 0);
    edge(dl, ea, eb, round, view.selected == kEngine, engine_hover);
    words(dl, ea, eb, name(kEngine), view.part[kEngine], view.on);

    for (int i = 0; i < 4; ++i)
    {
        const float x = i % 2 == 0 ? x0 : bx + bw + gap, y = i < 2 ? my : my + middle - row;
        const ImVec2 a(x, y), b(x + cw, y + sh), c(x, b.y + fs * 0.25f), d(x + cw, c.y + br);
        bool hover = false, brake_hover = false;
        if (click(kSuspension + i, 0, a, b, &hover))
            pick = kSuspension + i;
        if (click(kBrake + i, 0, c, d, &brake_hover))
            pick = kBrake + i;
        dl->AddRectFilled(a, b, fill(view.part[kSuspension + i].damage, hover), round, 0);
        edge(dl, a, b, round, view.selected == kSuspension + i, hover);
        words(dl, a, b, name(kSuspension + i), view.part[kSuspension + i], view.on);
        dl->AddRectFilled(c, d, col(0.13f, 0.14f, 0.16f, 0.95f), round, 0);
        edge(dl, c, d, round, view.selected == kBrake + i, brake_hover);
        words(dl, c, d, name(kBrake + i), view.part[kBrake + i], view.on);
    }
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(size);
    return pick;
}

void pitmod::damage_draw::draw_box(ImDrawList *dl, ImVec2 at, float scale, float alpha, const Switch &view, double t)
{
    bw::Look look{.words = {"OFF", "ON"}, .chosen = view.on ? 1 : 0, .colour = bw::kGreyLine, .dim = true, .alpha = alpha};
    ImU32 ink = bw::kGrey;
    if (!view.works)
        look.chosen = -1;               // neither: the game decides
    else if (view.on)
    {
        ink = look.colour = view.damaged ? bw::kGreen : bw::kDarkGreen;
        look.dim = !view.damaged;
    }
    else if (view.damaged)
    {
        const bool lit = !view.alert || blink_on(t);
        ink = lit ? bw::kOrange : bw::kDarkOrange;
        look.colour = lit ? bw::kOrange : bw::kDarkOrangeLine;
        look.outline = lit ? bw::kOrange : 0;
        look.dim = !lit;
    }
    const bool crossed = view.works && !view.on;
    const int first = dl->VtxBuffer.Size;
    bw::draw(dl, at, scale, look, [&](ImDrawList *d, ImVec2 p, float s) { car_and_wrench(d, p, s, ink, crossed); });
    if (view.level >= 1.0f)
        return;
    for (int i = first; i < dl->VtxBuffer.Size; ++i)                    // fading out: all of it, not only the background
    {
        ImU32 &c = dl->VtxBuffer.Data[i].col;
        const ImU32 a = static_cast<ImU32>(static_cast<float>(c >> IM_COL32_A_SHIFT & 0xff) * std::max(view.level, 0.0f) + 0.5f);
        c = (c & ~IM_COL32_A_MASK) | a << IM_COL32_A_SHIFT;
    }
}

pitmod::layout::Rect pitmod::damage_draw::box(const Switch &view, const layout::Element &where, double t)
{
    if (!view.visible)
        return {};
    const ImGuiIO &io = ImGui::GetIO();
    const layout::Size screen{io.DisplaySize.x, io.DisplaySize.y};
    const float s1 = std::max(screen.h / 1080.0f, 0.75f);               // 1.0 at 1080p, as the tyre menu
    const float s = s1 * layout::fit_scale(where.scale, {bw::kW * s1, bw::kH * s1}, screen);
    const ImVec2 size(bw::kW * s, bw::kH * s);
    layout::Element at = where;
    if (!at.moved())
    {
        at.x = kBoxX;
        at.y = kBoxY;
    }
    const layout::Rect rect = layout::place(at, {}, {size.x, size.y}, screen);
    ImGui::SetNextWindowPos(ImVec2(rect.x, rect.y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    const bool open = ImGui::Begin("##ams2pitmod_damage", nullptr, flags);
    ImGui::PopStyleVar(1);
    if (open)
    {
        draw_box(ImGui::GetWindowDrawList(), ImVec2(rect.x, rect.y), s, where.alpha, view, t);
    }
    ImGui::End();
    return rect;
}
