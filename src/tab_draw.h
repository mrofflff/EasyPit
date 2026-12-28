#pragma once

// v1.1.15: the symbols of tab_icons.h next to the names in our settings page. Also used by tools/preview.cpp, so its picture shows
// what the page draws. Everything follows the font size (ReShade's FontScale).

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "shm_note.h"
#include "tab_icons.h"

namespace pitmod::tab_draw
{
    using Icon = void (*)(const tab_icons::Pen &);
    inline constexpr float kSize = 16.0f;                       // a symbol's grid
    inline const ImVec4 kWorkInProgress(1.0f, 0.82f, 0.10f, 1.0f);

    // v1.1.27: above the tabs, so on every one (shm_note.h).
    inline void top_note(TopNote note)
    {
        if (note == TopNote::none)
            return;
        ImGui::PushStyleColor(ImGuiCol_Text, kWorkInProgress);
        if (note == TopNote::shared_memory)
        {
            ImGui::TextWrapped("EasyPit can't read the game yet.");
            ImGui::TextWrapped("In AMS2, go to Options > System and set Shared Memory to \"Project CARS 2\".");
        }
        else
            ImGui::TextWrapped("No pit button set. Set one in Controls to leave the box early.");
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    inline float unit() { return ImGui::GetFontSize() / 13.0f; }

    // Three spaces in ReShade's own font; more if a narrow font is set there. room: from where the text starts to where the name may.
    inline std::string spaced(const char *name, float room)
    {
        const float space = std::max(ImGui::CalcTextSize(" ").x, 1.0f);
        const int n = std::clamp(static_cast<int>(std::ceil(room / space)), 3, 16);
        return std::string(static_cast<size_t>(n), ' ') + name;
    }

    // u: pixels per unit of the symbol's grid. A smaller one stays in the middle of the same place.
    inline void at(Icon icon, float x, float middle_y, float u)
    {
        x += (unit() - u) * kSize * 0.5f;
        icon({ImGui::GetWindowDrawList(), ImVec2(std::floor(x), std::floor(middle_y - kSize * 0.5f * u + 0.5f)), u, ImGui::GetColorU32(ImGuiCol_Text)});
    }

    inline void at(Icon icon, float x, float middle_y) { at(icon, x, middle_y, unit()); }

    // v1.1.17: a tab grows less than its font (the padding stays), so a symbol fits the tab's height: 2.5 px free above and below,
    // of which ImGui leaves 1 px outside the tab it draws. The headset is low enough as it is.
    inline float tab_unit(Icon icon, float tab_height)
    {
        return icon == tab_icons::vr_outline ? unit() : std::min(unit() * 0.875f, (tab_height - 5.0f) / kSize);
    }

    // BeginTabItem with a symbol. The text colour is the one that is set.
    inline bool tab(const char *name, Icon icon)
    {
        const float u = unit();
        const std::string label = spaced(name, (5.0f + kSize + 2.0f) * u - ImGui::GetStyle().FramePadding.x) + " ###tab" + name;
        const bool open = ImGui::BeginTabItem(label.c_str());
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        if (b.x > a.x && ImGui::IsItemVisible())                // a new tab has no place in its first frame
        {
            ImGui::GetWindowDrawList()->PushClipRect(a, b, true);
            at(icon, a.x + 5.0f * u, (a.y + b.y) * 0.5f, tab_unit(icon, b.y - a.y));
            ImGui::GetWindowDrawList()->PopClipRect();
        }
        return open;
    }

    // SeparatorText with a symbol.
    inline void section(const char *name, Icon icon)
    {
        ImGui::SeparatorText(spaced(name, (kSize + 2.0f) * unit()).c_str());
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        at(icon, a.x + ImGui::GetStyle().SeparatorTextPadding.x, (a.y + b.y) * 0.5f);
    }

    // The line at the top of a page that is not finished.
    inline void work_in_progress(const char *text)
    {
        const float u = unit(), h = ImGui::GetTextLineHeight();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_Text, kWorkInProgress);
        at(tab_icons::cone, p.x, p.y + h * 0.5f);
        ImGui::Dummy(ImVec2(kSize * u, h));
        ImGui::SameLine(0.0f, 5.0f * u);
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
    }

    // v1.1.20: a tick box for something that is not finished, not to be turned on blindly: the red road sign before a name in the normal
    // colour. A click on the name works too.
    inline bool warning_checkbox(const char *name, bool *on)
    {
        const std::string label = spaced(name, (kSize + 4.0f) * unit()) + "###warning" + name;
        const bool changed = ImGui::Checkbox(label.c_str(), on);
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        at(tab_icons::warning_triangle, a.x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x, (a.y + b.y) * 0.5f);
        return changed;
    }

    // The grey lines under "Repairs" in the tab Damage.
    inline void repairs_note()
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("You can leave this on. Your car is only repaired when it's damaged.\n"
                           "Turn it off to skip bodywork and suspension repairs.\n"
                           "Engine and brakes aren't included yet. The game repairs them as your pit setup says.");
        ImGui::PopStyleColor();
    }

    inline void checkered_flag(const tab_icons::Pen &d)
    {
        d.line({{2, 1}, {2, 15.4f}}, 1.5f);
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 4; ++col)
                if ((row + col) % 2 == 0)
                    d.rect(3.0f + 3.0f * col, 1.4f + 3.0f * row, 6.0f + 3.0f * col, 4.4f + 3.0f * row);
        d.box(3, 1.4f, 15, 10.4f, 0, 0.7f);
    }

    // The slider for the fuel after the finish: 0 is the checkered flag. In tenths of a lap, text: laps_text(*tenths). True: changed.
    inline bool extra_fuel(const char *name, int *tenths, const char *text)
    {
        const bool flag = *tenths == 0;
        const float width = ImGui::CalcItemWidth();
        const bool changed = ImGui::SliderInt(name, tenths, 0, 30, text, ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
        const float u = unit(), words = ImGui::CalcTextSize(text).x, left = (width - words) * 0.5f - (kSize + 5.0f) * u;
        if (flag && left > 0.0f)
        {
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            at(checkered_flag, a.x + left, (a.y + b.y) * 0.5f);
        }
        return changed;
    }
}
