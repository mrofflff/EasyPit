#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#ifndef PITMOD_PREVIEW  // tools/preview.cpp draws with its own ImGui, without ReShade
#include <reshade.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "binds_draw.h"

namespace
{
    using pitmod::binds_draw::Box;

    ImU32 col(float r, float g, float b, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); }
    const ImVec4 kOrange(0.95f, 0.45f, 0.10f, 1.0f), kYellow(1.00f, 0.82f, 0.10f, 1.0f), kGreen(0.35f, 0.85f, 0.40f, 1.0f);

    void text_centred(ImDrawList *dl, ImVec2 centre, ImU32 c, const char *text)
    {
        const ImVec2 size = ImGui::CalcTextSize(text, nullptr, false, -1.0f);
        dl->AddText(ImVec2(centre.x - size.x * 0.5f, centre.y - size.y * 0.5f), c, text, nullptr);
    }

    float text_w(const std::string &text) { return ImGui::CalcTextSize(text.c_str(), nullptr, false, -1.0f).x; }

    // Where the word Cross, Circle, Square or Triangle starts in a name, or npos. Not in "Cross Up (5)".
    constexpr const char *kShapes[4] = {"Cross", "Circle", "Square", "Triangle"};
    size_t shape_in(const std::string &name, int *shape)
    {
        const size_t space = name.rfind(' '), at = space == std::string::npos ? 0 : space + 1;
        const std::string before = name.substr(0, at), word = name.substr(at);
        if (!before.empty() && !before.ends_with("/ ") && before != "+ ")
            return std::string::npos;
        for (int i = 0; i < 4; ++i)
            if (word == kShapes[i])
            {
                *shape = i;
                return at;
            }
        return std::string::npos;
    }

    // Where a capital letter of the present font stands below the place its text is drawn at, in pixels: measured on its "B" (v1.1.28).
    struct Capital { float top, bottom; };
    Capital capital()
    {
        const float fs = ImGui::GetFontSize();
        text_w("B");                                         // loads the letter
        const ImFontBaked *font = ImGui::GetFontBaked();
        if (font != nullptr && font->Size > 0.0f && font->IndexLookup.Size > 'B' && font->IndexLookup.Data['B'] < font->Glyphs.Size)
        {
            const ImFontGlyph &b = font->Glyphs.Data[font->IndexLookup.Data['B']];
            const float k = fs / font->Size;
            if (b.Y1 - b.Y0 > font->Size * 0.3f && b.Y1 - b.Y0 < font->Size)
                return {b.Y0 * k, b.Y1 * k};
        }
        return {fs * 0.15f, fs * 0.77f};
    }

    // Like a letter of the name: as high as a capital one, on the same line, with a stroke like the letters'. Returns its width.
    float draw_shape(ImDrawList *dl, ImVec2 at, ImU32 ink, int shape)
    {
        const Capital c = capital();
        const float s = c.bottom - c.top, w = std::max(1.1f, s * 0.115f), h = w * 0.5f;
        if (dl == nullptr)
            return s;
        const float x = std::floor(at.x), y = std::floor(std::floor(at.y) + c.top + 0.5f);   // whole pixels, so no blurred lines
        const float l = x + h, r = x + s - h, t = y + h, b = y + s - h, more = s * 0.03f;   // round and pointed ones look smaller
        if (shape == 0)
        {
            constexpr float half = 0.5f;                     // ImGui adds this to a line, and puts a rectangle's so far inside
            dl->AddLine(ImVec2(l - half, t - half), ImVec2(r - half, b - half), ink, w);
            dl->AddLine(ImVec2(l - half, b - half), ImVec2(r - half, t - half), ink, w);
        }
        else if (shape == 1)
            dl->AddCircle(ImVec2(x + s * 0.5f, y + s * 0.5f), s * 0.5f - h + more, ink, 0, w);
        else if (shape == 2)
            dl->AddRect(ImVec2(l - 0.5f, t - 0.5f), ImVec2(r + 0.5f, b + 0.5f), ink, 0.0f, 0, w);
        else
            dl->AddTriangle(ImVec2(x + s * 0.5f, t - more), ImVec2(r + more, b), ImVec2(l - more, b), ink, w);
        return s;
    }

    void name_centred(ImDrawList *dl, ImVec2 centre, ImU32 ink, const std::string &name, float max_width)
    {
        const float w = pitmod::binds_draw::draw_name(nullptr, centre, ink, name, max_width);
        pitmod::binds_draw::draw_name(dl, ImVec2(centre.x - w * 0.5f, centre.y - ImGui::GetFontSize() * 0.5f), ink, name, max_width);
    }

    // The same arrows as in the menu in the game, on the outer edge of the box.
    void arrow(ImDrawList *dl, ImVec2 a, ImVec2 b, int action, float k, ImU32 c)
    {
        const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        const float in = k;
        if (action == 0)
            dl->AddTriangleFilled(ImVec2(m.x, a.y + in), ImVec2(m.x - k, a.y + in + k), ImVec2(m.x + k, a.y + in + k), c);
        else if (action == 1)
            dl->AddTriangleFilled(ImVec2(m.x, b.y - in), ImVec2(m.x + k, b.y - in - k), ImVec2(m.x - k, b.y - in - k), c);
        else if (action == 2)
            dl->AddTriangleFilled(ImVec2(a.x + in, m.y), ImVec2(a.x + in + k, m.y + k), ImVec2(a.x + in + k, m.y - k), c);
        else if (action == 3)
            dl->AddTriangleFilled(ImVec2(b.x - in, m.y), ImVec2(b.x - in - k, m.y - k), ImVec2(b.x - in - k, m.y + k), c);
    }

    // A small clickable spot inside a box; submitted before the box itself, so that it gets the click.
    bool spot(const char *id, ImVec2 a, ImVec2 size, const char *tip, bool *hovered)
    {
        ImGui::SetCursorScreenPos(a);
        const bool hit = ImGui::InvisibleButton(id, size, 0);
        if (ImGui::IsItemHovered(0))
        {
            *hovered = true;
            ImGui::SetTooltip("%s", tip);
        }
        return hit;
    }

    // v1.1.19: a (?) with a tooltip inside a box; a click on it does nothing. The spot like the others before the box, the text after it.
    constexpr const char *kHelpMark = "(?)";
    ImVec2 help_size() { return ImGui::CalcTextSize(kHelpMark, nullptr, false, -1.0f); }
    void help_text_at(ImDrawList *dl, ImVec2 at, bool hovered) { dl->AddText(at, col(1.0f, 1.0f, 1.0f, hovered ? 0.95f : 0.40f), kHelpMark, nullptr); }

    // What a button does and when it works. v1.1.20: only for the pit button and Repairs, the buttons of the tyre menu speak for themselves.
    const char *help_text(int action, const pitmod::binds_draw::View &view)
    {
        switch (action)
        {
        case pitmod::kPitAction: return "Stops the fuel and lets you go. Works while you stand in the pit box.\nTip: use the same button as Request Pitstop in AMS2. Another one works too.";
        case pitmod::kDamageAction: return view.repairs_always ? "Switches repairs on or off. Works at any time while you drive." : "Switches repairs on or off. Works while the repair box shows.";
        default: return nullptr;
        }
    }

    void cross_mark(ImDrawList *dl, ImVec2 c, float k, ImU32 ink)
    {
        dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), ink, 1.5f);
        dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), ink, 1.5f);
    }

    void draw_box(ImDrawList *dl, ImVec2 a, ImVec2 b, int action, const Box &box_in, int seconds, const char *help, pitmod::binds_draw::Out &out, bool single = false)
    {
        // The one box that everybody has to set: as long as it is empty it stands out.
        const bool ask = action == pitmod::kPitAction && box_in.button == std::array<std::string, pitmod::kSlots>{} && box_in.waiting < 0;
        Box box = box_in;                                    // single: only its first place (the second has a box of its own)
        if (single)
        {
            box.button[1].clear();
            box.button[2].clear();
            if (!box.gone[0] && box.gone[1])
                box.note.clear();
            if (box.waiting == 1)
                box.waiting = -1;
        }
        const bool lit = box.lit[0] || box.lit[2] || (box.lit[1] && !single);
        const float fs = ImGui::GetFontSize(), round = fs * 0.45f;
        const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        const float y1 = m.y - fs * 0.6f, y2 = m.y + fs * 0.6f;            // the lines of the first and the second button
        const float xs = fs * 1.2f;                                          // size of an x or a +
        ImGui::PushID(action);

        bool on_spot = false, on_x0 = false, on_x1 = false, on_x2 = false, on_plus = false;
        if (!box.button[0].empty() && box.waiting < 0)
            if (spot("x0", ImVec2(b.x - fs * 1.3f, a.y + fs * 0.1f), ImVec2(xs, xs), "Remove this button", &on_x0))
                out.clear = action, out.clear_slot = 0;
        if (!box.button[1].empty() && box.waiting < 0)
            if (spot("x1", ImVec2(b.x - fs * 1.3f, y2 - xs * 0.5f), ImVec2(xs, xs), "Remove the second button", &on_x1))
                out.clear = action, out.clear_slot = 1;
        const float y3 = b.y - fs * 1.25f * 0.6f;
        if (!box.button[2].empty() && box.waiting < 0)
            if (spot("x2", ImVec2(b.x - fs * 1.3f, y3 - xs * 0.5f), ImVec2(xs, xs), "Remove this one too", &on_x2))
                out.clear = action, out.clear_slot = 2;
        const bool empty = box.button[0].empty();            // v1.1.26: only "Click to set"; the second button comes after the first
        if (box.button[1].empty() && box.waiting < 0 && !single && !empty)
            if (spot("plus", ImVec2(m.x - fs * 3.0f, y2 - xs * 0.5f), ImVec2(fs * 6.0f, xs), "Add a second button for this (click, then press it)", &on_plus))
                out.pick = action, out.pick_slot = 1;
        on_spot = on_x0 || on_x1 || on_x2 || on_plus;
        const ImVec2 mark(a.x + fs * 0.8f + ImGui::CalcTextSize(pitmod::kActionNames[action], nullptr, false, -1.0f).x, a.y + fs * 0.25f);
        const bool marked = help != nullptr && mark.x + help_size().x <= b.x - fs * 1.3f;      // a narrow box: in the tooltip of the box itself
        bool on_help = false;
        if (marked)
            spot("help", mark, help_size(), help, &on_help);
        on_spot = on_spot || on_help;
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("box", ImVec2(b.x - a.x, b.y - a.y), 0) && !on_spot && out.clear < 0 && out.pick < 0)
            out.pick = action, out.pick_slot = box.waiting >= 0 ? box.waiting : 0;
        const bool hover = !on_spot && ImGui::IsItemHovered(0);
        if (hover)
            ImGui::SetTooltip("%s%s%s", help == nullptr || marked ? "" : help, help == nullptr || marked ? "" : "\n", box.waiting >= 0 ? "Click to cancel" : "Click, then press the button you want for this");
        ImGui::PopID();

        const ImVec4 edge = box.waiting >= 0 ? kYellow : kOrange;
        dl->AddRectFilled(a, b, lit ? col(0.60f, 0.28f, 0.06f, 0.95f) : box.waiting >= 0 || hover ? col(0.28f, 0.30f, 0.34f, 0.95f) : col(0.16f, 0.17f, 0.19f, 0.95f), round, 0);
        if (lit || box.waiting >= 0 || ask)
            dl->AddRect(a, b, col(edge.x, edge.y, edge.z, 1.0f), round, 0, 2.5f);
        else
            dl->AddRect(a, b, col(1.0f, 1.0f, 1.0f, hover ? 0.45f : 0.12f), round, 0, 1.0f);

        char wait[40];
        std::snprintf(wait, sizeof(wait), "Press it now... %d", seconds);
        const ImU32 yellow = col(kYellow.x, kYellow.y, kYellow.z, 1.0f), dim = col(1.0f, 1.0f, 1.0f, 0.45f);
        dl->PushClipRect(a, b, true);
        dl->AddText(ImVec2(a.x + fs * 0.5f, a.y + fs * 0.25f), col(1.0f, 1.0f, 1.0f, 0.55f),
            (pitmod::kActionNames[action] + std::string(!box.button[2].empty() && (box.gone[0] || box.gone[1] || box.gone[2]) ? ": not connected" : "")).c_str(), nullptr);   // no room below three
        // First button.
        if (box.waiting == 0)
            text_centred(dl, ImVec2(m.x, y1), yellow, wait);
        else
            name_centred(dl, ImVec2(m.x, y1), ask ? col(kOrange.x, kOrange.y, kOrange.z, 1.0f) : empty ? dim : col(1.0f, 1.0f, 1.0f, box.gone[0] ? 0.45f : 1.0f),
                empty ? "Click to set" : box.button[0], b.x - a.x - fs);
        // Second button, or the + to add one.
        if (box.waiting == 1)
            text_centred(dl, ImVec2(m.x, y2), yellow, wait);
        else if (!box.button[1].empty())
            name_centred(dl, ImVec2(m.x, y2), col(1.0f, 1.0f, 1.0f, box.gone[1] ? 0.45f : 0.85f), box.button[1], b.x - a.x - 2.8f * fs);
        else if (box.waiting < 0 && !single && !empty)
            text_centred(dl, ImVec2(m.x, y2), col(1.0f, 1.0f, 1.0f, on_plus ? 0.95f : 0.35f), "+ second button");
        // What else moves it, or where the button is.
        const std::string &below = box.waiting >= 0 ? std::string("click to cancel") : empty ? std::string() : !box.button[2].empty() ? "+ " + box.button[2] : !box.note.empty() ? box.note : box.also;
        if (!below.empty())
            name_centred(dl, ImVec2(m.x, box.button[2].empty() || box.waiting >= 0 ? b.y - fs * 1.25f : y3), col(1.0f, 1.0f, 1.0f, box.button[2].empty() || box.waiting >= 0 ? 0.40f : 0.85f), below, b.x - a.x - 2.8f * fs);
        dl->PopClipRect();
        arrow(dl, a, b, action, fs * 0.3f, col(1.0f, 1.0f, 1.0f, lit || box.waiting >= 0 ? 0.9f : 0.4f));
        if (!box.button[0].empty() && box.waiting < 0)
            cross_mark(dl, ImVec2(b.x - fs * 0.7f, a.y + fs * 0.7f), fs * 0.2f, col(1.0f, 1.0f, 1.0f, on_x0 ? 1.0f : 0.30f));
        if (!box.button[1].empty() && box.waiting < 0)
            cross_mark(dl, ImVec2(b.x - fs * 0.7f, y2), fs * 0.2f, col(1.0f, 1.0f, 1.0f, on_x1 ? 1.0f : 0.30f));
        if (!box.button[2].empty() && box.waiting < 0)
            cross_mark(dl, ImVec2(b.x - fs * 0.7f, y3), fs * 0.2f, col(1.0f, 1.0f, 1.0f, on_x2 ? 1.0f : 0.30f));
        if (marked)
            help_text_at(dl, mark, on_help);
    }

    // v0.43.0: the pit button's second place, smaller, as "Custom release button": another button that stops the fuel and lets you go.
    void draw_release_box(ImDrawList *dl, ImVec2 a, ImVec2 b, const Box &box, int seconds, pitmod::binds_draw::Out &out)
    {
        const float fs = ImGui::GetFontSize(), round = fs * 0.35f, xs = fs * 1.2f;
        const bool waiting = box.waiting == 1, has = !box.button[1].empty();
        ImGui::PushID("release");
        bool on_x = false;
        if (has && !waiting)
            if (spot("x", ImVec2(b.x - fs * 1.3f, a.y + fs * 0.1f), ImVec2(xs, xs), "Remove the custom release button", &on_x))
                out.clear = pitmod::kPitAction, out.clear_slot = 1;
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("box", ImVec2(b.x - a.x, b.y - a.y), 0) && !on_x && out.clear < 0 && out.pick < 0)
            out.pick = pitmod::kPitAction, out.pick_slot = 1;
        const bool hover = !on_x && ImGui::IsItemHovered(0);
        if (hover)
            ImGui::SetTooltip("%s", waiting ? "Click to cancel" : "Optional: another button that stops the fuel and lets you go.\nClick, then press it. It can be a pedal too.");
        ImGui::PopID();
        const bool lit = box.lit[1];
        dl->AddRectFilled(a, b, lit ? col(0.60f, 0.28f, 0.06f, 0.95f) : waiting || hover ? col(0.28f, 0.30f, 0.34f, 0.95f) : col(0.13f, 0.14f, 0.16f, 0.95f), round, 0);
        if (waiting)
            dl->AddRect(a, b, col(kYellow.x, kYellow.y, kYellow.z, 1.0f), round, 0, 2.0f);
        else if (lit)
            dl->AddRect(a, b, col(kOrange.x, kOrange.y, kOrange.z, 1.0f), round, 0, 2.0f);
        else
            dl->AddRect(a, b, col(1.0f, 1.0f, 1.0f, hover ? 0.45f : 0.12f), round, 0, 1.0f);
        dl->PushClipRect(a, b, true);
        dl->PushClipRect(a, ImVec2(has && !waiting ? b.x - fs * 1.2f : b.x, b.y), true);     // not under its x
        dl->AddText(ImVec2(a.x + fs * 0.5f, a.y + fs * 0.25f), col(1.0f, 1.0f, 1.0f, 0.55f), has && !waiting && box.gone[1] ? "not connected" : "Custom release button", nullptr);
        dl->PopClipRect();
        char wait[40];
        std::snprintf(wait, sizeof(wait), "Press it now... %d", seconds);
        const ImVec2 m((a.x + b.x) * 0.5f, b.y - fs * 0.95f);
        if (waiting)
            text_centred(dl, m, col(kYellow.x, kYellow.y, kYellow.z, 1.0f), wait);
        else
            name_centred(dl, m, has ? col(1.0f, 1.0f, 1.0f, box.gone[1] ? 0.45f : 1.0f) : col(1.0f, 1.0f, 1.0f, 0.35f), has ? box.button[1] : "optional", b.x - a.x - fs);
        dl->PopClipRect();
        if (has && !waiting)
            cross_mark(dl, ImVec2(b.x - fs * 0.7f, a.y + fs * 0.7f), fs * 0.2f, col(1.0f, 1.0f, 1.0f, on_x ? 1.0f : 0.30f));
    }
}

