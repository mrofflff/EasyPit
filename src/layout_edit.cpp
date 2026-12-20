#include "layout_edit.h"

#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#ifndef PITMOD_PREVIEW
#include <reshade.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>

bool pitmod::layout_edit::handle(const char *id, const char *name, layout::Element &e, layout::Rect rect, bool *dropped)
{
    *dropped = false;
    if (rect.empty())
        return false;
    const ImGuiIO &io = ImGui::GetIO();
    const layout::Size screen{io.DisplaySize.x, io.DisplaySize.y};
    static ImVec2 grab;             // where in the element the mouse holds it; only one can be dragged at a time
    static bool moving = false;     // a click without a move must not store a place

    ImGui::SetNextWindowPos(ImVec2(rect.x, rect.y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(rect.w, rect.h), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    const bool open = ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking);
    ImGui::PopStyleVar(2);
    bool changed = false;
    if (open)
    {
        ImGui::InvisibleButton("drag", ImVec2(rect.w, rect.h), ImGuiButtonFlags_MouseButtonLeft);
        const bool active = ImGui::IsItemActive(), hot = active || ImGui::IsItemHovered(ImGuiHoveredFlags_None);
        const ImVec2 mouse = io.MousePos;
        if (ImGui::IsItemActivated())
        {
            grab = ImVec2(mouse.x - rect.x, mouse.y - rect.y);
            moving = false;
        }
        if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f))
            moving = true;
        if (active && moving)
        {
            const layout::Element before = e;
            layout::move_to(e, {mouse.x - grab.x, mouse.y - grab.y, rect.w, rect.h}, screen);
            changed = !(e == before);
        }
        if (ImGui::IsItemDeactivated())
        {
            *dropped = moving;
            moving = false;
        }
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImU32 c = active ? IM_COL32(255, 210, 60, 255) : hot ? IM_COL32(120, 210, 255, 255) : IM_COL32(60, 160, 230, 255);
        dl->AddRect(ImVec2(rect.x + 1.0f, rect.y + 1.0f), ImVec2(rect.x + rect.w - 1.0f, rect.y + rect.h - 1.0f), c, 0.0f, 0, 3.0f);
        char label[96];
        std::snprintf(label, sizeof(label), "%s: drag to move", name);
        const ImVec2 ts = ImGui::CalcTextSize(label);
        dl->AddRectFilled(ImVec2(rect.x, rect.y), ImVec2(rect.x + ts.x + 12.0f, rect.y + ts.y + 6.0f), c, 0.0f, 0);
        dl->AddText(ImVec2(rect.x + 6.0f, rect.y + 3.0f), IM_COL32(0, 0, 0, 255), label, nullptr);
    }
    ImGui::End();
    return changed;
}

bool pitmod::layout_edit::settings(const char *id, const char *name, layout::Element &e, bool *reset)
{
    bool changed = false;
    ImGui::PushID(id);
    ImGui::TextUnformatted(name);
    float percent = std::round(e.scale * 100.0f);
    if (ImGui::SliderFloat("Size", &percent, layout::kMinScale * 100.0f, layout::kMaxScale * 100.0f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp))
    {
        e.scale = std::round(percent) / 100.0f;
        changed = true;
    }
    float alpha = std::round(e.alpha * 100.0f);
    if (ImGui::SliderFloat("Background", &alpha, 0.0f, 100.0f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp))
    {
        e.alpha = std::round(alpha) / 100.0f;
        changed = true;
    }
    *reset = ImGui::Button("Reset to default");
    ImGui::PopID();
    return changed;
}

pitmod::FuelBar::View pitmod::layout_edit::sample_fuel()
{
    FuelBar::View v;
    v.visible = true;
    v.capacity = 93;
    v.arrived = 12;
    v.fuel = 48;
    v.now.quality = FuelModel::Quality::estimated;
    v.now.has_target = true;
    v.now.red_below = 47;
    v.now.green_above = 50;
    v.now.zone = FuelModel::Zone::yellow;
    v.finish_at = 49;
    v.flag_at = 50;          // v0.41: the flag where the green starts, the white box after it
    v.finish_box_from = 50;
    v.finish_box_to = 53;
    v.rain_at = 30;
    v.rain_minute = 12;
    v.per_minute = 2.0f;
    v.finish_minutes = 25;
    v.clock_minutes = 23.5f;   // v0.45: the race clock's 0:00, then the last lap to the flag
    std::snprintf(v.last_lap, sizeof(v.last_lap), "last lap");
    v.rain_minutes = 14;
    v.stop_s = 12.4f;
    std::snprintf(v.above, sizeof(v.above), "about 8.1 laps");
    std::snprintf(v.below, sizeof(v.below), "0.1 laps short of the finish");
    std::snprintf(v.note, sizeof(v.note), "Example");
    // The tallest the bar gets: the pit button pressed, with the countdown under it.
    FuelBar b;
    b.set_hint("Fuel stopped, changing tyres, 8 s left", false);
    v.hint_ready = false;
    std::snprintf(v.hint, sizeof(v.hint), "%s", b.view().hint);
    v.fuel_stopped = b.view().fuel_stopped;
    std::snprintf(v.stopped_detail, sizeof(v.stopped_detail), "%s", b.view().stopped_detail);
    return v;
}

pitmod::TyreMenu pitmod::layout_edit::sample_menu()
{
    TyreMenu m;
    TyreMenu::Inputs in;
    in.playing = in.guard_active = in.pit_requested = true;
    m.update(in, 0);
    m.press(DPadDir::up, 0);
    return m;
}
