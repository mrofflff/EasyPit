#include "fuel_bar_draw.h"

#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#ifndef PITMOD_PREVIEW  // tools/preview.cpp draws with its own ImGui, without ReShade
#include <reshade.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    using pitmod::FuelBar;
    using pitmod::FuelModel;

    constexpr float kFadeSeconds = 0.2f;

    FuelBar::View g_view;   // last one shown, so the panel can fade out
    float g_t = 0.0f;
    float g_fuel = -1.0f;   // smoothed for drawing: shared memory changes in steps

    ImU32 col(const ImVec4 &c, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w * a)); }
    const ImVec4 kRed(0.90f, 0.22f, 0.18f, 1.0f), kYellow(0.98f, 0.78f, 0.12f, 1.0f), kGreen(0.25f, 0.78f, 0.33f, 1.0f),
        kBlue(0.30f, 0.62f, 0.95f, 1.0f), kWhite(1.0f, 1.0f, 1.0f, 1.0f),
        kMargin(0.85f, 0.45f, 0.05f, 1.0f);   // v1.1.22: dark orange, never blinking (the blinking orange is the repair box)

    ImVec4 zone_colour(FuelModel::Zone z)
    {
        switch (z)
        {
        case FuelModel::Zone::red: return kRed;
        case FuelModel::Zone::yellow: return kYellow;
        case FuelModel::Zone::green: return kGreen;
        case FuelModel::Zone::unknown: break;
        }
        return kBlue;
    }

    void text(ImDrawList *dl, float size, ImVec2 centre, ImU32 c, const char *t)
    {
        ImFont *font = ImGui::GetFont();
        const float k = size / ImGui::GetFontSize();
        const ImVec2 ts = ImGui::CalcTextSize(t, nullptr, false, -1.0f);
        const ImVec2 p(centre.x - ts.x * k * 0.5f, centre.y - ts.y * k * 0.5f);
        dl->AddText(font, size, ImVec2(p.x + 1.0f, p.y + 1.0f), IM_COL32(0, 0, 0, (c >> IM_COL32_A_SHIFT) * 3 / 4), t, nullptr, 0.0f, nullptr);
        dl->AddText(font, size, p, c, t, nullptr, 0.0f, nullptr);
    }

    // Small signs that sit on top of the bar at a fuel amount.
    void finish_sign(ImDrawList *dl, float x, float y, float s, float a)
    {
        const float q = 4.0f * s;
        dl->AddLine(ImVec2(x, y), ImVec2(x, y - 6.0f * q), col(kWhite, a), 1.5f * s);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
            {
                const ImVec2 p(x + static_cast<float>(c) * q, y - 6.0f * q + static_cast<float>(r) * q);
                dl->AddRectFilled(p, ImVec2(p.x + q, p.y + q), (r + c) % 2 == 0 ? col(kWhite, a) : IM_COL32(20, 20, 20, static_cast<int>(255.0f * a)), 0.0f, 0);
            }
    }
    void rain_sign(ImDrawList *dl, float x, float y, float s, float a)
    {
        const ImU32 cloud = col(ImVec4(0.85f, 0.88f, 0.92f, 1.0f), a);
        const float cy = y - 17.0f * s;
        dl->AddCircleFilled(ImVec2(x - 5.0f * s, cy), 5.0f * s, cloud, 16);
        dl->AddCircleFilled(ImVec2(x + 1.0f * s, cy - 3.0f * s), 6.5f * s, cloud, 16);
        dl->AddCircleFilled(ImVec2(x + 7.0f * s, cy), 4.5f * s, cloud, 16);
        dl->AddRectFilled(ImVec2(x - 5.0f * s, cy), ImVec2(x + 7.0f * s, cy + 4.8f * s), cloud, 0.0f, 0);
        for (int i = -1; i <= 1; ++i)
        {
            const float dx = x + 1.0f * s + static_cast<float>(i) * 5.0f * s;
            dl->AddLine(ImVec2(dx + 1.5f * s, cy + 7.0f * s), ImVec2(dx - 1.0f * s, cy + 13.0f * s), col(kBlue, a), 2.0f * s);
        }
    }
    // Diagonal stripes in a box, lined up from anchor_x (the bar's left edge) so they stay put when the box grows or moves. The box is
    // snapped to whole pixels and the stripes start on whole pixels, so nothing shimmers while the fuel goes in.
    void stripes(ImDrawList *dl, ImVec2 a, ImVec2 b, float anchor_x, float spacing, float thick, ImU32 c)
    {
        a = ImVec2(std::round(a.x), std::round(a.y));
        b = ImVec2(std::round(b.x), std::round(b.y));
        spacing = std::max(2.0f, std::round(spacing));
        anchor_x = std::round(anchor_x);
        if (b.x <= a.x || b.y <= a.y)
            return;
        const float h = b.y - a.y;
        dl->PushClipRect(a, b, true);
        // The first stripe whose top end is left of the box: x + h <= a.x.
        float x = anchor_x + std::floor((a.x - h - anchor_x) / spacing) * spacing;
        for (; x < b.x; x += spacing)
            dl->AddLine(ImVec2(x, b.y), ImVec2(x + h, a.y), c, thick);
        dl->PopClipRect();
    }

    // An outline whose whole width lies inside a..b (ImGui centres the line half a pixel in from the corners).
    void inner_rect(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 c, float thick)
    {
        const float d = thick * 0.5f - 0.5f;
        if (b.x - a.x <= 2.0f * thick || b.y - a.y <= 2.0f * thick)
            return;
        dl->AddRect(ImVec2(a.x + d, a.y + d), ImVec2(b.x - d, b.y - d), c, 0.0f, 0, thick);
    }

    ImVec4 darker(const ImVec4 &c, float k) { return ImVec4(c.x * k, c.y * k, c.z * k, c.w); }

    void dashed_line(ImDrawList *dl, ImVec2 a, ImVec2 b, float dash, float gap, float thick, ImU32 c)
    {
        const float len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
        if (len <= 0.0f)
            return;
        const ImVec2 d((b.x - a.x) / len, (b.y - a.y) / len);
        for (float t = 0.0f; t < len; t += dash + gap)
        {
            const float e = std::min(len, t + dash);
            dl->AddLine(ImVec2(a.x + d.x * t, a.y + d.y * t), ImVec2(a.x + d.x * e, a.y + d.y * e), c, thick);
        }
    }

    // Text with its left edge at x, centred on y.
    void text_left(ImDrawList *dl, float size, float x, float y, ImU32 c, const char *t)
    {
        const float k = size / ImGui::GetFontSize();
        const ImVec2 ts = ImGui::CalcTextSize(t, nullptr, false, -1.0f);
        text(dl, size, ImVec2(x + ts.x * k * 0.5f, y), c, t);
    }
    float text_w(float size, const char *t) { return ImGui::CalcTextSize(t, nullptr, false, -1.0f).x * size / ImGui::GetFontSize(); }

    // v0.48.0: text centred on its real glyph bounds (the inked pixels), both ways, not on the line box: capitals sit high in the line
    // and the last letter's advance adds room on the right. From the current font's glyphs, scaled to the size; if a glyph is not known
    // (not loaded yet), centred on the line box as text() does.
    void text_ink_centred(ImDrawList *dl, float size, ImVec2 centre, ImU32 c, const char *t)
    {
        ImFontBaked *baked = ImGui::GetFontBaked();
        (void)ImGui::CalcTextSize(t, nullptr, false, -1.0f);   // loads the glyphs at the current size
        bool ok = baked != nullptr && baked->Size > 0.0f && *t != '\0';
        float x = 0.0f, x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const char *p = t; ok && *p != '\0'; ++p)
        {
            const auto ch = static_cast<unsigned char>(*p);
            if (ch >= 0x80 || ch >= static_cast<unsigned>(baked->IndexLookup.Size) || baked->IndexLookup[ch] == static_cast<ImU16>(-1) ||
                baked->IndexLookup[ch] >= static_cast<unsigned>(baked->Glyphs.Size))
            {
                ok = false;
                break;
            }
            const ImFontGlyph &g = baked->Glyphs[baked->IndexLookup[ch]];
            if (g.Visible)
            {
                x0 = std::min(x0, x + g.X0);
                x1 = std::max(x1, x + g.X1);
                y0 = std::min(y0, g.Y0);
                y1 = std::max(y1, g.Y1);
            }
            x += g.AdvanceX;
        }
        if (!ok || x1 <= x0 || y1 <= y0)
        {
            text(dl, size, centre, c, t);
            return;
        }
        const float k = size / baked->Size;
        const ImVec2 p(std::round(centre.x - (x0 + x1) * 0.5f * k), std::round(centre.y - (y0 + y1) * 0.5f * k));
        ImFont *font = ImGui::GetFont();
        dl->AddText(font, size, ImVec2(p.x + 1.0f, p.y + 1.0f), IM_COL32(0, 0, 0, (c >> IM_COL32_A_SHIFT) * 3 / 4), t, nullptr, 0.0f, nullptr);
        dl->AddText(font, size, p, c, t, nullptr, 0.0f, nullptr);
    }
}

