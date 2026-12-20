#include "tyre_menu_draw.h"

#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#ifndef PITMOD_PREVIEW  // tools/preview.cpp draws with its own ImGui, without ReShade
#include <reshade.hpp>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace
{
    using pitmod::Compound;
    using pitmod::DPadDir;
    using pitmod::MenuOption;
    using pitmod::MenuState;
    using pitmod::TyreLayout;
    using pitmod::TyreMenu;

    constexpr float kSlideSeconds = 0.2f;
    constexpr float kRightMargin = 24.0f;

    // What was on screen last, so the panel can slide out after the menu closed.
    struct View
    {
        MenuState state = MenuState::main;
        MenuOption highlight = MenuOption::none;
        Compound confirmed = Compound::medium;
        TyreMenu menu;   // copy for option_at / option_available
    };
    View g_view;
    float g_t = 0.0f;   // 0 = hidden, 1 = fully in

    // A tyre was picked (v0.46.3): its box fills with the tyre's colour for kFillSeconds, then a circle in the box's normal grey grows
    // from the middle, inside the box, until the box is grey again (kWipeSeconds, ease-out); then the message.
    constexpr float kFillSeconds = 0.25f;
    constexpr float kWipeSeconds = 0.55f;
    constexpr float kFlashSeconds = kFillSeconds + kWipeSeconds;
    struct Flash
    {
        float t = kFlashSeconds;   // seconds since the pick; kFlashSeconds = no flash
        View view;                 // the menu as it was when the tyre was picked
        uint64_t seen = 0;         // the last pick seen (confirmed_at + 1), 0 = none
    };
    Flash g_flash;
    MenuOption g_fill = MenuOption::none;   // the box drawn filled, while it flashes

    float ease_out_cubic(float t)
    {
        const float u = 1.0f - t;
        return 1.0f - u * u * u;
    }

    ImU32 col(float r, float g, float b, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); }

    ImVec4 option_colour(MenuOption o)
    {
        switch (o)
        {
        case MenuOption::soft: return ImVec4(0.93f, 0.20f, 0.20f, 1.0f);
        case MenuOption::medium: return ImVec4(1.00f, 0.82f, 0.10f, 1.0f);
        case MenuOption::hard: return ImVec4(0.95f, 0.95f, 0.95f, 1.0f);
        case MenuOption::inter: return ImVec4(0.25f, 0.80f, 0.30f, 1.0f);
        case MenuOption::wet: return ImVec4(0.20f, 0.55f, 1.00f, 1.0f);
        case MenuOption::extreme: return ImVec4(0.66f, 0.36f, 0.95f, 1.0f);
        case MenuOption::wet_entry: return ImVec4(0.20f, 0.55f, 1.00f, 1.0f);   // the Wet tyre's blue
        case MenuOption::fuel_finish: case MenuOption::set_amount: return ImVec4(0.25f, 0.80f, 0.30f, 1.0f);
        case MenuOption::fuel_rain: return ImVec4(0.30f, 0.65f, 1.00f, 1.0f);
        case MenuOption::fuel_own: return ImVec4(1.00f, 0.82f, 0.10f, 1.0f);
        default: return ImVec4(0.70f, 0.70f, 0.70f, 1.0f);
        }
    }

    const char *box_label(MenuOption o)
    {
        switch (o)
        {
        case MenuOption::wet_entry: return "Wet tyres >";
        case MenuOption::back: return "< Back";
        case MenuOption::fuel_own: return "Own amount";
        case MenuOption::fuel_finish: return "Finish";      // these two without litres: not possible now
        case MenuOption::fuel_rain: return "No rain";
        case MenuOption::more: return "+5 L";
        case MenuOption::less: return "-5 L";
        default: return pitmod::menu_option_name(o);
        }
    }

    float g_text = 1.0f;   // size of the text, 1 = as big as ReShade's own

    ImVec2 text_size(const char *text)
    {
        const ImVec2 sz = ImGui::CalcTextSize(text, nullptr, false, -1.0f);
        return ImVec2(sz.x * g_text, sz.y * g_text);
    }
    void add_text(ImDrawList *dl, ImVec2 at, ImU32 c, const char *text)
    {
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * g_text, at, c, text, nullptr, 0.0f, nullptr);
    }
    void text_centred(ImDrawList *dl, ImVec2 centre, ImU32 c, const char *text)
    {
        const ImVec2 sz = text_size(text);
        add_text(dl, ImVec2(centre.x - sz.x * 0.5f, centre.y - sz.y * 0.5f), c, text);
    }

    // Small arrow on the outer edge of a box, pointing in the D-pad direction.
    void arrow(ImDrawList *dl, ImVec2 a, ImVec2 b, DPadDir d, float s, ImU32 c)
    {
        const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        const float k = 4.0f * s, in = 4.0f * s;
        switch (d)
        {
        case DPadDir::up: dl->AddTriangleFilled(ImVec2(m.x, a.y + in - k * 0.2f), ImVec2(m.x - k, a.y + in + k), ImVec2(m.x + k, a.y + in + k), c); break;
        case DPadDir::down: dl->AddTriangleFilled(ImVec2(m.x, b.y - in + k * 0.2f), ImVec2(m.x + k, b.y - in - k), ImVec2(m.x - k, b.y - in - k), c); break;
        case DPadDir::left: dl->AddTriangleFilled(ImVec2(a.x + in - k * 0.2f, m.y), ImVec2(a.x + in + k, m.y + k), ImVec2(a.x + in + k, m.y - k), c); break;
        case DPadDir::right: dl->AddTriangleFilled(ImVec2(b.x - in + k * 0.2f, m.y), ImVec2(b.x - in - k, m.y - k), ImVec2(b.x - in - k, m.y + k), c); break;
        }
    }

    // The rounded box a-b (corner radius r) in colour c, except inside a circle of radius `radius` round its middle. Each point of the
    // box's edge is paired with the same point pulled in to the circle (both shapes are convex round the middle), and the band between
    // them is filled. Raw triangles, without ImGui's anti-aliased fringe, so the pieces join without seams; the box's outline is drawn
    // over the outer edge.
    void colour_outside_circle(ImDrawList *dl, ImVec2 a, ImVec2 b, float r, float radius, ImU32 c)
    {
        constexpr int kArc = 8, kEdge = 16, kN = 4 * (kArc + kEdge);
        r = std::min(r, std::min(b.x - a.x, b.y - a.y) * 0.5f);
        const ImVec2 corner[4] = {ImVec2(b.x - r, a.y + r), ImVec2(b.x - r, b.y - r), ImVec2(a.x + r, b.y - r), ImVec2(a.x + r, a.y + r)};
        ImVec2 edge[kN];
        int n = 0;
        for (int k = 0; k < 4; ++k)
        {
            const float start = -1.5707963f + 1.5707963f * static_cast<float>(k);   // top right corner first, clockwise (y down)
            for (int i = 0; i < kArc; ++i)
            {
                const float t = start + 1.5707963f * static_cast<float>(i) / kArc;
                edge[n++] = ImVec2(corner[k].x + std::cos(t) * r, corner[k].y + std::sin(t) * r);
            }
            const float t = start + 1.5707963f;
            const ImVec2 from(corner[k].x + std::cos(t) * r, corner[k].y + std::sin(t) * r);
            const ImVec2 &next = corner[(k + 1) % 4];
            const float t2 = start + 1.5707963f;   // the next corner's arc starts at the same angle
            const ImVec2 to(next.x + std::cos(t2) * r, next.y + std::sin(t2) * r);
            for (int i = 0; i < kEdge; ++i)
            {
                const float f = static_cast<float>(i) / kEdge;
                edge[n++] = ImVec2(from.x + (to.x - from.x) * f, from.y + (to.y - from.y) * f);
            }
        }
        const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        dl->PrimReserve(kN * 6, kN * 2);
        const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
        for (int i = 0; i < kN; ++i)
        {
            const ImVec2 p = edge[i];
            const float dx = p.x - m.x, dy = p.y - m.y, dist = std::sqrt(dx * dx + dy * dy);
            const float k = dist > radius && dist > 0.0f ? radius / dist : 1.0f;
            dl->PrimWriteVtx(p, uv, c);
            dl->PrimWriteVtx(ImVec2(m.x + dx * k, m.y + dy * k), uv, c);
        }
        for (int i = 0; i < kN; ++i)
        {
            const ImDrawIdx o0 = static_cast<ImDrawIdx>(base + 2 * i), i0 = static_cast<ImDrawIdx>(o0 + 1);
            const ImDrawIdx o1 = static_cast<ImDrawIdx>(base + 2 * ((i + 1) % kN)), i1 = static_cast<ImDrawIdx>(o1 + 1);
            dl->PrimWriteIdx(o0); dl->PrimWriteIdx(o1); dl->PrimWriteIdx(i1);
            dl->PrimWriteIdx(o0); dl->PrimWriteIdx(i1); dl->PrimWriteIdx(i0);
        }
    }

    void option_box(ImDrawList *dl, ImVec2 a, ImVec2 b, MenuOption o, int dir, float s, float alpha)
    {
        const DPadDir d = static_cast<DPadDir>(std::max(dir, 0));
        if (o == MenuOption::none)
            return;
        const bool avail = g_view.menu.option_available(o);
        const bool amount = g_view.state == MenuState::fuel_amount;
        const bool hl = avail && g_view.highlight == o;
        const ImVec4 c = option_colour(o);
        const float r = 6.0f * s;
        const bool filled = g_fill != MenuOption::none && g_fill == o;

        // While it is picked: 0 = the box all in the tyre's colour, 1 = wiped back to grey.
        const float wiped = filled ? ease_out_cubic(std::clamp((g_flash.t - kFillSeconds) / kWipeSeconds, 0.0f, 1.0f)) : 0.0f;
        if (filled)
        {
            // The box in its normal grey, and the tyre's colour on it outside a grey circle that grows from the middle.
            dl->AddRectFilled(a, b, col(0.16f, 0.17f, 0.19f, 0.90f * alpha), r, 0);
            colour_outside_circle(dl, a, b, r, std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)) * 0.5f * wiped,
                col(c.x, c.y, c.z, alpha));
            dl->AddRect(a, b, col(1.0f, 1.0f, 1.0f, 0.12f * alpha), r, 0, 1.0f);
            dl->AddRect(a, b, col(c.x, c.y, c.z, (1.0f - wiped) * alpha), r, 0, 2.5f * s);
        }
        else
        {
            dl->AddRectFilled(a, b, hl ? col(0.28f, 0.30f, 0.34f, 0.95f * alpha) : col(0.16f, 0.17f, 0.19f, 0.90f * alpha), r, 0);
            if (hl)
                dl->AddRect(a, b, col(c.x, c.y, c.z, alpha), r, 0, 2.5f * s);   // the highlight in the tyre's own colour
            else
                dl->AddRect(a, b, col(1.0f, 1.0f, 1.0f, (avail ? 0.12f : 0.05f) * alpha), r, 0, 1.0f);
        }

        const float text_a = (avail ? (hl ? 1.0f : 0.85f) : 0.28f) * alpha;
        // White on the coloured box, with a dark shadow so it reads on Hard and Medium too; the shadow goes with the colour.
        const ImU32 ink = filled ? col(1.0f, 1.0f, 1.0f, alpha) : col(1.0f, 1.0f, 1.0f, text_a);
        const ImU32 shadow = col(0.0f, 0.0f, 0.0f, 0.75f * (1.0f - wiped) * alpha);
        const auto label_at = [&](ImVec2 at, const char *t) {
            if (filled)
                add_text(dl, ImVec2(at.x + 1.0f, at.y + 1.0f), shadow, t);
            add_text(dl, at, ink, t);
        };
        char with_litres[32];
        const char *label = box_label(o);
        const TyreMenu::FuelOptions &f = g_view.menu.fuel_options();
        if (avail && (o == MenuOption::fuel_finish || o == MenuOption::fuel_rain))
        {
            std::snprintf(with_litres, sizeof(with_litres), "%s %d L", o == MenuOption::fuel_rain ? "Rain" : "Finish", o == MenuOption::fuel_rain ? f.rain : f.finish);
            label = with_litres;
        }
        const ImVec2 ts = text_size(label);
        if (o == MenuOption::wet_entry)
        {
            // The wet tyres the car has, as dots side by side, and the text under them.
            const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            const float dot_r = 4.5f * s, dot_gap = 6.0f * s;
            MenuOption wets[3];
            int n = 0;
            for (const MenuOption w : {MenuOption::inter, MenuOption::wet, MenuOption::extreme})
                if (g_view.menu.option_available(w) || (w != MenuOption::extreme && !avail))
                    wets[n++] = w;
            const float dots_w = static_cast<float>(n) * dot_r * 2.0f + static_cast<float>(std::max(0, n - 1)) * dot_gap;
            const float top = m.y - (dot_r * 2.0f + 3.0f * s + ts.y) * 0.5f - 4.0f * s;   // a little high: the arrow is at the bottom
            for (int i = 0; i < n; ++i)
            {
                const ImVec4 wc = option_colour(wets[i]);
                dl->AddCircleFilled(ImVec2(m.x - dots_w * 0.5f + dot_r + static_cast<float>(i) * (dot_r * 2.0f + dot_gap), top + dot_r), dot_r,
                    col(wc.x, wc.y, wc.z, (avail ? 1.0f : 0.25f) * alpha), 16);
            }
            label_at(ImVec2(m.x - ts.x * 0.5f, top + dot_r * 2.0f + 3.0f * s), label);
            if (dir >= 0)
                arrow(dl, a, b, d, s, col(1.0f, 1.0f, 1.0f, (hl ? 0.9f : 0.35f) * (avail ? 1.0f : 0.4f) * alpha));
            return;
        }
        const bool dot = o != MenuOption::back && (!amount || o == MenuOption::set_amount);
        const float dot_r = 4.5f * s, dot_gap = 6.0f * s;
        const float total = ts.x + (dot ? dot_r * 2.0f + dot_gap : 0.0f);
        const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        float x = m.x - total * 0.5f;
        if (dot)
        {
            if (filled)
            {
                // White on the colour, back to the tyre's colour as the grey comes.
                dl->AddCircleFilled(ImVec2(x + dot_r, m.y), dot_r + 1.0f, shadow, 16);
                dl->AddCircleFilled(ImVec2(x + dot_r, m.y), dot_r, col(1.0f + (c.x - 1.0f) * wiped, 1.0f + (c.y - 1.0f) * wiped, 1.0f + (c.z - 1.0f) * wiped, alpha), 16);
            }
            else
                dl->AddCircleFilled(ImVec2(x + dot_r, m.y), dot_r, col(c.x, c.y, c.z, (avail ? 1.0f : 0.25f) * alpha), 16);
            x += dot_r * 2.0f + dot_gap;
        }
        label_at(ImVec2(x, m.y - ts.y * 0.5f), label);
        if (dir >= 0)
            arrow(dl, a, b, d, s, filled ? ink : col(1.0f, 1.0f, 1.0f, (hl ? 0.9f : 0.35f) * (avail ? 1.0f : 0.4f) * alpha));
    }

    // Tyre icon in the middle of the cross: a ring in the highlighted compound's colour.
    void tyre_icon(ImDrawList *dl, ImVec2 centre, float radius, float alpha)
    {
        const MenuOption h = g_view.highlight;
        const ImVec4 c = h == MenuOption::none ? ImVec4(0.45f, 0.45f, 0.45f, 1.0f) : option_colour(h);
        dl->AddCircleFilled(centre, radius, col(0.08f, 0.08f, 0.09f, alpha), 32);
        dl->AddCircle(centre, radius * 0.78f, col(c.x, c.y, c.z, alpha), 32, radius * 0.14f);
        dl->AddCircleFilled(centre, radius * 0.38f, col(0.35f, 0.36f, 0.38f, alpha), 24);
    }
}