float pitmod::binds_draw::draw_name(ImDrawList *dl, ImVec2 at, ImU32 ink, const std::string &name, float max_width)
{
    int shape = 0;
    const size_t word = shape_in(name, &shape);
    if (word == std::string::npos)
    {
        if (dl != nullptr)
            dl->AddText(at, ink, name.c_str(), nullptr);
        return text_w(name);
    }
    const std::string before = name.substr(0, word), after = name.substr(word);
    float x = text_w(before);
    if (dl != nullptr && !before.empty())
        dl->AddText(at, ink, before.c_str(), nullptr);
    x += draw_shape(dl, ImVec2(at.x + x, at.y), ink, shape);
    const float gap = ImGui::GetFontSize() * 0.3f, full = x + gap + text_w(after);
    if (max_width > 0.0f && full > max_width)
        return x;
    if (dl != nullptr)
        dl->AddText(ImVec2(at.x + x + gap, at.y), ink, after.c_str(), nullptr);
    return full;
}

void pitmod::binds_draw::begin_page()
{
    ImGui::BeginChild("##easypit_controls", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
}

void pitmod::binds_draw::end_page() { ImGui::EndChild(); }

void pitmod::binds_draw::steps()
{
    ImGui::SeparatorText("Set your buttons");
    ImGui::TextDisabled("First time?");                      // v1.1.25: only a how-to, so quiet: nothing here looks like a button
    ImGui::TextDisabled("1. In AMS2: give Request Pitstop a button.");
    ImGui::TextDisabled("2. Here: click a box, then press the button you want.");
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered(0))
        ImGui::SetTooltip("On anything that is connected: wheel, gamepad, button box or keyboard, also if you don't use it in AMS2.\n"
                          "A pedal works too, for the pit button only.\n"
                          "\"+ second button\" adds another one for the same thing. Esc cancels.");
}

