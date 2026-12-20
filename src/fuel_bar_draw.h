// EasyPit: draws the in-box fuel bar (Step 8) with Dear ImGui. Reads the FuelBar view and changes nothing.
#pragma once

#include "fuel_bar.h"
#include "layout.h"

namespace pitmod::fuel_bar_draw
{
    constexpr float kAlpha = 0.90f;            // background, unless the driver chose another
    constexpr unsigned kBottomPx = 300;
    constexpr float kRepairBlinkS = 0.4f;      // v0.48.0: REPAIRING's outline after a press: on for the first half, 2.5 times a second
    inline bool repair_outline_on(double t) { return t - static_cast<double>(kRepairBlinkS) * static_cast<long long>(t / kRepairBlinkS) < kRepairBlinkS * 0.5; }        // gap to the bottom edge, as long as the bar was not moved
    // Call every overlay frame. Returns where the bar is (empty when it is not shown).
    layout::Rect draw(const FuelBar::View &view, const layout::Element &where, float bottom_px);
}