pitmod::layout::Rect pitmod::tyre_menu_draw::draw(const TyreMenu &menu, const layout::Element &where, float bottom_px, Result result, const char *ok_note, const char *tyres_now)
{
    const ImGuiIO &io = ImGui::GetIO();
    const bool visible = menu.open();
    if (visible)
    {
        // A new tyre pick (not the fuel): flash its box, as the menu looked when it was picked.
        const uint64_t pick = menu.has_confirmed() ? menu.confirmed_at_ms() + 1 : 0;
        if (pick != 0 && pick != g_flash.seen && !menu.fuel_picked() && (menu.state() == MenuState::confirmed || menu.state() == MenuState::fuel) &&
            (g_view.state == MenuState::main || g_view.state == MenuState::wet_sub) && g_t > 0.0f)
        {
            g_flash.view = g_view;
            g_flash.view.highlight = TyreMenu::compound_option(menu.confirmed());
            g_flash.t = 0.0f;
        }
        g_flash.seen = pick;
        g_view.state = menu.state();
        g_view.highlight = menu.highlighted();
        g_view.confirmed = menu.confirmed();
        g_view.menu = menu;
    }

    // ImGui's DeltaTime, or our own clock if that is more: the panel has to slide out after a close also if the frame times say
    // nothing (the preview and the headset panel set DeltaTime themselves).
#ifdef PITMOD_PREVIEW
    const float dt = std::clamp(io.DeltaTime, 0.0f, 0.1f);
#else
    static std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::clamp(std::max(io.DeltaTime, std::chrono::duration<float>(now - last).count()), 0.0f, 0.1f);
    last = now;
#endif
    g_t = std::clamp(g_t + (visible ? dt : -dt) / kSlideSeconds, 0.0f, 1.0f);
    if (g_t <= 0.0f)
    {
        g_flash.t = kFlashSeconds;
        return {};
    }
    const float e = ease_out_cubic(g_t);
    // While it flashes, the grid is drawn as it was at the pick; the real view comes back after it.
    const View real = g_view;
    const bool flashing = g_flash.t < kFlashSeconds;
    if (flashing)
    {
        g_view = g_flash.view;
        g_fill = g_flash.view.highlight;
    }
    g_flash.t = std::min(kFlashSeconds, g_flash.t + dt);

    // v0.39.0: the own layout's boxes. The panel is at least the 3 x 3 of the cross (the wet sub-menu and the fuel need it), and grows
    // with a wider or taller layout.
    const bool own = g_view.menu.custom_layout();
    const TyreLayout boxes = g_view.menu.layout();
    float lx0 = 0, ly0 = 0, lx1 = 3, ly1 = 3;
    if (own)
        boxes.bounds(&lx0, &ly0, &lx1, &ly1);
    const float cols = std::max(3.0f, lx1 - lx0), rows = std::max(3.0f, ly1 - ly0);

    // Scale with the screen height (1.0 at 1080p), never below the font so labels fit.
    const layout::Size screen{io.DisplaySize.x, io.DisplaySize.y};
    const float fs1 = ImGui::GetFontSize(), s1 = std::max(screen.h / 1080.0f, 0.75f);
    const float w1 = cols * std::max(104.0f * s1, fs1 * 8.0f) + (cols - 1.0f) * 8.0f * s1 + 24.0f * s1,
                h1 = 2.0f * fs1 + rows * std::max(38.0f * s1, fs1 * 2.4f) + (rows - 1.0f) * 8.0f * s1 + 50.0f * s1;
    g_text = layout::fit_scale(where.scale, {w1, h1}, screen);
    const float fs = fs1 * g_text, s = s1 * g_text;
    const float bw = std::max(104.0f * s, fs * 8.0f), bh = std::max(38.0f * s, fs * 2.4f), gap = 8.0f * s, pad = 12.0f * s;
    const float title_h = fs + 14.0f * s, footer_h = fs + 12.0f * s;
    const ImVec2 size(w1 * g_text, h1 * g_text);

    layout::OldPlace old;
    old.right = true;
    old.margin = kRightMargin;
    old.bottom = bottom_px;
    layout::Element at = where;
    if (!at.moved() && bottom_px == static_cast<float>(kBottomPx))
    {
        at.x = kDefaultX;
        at.y = kDefaultY;
    }
    const layout::Rect rect = layout::place(at, old, {size.x, size.y}, screen);
    const layout::Slide slide = layout::slide(rect, screen, e);
    const float x = rect.x + slide.dx, y = rect.y, alpha = slide.alpha;

    ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (!ImGui::Begin("##ams2pitmod_tyremenu", nullptr, flags))
    {
        ImGui::End();
        if (flashing)
            g_view = real;
        g_fill = MenuOption::none;
        return rect;
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p0(x, y), p1(x + size.x, y + size.y);

    // Panel background.
    dl->AddRectFilled(p0, p1, col(0.06f, 0.065f, 0.075f, where.alpha * alpha), 10.0f * s, 0);
    dl->AddRect(p0, p1, col(1.0f, 1.0f, 1.0f, 0.10f * alpha), 10.0f * s, 0, 1.0f);

    const float cx = p0.x + size.x * 0.5f;
    char now_title[64];
    std::snprintf(now_title, sizeof(now_title), "PIT STOP  -  Tyres: %s", tyres_now);
    const bool picking = g_view.state == MenuState::main || g_view.state == MenuState::wet_sub;
    const char *title = flashing ? "Setting tyres..." : picking && *tyres_now != '\0' ? now_title : g_view.state == MenuState::wet_sub ? "PIT STOP  -  WET TYRES" : g_view.state == MenuState::fuel || g_view.state == MenuState::fuel_amount ||
        (g_view.state == MenuState::confirmed && g_view.menu.fuel_picked()) ? "PIT STOP  -  FUEL" : "PIT STOP  -  TYRES";
    add_text(dl, ImVec2(p0.x + pad + 4.0f * s, p0.y + pad), col(1.0f, 1.0f, 1.0f, 0.95f * alpha), title);
    dl->AddLine(ImVec2(p0.x + pad, p0.y + pad + title_h - 6.0f * s), ImVec2(p1.x - pad, p0.y + pad + title_h - 6.0f * s),
        col(1.0f, 1.0f, 1.0f, 0.10f * alpha), 1.0f);

    // Top left of the 3x3 grid of the cross views, centred in the panel.
    const float gy = p0.y + pad + title_h + (rows - 3.0f) * 0.5f * (bh + gap);
    const float gx = p0.x + pad + (cols - 3.0f) * 0.5f * (bw + gap);
    auto cell = [&](int cx_i, int cy_i, ImVec2 &a, ImVec2 &b) {
        a = ImVec2(gx + static_cast<float>(cx_i) * (bw + gap), gy + static_cast<float>(cy_i) * (bh + gap));
        b = ImVec2(a.x + bw, a.y + bh);
    };

    const char *footer = "";
    char msg[64];
    if (g_view.state == MenuState::confirmed && g_view.menu.fuel_picked())
    {
        const ImVec4 c = result == Result::failed || result == Result::unavailable ? ImVec4(1.0f, 0.30f, 0.25f, 1.0f) : ImVec4(0.25f, 0.80f, 0.30f, 1.0f);
        const int litres = g_view.menu.fuel_litres();
        if (result == Result::failed || result == Result::unavailable)
            std::snprintf(msg, sizeof(msg), "Fuel NOT set");
        else if (litres == 0)
            std::snprintf(msg, sizeof(msg), "No fuel");
        else
            std::snprintf(msg, sizeof(msg), "Fuel +%d L, %s", litres, pitmod::fuel_choice_name(g_view.menu.fuel_choice()));
        footer = result == Result::ok ? "Set for the next pit stop" : result == Result::failed ? "Use the game's own pit menu" : result == Result::unavailable ? kUnavailable :
            result == Result::preview ? "Preview only: not sent to the game" : "Telling the game";
        text_centred(dl, ImVec2(cx, gy + 1.5f * bh + gap), col(c.x, c.y, c.z, alpha), msg);
    }
    else if (g_view.state == MenuState::confirmed)
    {
        const MenuOption o = TyreMenu::compound_option(g_view.confirmed);
        const ImVec4 c = option_colour(o);
        const ImVec2 centre(cx, gy + 1.5f * bh + gap);
        g_view.highlight = o;
        tyre_icon(dl, ImVec2(centre.x, centre.y - bh * 0.45f), bh * 0.6f, alpha);
        const char *name = pitmod::compound_name(g_view.confirmed);
        switch (result)
        {
        case Result::preview:
            std::snprintf(msg, sizeof(msg), "%s confirmed", name);
            footer = "Preview only: not sent to the game";
            break;
        case Result::pending:
            std::snprintf(msg, sizeof(msg), "Setting %s...", name);
            footer = "Telling the game";
            break;
        case Result::ok:
            std::snprintf(msg, sizeof(msg), "%s set", name);
            footer = ok_note;
            break;
        case Result::failed:
            std::snprintf(msg, sizeof(msg), "%s NOT set", name);
            footer = "Use the game's own pit menu";
            break;
        case Result::unavailable:
            std::snprintf(msg, sizeof(msg), "%s NOT set: use the game's menu", name);
            footer = kUnavailable;
            break;
        }
        text_centred(dl, ImVec2(centre.x, centre.y + bh * 0.75f), col(c.x, c.y, c.z, alpha), msg);
    }
    else
    {
        ImVec2 a, b;
        const bool own_main = own && g_view.state == MenuState::main;
        if (own_main)
        {
            // The boxes where the driver put them, the whole layout centred in the panel.
            const float ox = p0.x + pad + (cols - (lx1 - lx0)) * 0.5f * (bw + gap), oy = p0.y + pad + title_h + (rows - (ly1 - ly0)) * 0.5f * (bh + gap);
            for (int i = 0; i < boxes.count; ++i)
            {
                a = ImVec2(ox + (boxes.box[i].x - lx0) * (bw + gap), oy + (boxes.box[i].y - ly0) * (bh + gap));
                b = ImVec2(a.x + bw, a.y + bh);
                option_box(dl, a, b, boxes.box[i].option, boxes.box[i].dir, s, alpha);
            }
        }
        else
        {
            cell(1, 0, a, b); option_box(dl, a, b, g_view.menu.option_at(DPadDir::up), 0, s, alpha);
            cell(0, 1, a, b); option_box(dl, a, b, g_view.menu.option_at(DPadDir::left), 2, s, alpha);
            cell(2, 1, a, b); option_box(dl, a, b, g_view.menu.option_at(DPadDir::right), 3, s, alpha);
            cell(1, 2, a, b); option_box(dl, a, b, g_view.menu.option_at(DPadDir::down), 1, s, alpha);
        }
        cell(1, 1, a, b);
        const ImVec2 mid((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        if (own_main)
            ;                                    // the middle may hold a box
        else if (g_view.state == MenuState::fuel_amount)
        {
            std::snprintf(msg, sizeof(msg), "+%d L", g_view.menu.own_litres());
            const ImVec2 ts = text_size(msg);
            dl->AddText(ImGui::GetFont(), fs * 1.5f, ImVec2(mid.x - ts.x * 0.75f, mid.y - ts.y * 0.75f), col(1.0f, 1.0f, 1.0f, alpha), msg, nullptr, 0.0f, nullptr);
        }
        else if (g_view.state == MenuState::fuel)
            text_centred(dl, mid, col(1.0f, 1.0f, 1.0f, 0.85f * alpha), "How much?");
        else
            tyre_icon(dl, mid, bh * 0.45f, alpha);

        if ((g_view.state == MenuState::fuel || g_view.state == MenuState::fuel_amount) && result == Result::failed)
        {
            std::snprintf(msg, sizeof(msg), "%s tyres NOT set: use the game's menu", pitmod::compound_name(g_view.confirmed));
            footer = msg;
        }
        else if (g_view.state == MenuState::fuel_amount)
            footer = "Up / Down: change  |  Right, or wait: set it";
        else if (g_view.state == MenuState::fuel && g_view.highlight == MenuOption::none)
        {
            std::snprintf(msg, sizeof(msg), "%s tyres picked. Now the fuel", pitmod::compound_name(g_view.confirmed));
            footer = msg;
        }
        else if (g_view.state == MenuState::fuel && g_view.highlight == MenuOption::fuel_own)
            footer = "Right again: choose the litres";
        else if (g_view.highlight == MenuOption::none)
            footer = g_view.state == MenuState::wet_sub ? "Pick a wet tyre  |  Down: back" : own_main ? "Pick a tyre" : "Pick a tyre with the D-pad";
        else if (!g_view.menu.double_press())
            footer = "Confirm to pick it";
        else if (g_view.highlight == MenuOption::wet_entry)
            footer = own_main ? "Again: wet tyres" : "Down again: wet tyres";
        else
            footer = own_main ? "Press it again, or Confirm" : "Same direction again to confirm";
        // v0.46.2: an own layout where no box has a direction: say which presses work (the menu looked dead after the switch).
        if (g_view.state == MenuState::main && own && !boxes.any_dir() && !flashing)
            footer = g_view.highlight == MenuOption::none ? "Left / Right: light a tyre  |  Up: pick" : "Up: pick it  |  Left / Right: move";
        if (result == Result::unavailable)       // say it before the driver picks, not only after
            footer = kUnavailable;
        if (flashing)
            footer = "";
    }
    text_centred(dl, ImVec2(cx, p1.y - pad - footer_h * 0.5f), col(1.0f, 1.0f, 1.0f, 0.55f * alpha), footer);

    ImGui::End();
    if (flashing)
        g_view = real;
    g_fill = MenuOption::none;
    return rect;
}
