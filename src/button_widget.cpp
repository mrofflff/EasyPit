#include "button_widget.h"

#ifndef PITMOD_PREVIEW  // tools/preview.cpp draws with its own ImGui, without ReShade
#include <reshade.hpp>
#endif

namespace
{
    ImU32 col(float r, float g, float b, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); }
}

void pitmod::button_widget::draw_box(ImDrawList *dl, ImVec2 at, float scale, float alpha, ImU32 outline)
{
    const ImVec2 end(at.x + kW * scale, at.y + kH * scale);
    dl->AddRectFilled(at, end, col(0.06f, 0.065f, 0.075f, alpha), 10.0f * scale, 0);
    dl->AddRect(at, end, outline ? outline : col(1.0f, 1.0f, 1.0f, 0.12f), 10.0f * scale, 0, outline ? 2.5f * scale : 1.0f);
}

void pitmod::button_widget::draw_choices(ImDrawList *dl, ImVec2 at, float scale, std::initializer_list<const char *> words, int chosen, ImU32 colour, bool dim)
{
    const float n = static_cast<float>(words.size()), px = 13.0f * scale, f = px / ImGui::GetFontSize();
    float x = at.x + 0.5f * (kW - n * kChoiceW - (n - 1.0f) * kChoiceGap) * scale;
    const float y = at.y + kChoiceY * scale;
    int i = 0;
    for (const char *word : words)
    {
        const bool on = i++ == chosen;
        const ImVec2 a(x, y), b(x + kChoiceW * scale, y + kChoiceH * scale);
        dl->AddRectFilled(a, b, on ? col(0.28f, 0.30f, 0.34f, 0.95f) : col(0.16f, 0.17f, 0.19f, 0.90f), 6.0f * scale, 0);
        dl->AddRect(a, b, on ? colour : col(1.0f, 1.0f, 1.0f, 0.12f), 6.0f * scale, 0, on ? 2.5f * scale : 1.0f);
        const ImVec2 z = ImGui::CalcTextSize(word, nullptr, false, -1.0f);
        dl->AddText(ImGui::GetFont(), px, ImVec2((a.x + b.x - z.x * f) * 0.5f, (a.y + b.y - z.y * f) * 0.5f),
            !on ? kGrey : dim ? IM_COL32(0xd5, 0xd7, 0xda, 255) : IM_COL32_WHITE, word, nullptr, 0.0f, nullptr);
        x += (kChoiceW + kChoiceGap) * scale;
    }
}

void pitmod::button_widget::draw(ImDrawList *dl, ImVec2 at, float scale, const Look &look, const Symbol &symbol)
{
    draw_box(dl, at, scale, look.alpha, look.outline);
    symbol(dl, at, scale);
    draw_choices(dl, at, scale, look.words, look.chosen, look.colour, look.dim);
}