pitmod::layout::Rect pitmod::fuel_bar_draw::draw(const FuelBar::View &view, const layout::Element &where, float bottom_px)
{
    const ImGuiIO &io = ImGui::GetIO();
    const float dt = std::clamp(io.DeltaTime, 0.0f, 0.1f);
    if (view.visible)
    {
        if (g_t <= 0.0f)
            g_fuel = view.fuel;
        g_view = view;
    }
    g_t = std::clamp(g_t + (view.visible ? dt : -dt) / kFadeSeconds, 0.0f, 1.0f);
    if (g_t <= 0.0f || g_view.capacity <= 0.0f)
        return {};
    g_fuel += (g_view.fuel - g_fuel) * std::min(1.0f, dt * 12.0f);

    const FuelBar::View &v = g_view;
    const float a = g_t;
    const layout::Size screen{io.DisplaySize.x, io.DisplaySize.y};
    const float s1 = std::max(screen.h / 1080.0f, 0.75f);
    const bool has_hint = v.hint[0] != '\0';
    const bool repairing = v.repairing;                       // v0.48.0: REPAIRING replaces FUEL STOPPED and the pit button line
    const bool stopped = v.shows_fuel_stopped();
    // The hint line: the pit button (42), or "FUEL STOPPED" / "REPAIRING" in its box with the line under it (76).
    const float hint_h1 = stopped || repairing ? 8.0f + 34.0f + 6.0f + 28.0f : has_hint ? 8.0f + 34.0f : 0.0f;
    // v1.1.9: ESTIMATE has its own row under the laps of fuel, above the signs on the bar. Only while the fuel use is an estimate.
    constexpr float kEstimateRow = 22.0f;
    const bool estimate = v.now.quality == FuelModel::Quality::estimated;
    // As high as it gets, so the pit button lines and the ESTIMATE row do not change the scale.
    const float s = s1 * layout::fit_scale(where.scale, {std::min(720.0f * s1, screen.w - 40.0f), (16 + 26 + kEstimateRow + 8 + 28 + 44 + 16 + 10 + 26 + 6 + 17 + 76 + 16) * s1}, screen);
    const float pad = 16.0f * s, bar_h = 44.0f * s, big = 26.0f * s, small_text = 17.0f * s, sign_h = 28.0f * s;
    const float marks_h = 16.0f * s;   // v0.41: "Finish" and "Back to pits" under the bar
    const float w = std::min(720.0f * s, io.DisplaySize.x - 40.0f);
    const float estimate_h = estimate ? kEstimateRow * s : 0.0f;
    const float h = pad + big + estimate_h + 8.0f * s + sign_h + bar_h + marks_h + 10.0f * s + big + 6.0f * s + small_text + hint_h1 * s + pad;
    layout::OldPlace old;
    old.bottom = bottom_px;
    const layout::Rect rect = layout::place(where, old, {w, h}, screen);
    const ImVec2 p0(rect.x, rect.y);

    ImGui::SetNextWindowPos(p0, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (!ImGui::Begin("##ams2pitmod_fuelbar", nullptr, flags))
    {
        ImGui::End();
        return rect;
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float cx = p0.x + w * 0.5f;
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), col(ImVec4(0.06f, 0.065f, 0.075f, where.alpha), a), 12.0f * s, 0);
    dl->AddRect(p0, ImVec2(p0.x + w, p0.y + h), col(ImVec4(1.0f, 1.0f, 1.0f, 0.10f), a), 12.0f * s, 0, 1.0f);

    const FuelModel::Outlook &o = v.now;
    const ImVec4 zone = zone_colour(o.zone);
    const ImVec4 grey(0.62f, 0.64f, 0.67f, 1.0f);
    float y = p0.y + pad;
    text(dl, big, ImVec2(cx, y + big * 0.5f), col(kWhite, a), v.above);
    // Top right: the pit stop time, white only, as the game's own small timer.
    const float right = p0.x + w - pad;
    if (v.stop_s >= 0.0f)
    {
        char t[24];
        std::snprintf(t, sizeof(t), "%.1f s", v.stop_s);
        text_left(dl, 13.0f * s, right - text_w(13.0f * s, "PIT STOP"), y + 6.0f * s, col(grey, a), "PIT STOP");
        text_left(dl, 20.0f * s, right - text_w(20.0f * s, t), y + 24.0f * s, col(kWhite, a), t);
    }
    // Under the laps: they are the estimate, not the pit stop time (v1.1.9; it was next to PIT STOP).
    if (estimate)
    {
        const ImVec2 b0(cx - 46.0f * s, y + big + 2.0f * s), b1(cx + 46.0f * s, y + big + 22.0f * s);
        dl->AddRect(b0, b1, col(kYellow, a), 5.0f * s, 0, 1.5f * s);
        text(dl, 14.0f * s, ImVec2((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f), col(kYellow, a), "ESTIMATE");
    }
    if (v.raining)
    {
        rain_sign(dl, p0.x + pad + 12.0f * s, y + 27.0f * s, s, a);
        text(dl, 16.0f * s, ImVec2(p0.x + pad + 62.0f * s, y + 13.0f * s), col(kWhite, a), "rain now");
    }
    y += big + estimate_h + 8.0f * s + sign_h;

    // The bar: the whole tank, with the zones behind the fill.
    const ImVec2 b0(std::round(p0.x + pad), std::round(y)), b1(std::round(p0.x + w - pad), std::round(y + bar_h));
    auto at = [&](float litres) { return b0.x + (b1.x - b0.x) * std::clamp(litres / v.capacity, 0.0f, 1.0f); };
    auto at_px = [&](float litres) { return std::round(at(litres)); };   // box edges and marker lines: whole pixels
    const float line = 1.5f * s;                                         // every thin line: the flag pole, the markers, the outlines
    const float stripe_gap = 4.0f * s, stripe_w = 1.0f * s;              // stripes 4 px apart, like a trackside LED flag panel
    dl->AddRectFilled(b0, b1, col(ImVec4(0.13f, 0.14f, 0.16f, 1.0f), a), 0.0f, 0);
    if (o.has_target)
    {
        const float x1 = at(o.red_below), x2 = at(o.green_above);
        auto zone_back = [&](float xa, float xb, const ImVec4 &c) {
            if (xb > xa)
                dl->AddRectFilled(ImVec2(xa, b0.y), ImVec2(xb, b1.y), col(ImVec4(c.x, c.y, c.z, 0.28f), a), 0.0f, 0);
        };
        zone_back(b0.x, x1, kRed);
        zone_back(x1, x2, kYellow);
        zone_back(x2, b1.x, kGreen);
    }
    const float xf = at(g_fuel);
    char litres[32];
    std::snprintf(litres, sizeof(litres), "%.0f / %.0f L", v.fuel, v.capacity);
    dl->AddRectFilled(b0, ImVec2(xf, b1.y), col(zone, a), 0.0f, 0);
    if (v.fuel > v.arrived + 0.5f)   // what was already in the tank: thin stripes in a darker shade, with a thin dark outline inside it
    {
        const ImVec2 c1(std::min(at_px(v.arrived), std::round(xf)), b1.y);
        stripes(dl, b0, c1, b0.x, stripe_gap, stripe_w, col(darker(zone, 0.62f), a));
        inner_rect(dl, b0, c1, col(darker(zone, 0.38f), a), line);
    }
    dl->AddRect(b0, b1, col(ImVec4(1.0f, 1.0f, 1.0f, 0.35f), a), 0.0f, 0, 1.0f);
    // v1.1.21: the safety margin, right after the flag. v1.1.22: dim dark orange with a solid line at its end (drawn after the white box):
    // after a clean lap it is only 2%, about 3 px, and in white it could not be seen next to the box.
    if (v.flag_at >= 0.0f && v.flag_at < v.capacity && v.finish_box_from > v.flag_at)
    {
        const ImVec2 f0(at_px(v.flag_at), b0.y), f1(at_px(v.finish_box_from), b1.y);
        dl->AddRectFilled(f0, f1, col(ImVec4(kMargin.x, kMargin.y, kMargin.z, 0.60f), a), 0.0f, 0);
    }
    // From there to "Back to pits" (cooldown_laps more), where the fuel stops by itself. Inside the bar, thin white stripes.
    if (v.finish_box_from >= 0.0f && v.finish_box_from < v.capacity && v.finish_box_to > v.finish_box_from)
    {
        const ImVec2 f0(at_px(v.finish_box_from), b0.y), f1(at_px(v.finish_box_to), b1.y);
        stripes(dl, f0, f1, b0.x, stripe_gap, stripe_w, col(ImVec4(1.0f, 1.0f, 1.0f, 0.70f), a));
        inner_rect(dl, f0, f1, col(kWhite, a), line);
    }
    if (v.flag_at >= 0.0f && v.flag_at < v.capacity && v.finish_box_from > v.flag_at)
    {
        const float x = at_px(v.finish_box_from);
        dl->AddRectFilled(ImVec2(x - std::max(3.0f, std::round(3.5f * s)), b0.y), ImVec2(x, b1.y), col(kMargin, a), 0.0f, 0);
    }
    // Short fuel: the least for this stop, a dotted line down to its "Min" under the bar.
    const bool min_line = v.short_from > 0.0f && v.short_from < v.capacity;
    if (min_line)
        dashed_line(dl, ImVec2(at_px(v.short_from), b0.y), ImVec2(at_px(v.short_from), b1.y + 5.0f * s), 4.0f * s, 3.0f * s, 2.0f * s, col(kWhite, a));
    text(dl, 20.0f * s, ImVec2(cx, (b0.y + b1.y) * 0.5f), col(kWhite, a), litres);

    // The ruler: minutes of driving from the pit exit, 0 at the empty end. The flag and the cloud at their minute, with its number.
    const float num = 16.0f * s, num_y = b0.y - 19.0f * s;
    if (v.per_minute > 0.0f)
    {
        Ruler::Input in;
        in.x0 = b0.x;
        in.x1 = b1.x;
        in.minutes = v.capacity / v.per_minute;
        in.char_w = text_w(num, "0");
        in.sym_char_w = in.char_w;
        in.flag_w = 16.0f * s;
        in.rain_w = 14.0f * s;
        in.gap = 3.0f * s;
        in.min_tick_px = 6.0f * s;
        in.label_gap = 8.0f * s;
        const float flag_l = v.flag_at;
        const float rain_l = v.rain_minutes >= 0.0f ? v.rain_minutes * v.per_minute : -1.0f;
        if (flag_l >= 0.0f && flag_l <= v.capacity)
        {
            in.flag_x = at_px(flag_l);
            in.flag_min = v.clock_minutes >= 0.0f ? -1 : static_cast<int>(std::floor(v.finish_minutes));   // v0.49.4: no minute number on a clock ruler
        }
        char beyond[32] = "";
        if (flag_l > v.capacity)
        {
            in.finish_beyond = v.finish_minutes;
            if (v.clock_minutes >= 0.0f)
                std::snprintf(beyond, sizeof(beyond), "finish >");   // v0.49.4: a clock ruler has no minutes-to-go
            else
                std::snprintf(beyond, sizeof(beyond), "finish %d >", static_cast<int>(std::floor(v.finish_minutes)));
            in.beyond_w = text_w(num, beyond);
        }
        if (rain_l >= 0.0f && rain_l <= v.capacity)
        {
            in.rain_x = at_px(rain_l);
            in.rain_min = v.clock_minutes >= 0.0f ? static_cast<int>(std::floor(v.clock_minutes - v.rain_minutes)) : static_cast<int>(std::floor(v.rain_minutes));   // v0.49.4: the race clock at the rain
        }
        // v0.45: the race clock's 0:00 on the ruler; the minute ticks end there, the last lap runs on to the flag.
        const float lap_size = 13.0f * s;
        const float clock_l = v.clock_minutes >= 0.0f ? v.clock_minutes * v.per_minute : -1.0f;
        if (clock_l >= 0.0f && clock_l <= v.capacity)
        {
            in.clock_x = at_px(clock_l);
            in.clock_w = text_w(num, "0:00");
            in.section_w = v.last_lap[0] != '\0' ? text_w(lap_size, v.last_lap) : 0.0f;
            in.ticks_to = in.clock_x;
        }
        else if (in.flag_x >= 0.0f)
            in.ticks_to = in.flag_x;   // a lap race: minutes up to the flag, nothing over the white box
        in.clock_at = v.clock_minutes;   // v0.49.4: a timed race: the numbers are the race clock
        // v0.49.5: and the race clock itself, live to the second, at the start of the bar (now).
        char now_clock[16] = "";
        if (v.clock_minutes >= 0.0f)
        {
            const int sec = static_cast<int>(v.clock_minutes * 60.0f);
            std::snprintf(now_clock, sizeof(now_clock), "%d:%02d", sec / 60, sec % 60);
            in.now_w = text_w(num, now_clock);
        }
        const Ruler r = Ruler::make(in);
        if (now_clock[0] != '\0')
            text_left(dl, num, b0.x, num_y, col(kWhite, a), now_clock);
        for (const Ruler::Tick &t : r.ticks)
        {
            const float len = (t.big ? 8.0f : 4.0f) * s;
            dl->AddLine(ImVec2(t.x, b0.y), ImVec2(t.x, b0.y - len), col(ImVec4(1.0f, 1.0f, 1.0f, t.big ? 0.85f : 0.50f), a), 2.0f * s);
        }
        char n[16];
        for (const Ruler::Label &l : r.labels)
            if (!l.hidden)
            {
                std::snprintf(n, sizeof(n), "%d", l.minute);
                text(dl, num, ImVec2((l.x0 + l.x1) * 0.5f, num_y), col(grey, a), n);
            }
        if (in.clock_x >= 0.0f)
        {
            // A taller tick at 0:00, then a dashed line along the top of the bar to the flag: the lap(s) still to drive after the clock.
            const float end = in.flag_x >= 0.0f ? in.flag_x : b1.x;
            dl->AddLine(ImVec2(in.clock_x, b0.y), ImVec2(in.clock_x, b0.y - 10.0f * s), col(kWhite, a), 2.0f * s);
            dashed_line(dl, ImVec2(in.clock_x, b0.y - 5.0f * s), ImVec2(end, b0.y - 5.0f * s), 4.0f * s, 3.0f * s, 2.0f * s, col(kWhite, a * 0.9f));
            if (r.clock.x0 >= 0.0f)
                text_left(dl, num, r.clock.x0, num_y, col(kWhite, a), "0:00");
            if (r.section.x0 >= 0.0f)
                text_left(dl, lap_size, r.section.x0, num_y, col(grey, a), v.last_lap);
        }
        if (in.rain_x >= 0.0f)
        {
            dl->AddLine(ImVec2(in.rain_x, b0.y - 3.0f * s), ImVec2(in.rain_x, b1.y), col(kWhite, a * 0.9f), line);
            rain_sign(dl, in.rain_x, b0.y - 2.0f * s, s, a);
            if (in.rain_min >= 0)
            {
                std::snprintf(n, sizeof(n), "%d", in.rain_min);
                text_left(dl, num, r.rain.x0, num_y, col(kBlue, a), n);
            }
        }
        if (in.flag_x >= 0.0f)
        {
            dl->AddLine(ImVec2(in.flag_x, b0.y - 3.0f * s), ImVec2(in.flag_x, b1.y), col(kWhite, a * 0.9f), line);
            finish_sign(dl, in.flag_x, b0.y - 3.0f * s, s, a);
            if (in.flag_min >= 0)
            {
                std::snprintf(n, sizeof(n), "%d", in.flag_min);
                text_left(dl, num, r.flag.x0, num_y, col(kWhite, a), n);
            }
        }
        if (beyond[0] != '\0')
            text_left(dl, num, r.beyond.x0, num_y, col(kWhite, a), beyond);
    }
    // v0.41: under the bar, "Finish" left of the flag's line and "Back to pits" right of the white box's end, each with a short tick.
    {
        const float lsize = 13.0f * s, gap = 3.0f * s, ly = b1.y + 3.0f * s + lsize * 0.5f;
        float f0 = -1.0f, f1 = -1.0f, e0 = -1.0f, e1 = -1.0f;
        if (v.flag_at >= 0.0f && v.flag_at <= v.capacity)
        {
            const float fx = at_px(v.flag_at), tw = text_w(lsize, "Finish");
            f0 = fx - gap - tw >= b0.x ? fx - gap - tw : fx + gap;
            f1 = f0 + tw;
            dl->AddLine(ImVec2(fx, b1.y), ImVec2(fx, b1.y + 5.0f * s), col(kWhite, a * 0.9f), line);
            text_left(dl, lsize, f0, ly, col(kWhite, a), "Finish");
        }
        if (v.finish_box_from >= 0.0f && v.finish_box_to > v.finish_box_from && v.finish_box_to <= v.capacity)
        {
            const float ex = at_px(v.finish_box_to), tw = text_w(lsize, "Back to pits");
            const float x0 = ex + gap + tw <= b1.x ? ex + gap : ex - gap - tw;
            if (!pitmod::Ruler::touch(x0, x0 + tw, f0, f1, gap))
            {
                dl->AddLine(ImVec2(ex, b1.y), ImVec2(ex, b1.y + 5.0f * s), col(kWhite, a * 0.9f), line);
                text_left(dl, lsize, x0, ly, col(kWhite, a), "Back to pits");
                e0 = x0;
                e1 = x0 + tw;
            }
        }
        if (min_line)   // right of its line, or left of it if something is there
        {
            const float mx = at_px(v.short_from), tw = text_w(lsize, "Min");
            for (const float x0 : {mx + gap, mx - gap - tw})
                if (x0 >= b0.x && x0 + tw <= b1.x && !pitmod::Ruler::touch(x0, x0 + tw, f0, f1, gap) && !pitmod::Ruler::touch(x0, x0 + tw, e0, e1, gap))
                {
                    text_left(dl, lsize, x0, ly, col(kWhite, a), "Min");
                    break;
                }
        }
    }
    // The fuel now: the only thing that sticks out of the bar.
    dl->AddLine(ImVec2(xf, b0.y - 2.0f * s), ImVec2(xf, b1.y + 2.0f * s), col(kWhite, a), 2.0f * s);

    y = b1.y + marks_h + 10.0f * s;
    text(dl, big, ImVec2(cx, y + big * 0.5f), col(o.has_target ? zone : kWhite, a), v.below);
    y += big + 6.0f * s;
    if (v.no_estimate)
    {
        // A race and no fuel use known yet: blinks twice a second, never quite gone, like "FUEL STOPPED".
        const float on = std::fmod(static_cast<float>(ImGui::GetTime()), 0.5f) < 0.3f ? 1.0f : 0.25f;
        text(dl, 20.0f * s, ImVec2(cx, y + small_text * 0.5f), col(kYellow, a * on), v.note);
    }
    else
        text(dl, small_text, ImVec2(cx, y + small_text * 0.5f), col(o.has_target ? zone : ImVec4(0.75f, 0.75f, 0.75f, 1.0f), a), v.note);
    y += small_text + 8.0f * s;
    const ImVec4 bright_red(1.0f, 0.30f, 0.25f, 1.0f);
    if (repairing)
    {
        // v0.48.0: the box exactly like FUEL STOPPED's (same size, rounding, line and font) in the Medium tyre's yellow, the text centred
        // on its own letters. Steady; after a press of the pit button only the outline blinks, 2.5 times a second; the text stays.
        const ImVec4 medium_yellow(1.00f, 0.82f, 0.10f, 1.0f);     // tyre_menu_draw.cpp, MenuOption::medium
        const ImVec2 mid(cx, y + 17.0f * s);
        const float half = text_w(24.0f * s, "FUEL STOPPED") * 0.5f + 16.0f * s;
        if (!v.repair_blink || repair_outline_on(ImGui::GetTime()))
            dl->AddRect(ImVec2(mid.x - half, mid.y - 17.0f * s), ImVec2(mid.x + half, mid.y + 17.0f * s), col(medium_yellow, a), 6.0f * s, 0, 3.0f * s);
        text_ink_centred(dl, 24.0f * s, mid, col(medium_yellow, a), "REPAIRING");
        if (v.repair_detail[0] != '\0')
            text(dl, big, ImVec2(cx, y + 34.0f * s + 6.0f * s + 14.0f * s), col(kWhite, a), v.repair_detail);
    }
    else if (stopped)
    {
        // Blinks twice a second, never quite gone, so it can be read at any moment.
        const float on = std::fmod(static_cast<float>(ImGui::GetTime()), 0.5f) < 0.3f ? 1.0f : 0.25f;
        const ImVec2 mid(cx, y + 17.0f * s);
        const float half = text_w(24.0f * s, "FUEL STOPPED") * 0.5f + 16.0f * s;
        dl->AddRect(ImVec2(mid.x - half, mid.y - 17.0f * s), ImVec2(mid.x + half, mid.y + 17.0f * s), col(bright_red, a * on), 6.0f * s, 0, 3.0f * s);
        text(dl, 24.0f * s, mid, col(bright_red, a * on), "FUEL STOPPED");
        if (v.stopped_detail[0] != '\0')
            text(dl, big, ImVec2(cx, y + 34.0f * s + 6.0f * s + 14.0f * s), col(kWhite, a), v.stopped_detail);
    }
    else if (has_hint)
    {
        // Same height in both states, so the bar does not jump. Red outline and red text = a press works now.
        const ImVec2 mid(cx, y + 17.0f * s);
        if (v.hint_ready)
        {
            const float half = text_w(24.0f * s, v.hint) * 0.5f + 16.0f * s;
            dl->AddRect(ImVec2(mid.x - half, mid.y - 17.0f * s), ImVec2(mid.x + half, mid.y + 17.0f * s), col(bright_red, a), 6.0f * s, 0, 3.0f * s);
        }
        text(dl, (v.hint_ready ? 24.0f : 20.0f) * s, mid, col(v.hint_ready ? bright_red : kWhite, a), v.hint);
    }
    ImGui::End();
    return rect;
}