float pitmod::binds_draw::natural_width()
{
    const float fs = ImGui::GetFontSize();
    return fs * (0.9f + 3.0f * 10.5f + 2.0f * 0.6f + 2.0f * 0.9f + 10.5f + 0.9f);
}

pitmod::binds_draw::Out pitmod::binds_draw::draw(const View &view, float max_width)
{
    Out out;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float fs = ImGui::GetFontSize();
    // v0.42.0: narrower boxes when it shares the tab with the tyre layout; the text keeps its size.
    const float k = max_width > 0.0f ? std::clamp(max_width / natural_width(), 0.7f, 1.0f) : 1.0f;
    const float bw = fs * 10.5f * k, bh = fs * 5.4f, gap = fs * 0.6f * k, pad = fs * 0.9f * k, title_h = fs * 1.7f;
    const float cross_w = 3.0f * bw + 2.0f * gap, pit_x = pad + cross_w + 2.0f * pad;
    const float left_h = view.rotary ? bh : 3.0f * bh + 2.0f * gap;                  // the cross, or one row
    const float words_h = fs * 4.0f, release_h = fs * 3.0f, pit_y = view.rotary ? 0.0f : bh + gap - fs * 1.1f;   // the pit box: beside the cross's middle row
    const float right_h = pit_y + bh + words_h + release_h;
    const float strip_y = pad + title_h + std::max(left_h, right_h) + pad;           // v1.1.0: the Repairs button, in a row of its own
    const ImVec2 size(pit_x + bw + pad, strip_y + title_h + bh + pad);
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + size.x, p0.y + size.y);

    dl->AddRectFilled(p0, p1, col(0.06f, 0.065f, 0.075f, 0.95f), fs * 0.7f, 0);
    dl->AddRect(p0, p1, col(1.0f, 1.0f, 1.0f, 0.10f), fs * 0.7f, 0, 1.0f);
    dl->AddRectFilled(ImVec2(p0.x, p0.y + fs * 0.7f), ImVec2(p0.x + 3.0f, p1.y - fs * 0.7f), col(kOrange.x, kOrange.y, kOrange.z, 1.0f), 0.0f, 0);
    const ImU32 ink = col(1.0f, 1.0f, 1.0f, 0.95f), faint = col(1.0f, 1.0f, 1.0f, 0.12f);
    dl->AddText(ImVec2(p0.x + pad, p0.y + pad * 0.8f), ink, view.rotary ? "MOVE THE LIGHT, THEN CONFIRM" : "OUR MENU", nullptr);
    dl->AddText(ImVec2(p0.x + pit_x, p0.y + pad * 0.8f), ink, "IN THE PIT BOX", nullptr);
    dl->AddLine(ImVec2(p0.x + pit_x - pad, p0.y + pad), ImVec2(p0.x + pit_x - pad, p0.y + strip_y - pad), faint, 1.0f);
    dl->AddLine(ImVec2(p0.x + pad, p0.y + strip_y - pad * 0.4f), ImVec2(p1.x - pad, p0.y + strip_y - pad * 0.4f), faint, 1.0f);
    dl->AddText(ImVec2(p0.x + pad, p0.y + strip_y), ink, view.repairs_always ? "WHILE YOU DRIVE" : "WHILE THE REPAIR BOX SHOWS", nullptr);

    const float gx = p0.x + pad, gy = p0.y + pad + title_h;
    if (view.rotary)
    {
        // v0.42.0/v0.43.0: one group, in the order a driver uses them: move the light left or right (buttons or a knob), then confirm.
        static constexpr int kGroup[3] = {kMoveLeftAction, kMoveRightAction, kConfirmAction};
        for (int i = 0; i < 3; ++i)
        {
            const ImVec2 a(gx + static_cast<float>(i) * (bw + gap), gy);
            draw_box(dl, a, ImVec2(a.x + bw, a.y + bh), kGroup[i], view.box[static_cast<size_t>(kGroup[i])], view.seconds, nullptr, out);
        }
        if (!view.pressed.empty())
        {
            const ImVec2 at(gx, gy + bh + gap);
            const float w = draw_name(dl, at, col(kOrange.x, kOrange.y, kOrange.z, 1.0f), view.pressed);
            dl->AddText(ImVec2(at.x + w, at.y), col(kOrange.x, kOrange.y, kOrange.z, 1.0f), " is pressed", nullptr);
        }
        else
            dl->AddText(ImVec2(gx, gy + bh + gap), col(1.0f, 1.0f, 1.0f, 0.35f), "Your Up / Down / Left / Right still work too.", nullptr);
    }
    else
    {
        static constexpr int column[4] = {1, 1, 0, 2}, row[4] = {0, 2, 1, 1};     // up, down, left, right
        for (int i = 0; i < 4; ++i)
        {
            const ImVec2 a(gx + static_cast<float>(column[i]) * (bw + gap), gy + static_cast<float>(row[i]) * (bh + gap));
            draw_box(dl, a, ImVec2(a.x + bw, a.y + bh), i, view.box[static_cast<size_t>(i)], view.seconds, nullptr, out);
        }
        const ImVec2 mid(gx + 1.5f * bw + gap, gy + 1.5f * bh + gap);
        if (!view.pressed.empty())
        {
            name_centred(dl, ImVec2(mid.x, mid.y - fs * 0.55f), col(kOrange.x, kOrange.y, kOrange.z, 1.0f), view.pressed, bw);
            text_centred(dl, ImVec2(mid.x, mid.y + fs * 0.55f), col(1.0f, 1.0f, 1.0f, 0.50f), "is pressed");
        }
        else
            text_centred(dl, mid, col(1.0f, 1.0f, 1.0f, 0.35f), "press to try");
    }

    const ImVec2 pit(p0.x + pit_x, gy + pit_y);
    draw_box(dl, pit, ImVec2(pit.x + bw, pit.y + bh), kPitAction, view.box[kPitAction], view.seconds, help_text(kPitAction, view), out, true);
    text_centred(dl, ImVec2(pit.x + bw * 0.5f, pit.y + bh + fs * 0.75f), col(1.0f, 1.0f, 1.0f, 0.50f), "Use the same button");
    text_centred(dl, ImVec2(pit.x + bw * 0.5f, pit.y + bh + fs * 1.85f), col(1.0f, 1.0f, 1.0f, 0.50f), "as Request Pitstop");
    text_centred(dl, ImVec2(pit.x + bw * 0.5f, pit.y + bh + fs * 2.95f), col(1.0f, 1.0f, 1.0f, 0.50f), "in AMS2.");
    const ImVec2 rel(pit.x, pit.y + bh + words_h);
    // v1.1.26: only when there is a pit button; its space stays, so nothing jumps.
    if (const Box &box = view.box[kPitAction]; !box.button[0].empty() || !box.button[1].empty() || box.waiting == 1)
        draw_release_box(dl, rel, ImVec2(rel.x + bw, rel.y + release_h), view.box[kPitAction], view.seconds, out);

    const ImVec2 dmg(gx, p0.y + strip_y + title_h);
    draw_box(dl, dmg, ImVec2(dmg.x + bw, dmg.y + bh), kDamageAction, view.box[kDamageAction], view.seconds, help_text(kDamageAction, view), out);
    const float tx = dmg.x + bw + 2.0f * gap;
    dl->AddText(ImVec2(tx, dmg.y + fs * 0.9f), col(1.0f, 1.0f, 1.0f, 0.60f), "Repairs: switches repairs on or off.", nullptr);
    dl->AddText(ImVec2(tx, dmg.y + fs * 2.2f), col(1.0f, 1.0f, 1.0f, 0.60f), view.repairs_always ? "Works at any time while you drive." : "Works while the repair box shows (pit stop, damaged car).", nullptr);
    dl->AddText(ImVec2(tx, dmg.y + fs * 3.5f), col(1.0f, 1.0f, 1.0f, 0.40f), !view.hides_buttons ? "The game gets the button too."
        : view.repairs_always ? "The game won't get this button while you drive." : "The rest of the time the button is the game's.", nullptr);

    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(size);
    // v1.1.26: ReShade reads the keyboard too while its menu is open.
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Keyboard keys can also move around in this ReShade menu while it's open. They don't while you drive.");
    ImGui::PopTextWrapPos();

    // Always the same height, so that nothing below jumps.
    ImGui::AlignTextToFramePadding();
    const ImVec4 tone = view.tone == Tone::good ? kGreen : view.tone == Tone::ask ? kYellow : ImVec4(0.75f, 0.75f, 0.75f, 1.0f);
    ImGui::TextColored(tone, "%s", view.message.c_str());
    ImGui::TextColored(kYellow, "%s", view.warning.c_str());   // two lines always, so that nothing below jumps
    return out;
}
