// EasyPit (v1.1.0): the car from above in the "Damage" tab, in the style of "Your buttons" (binds_draw). Every part is a box: its live
// damage as a colour (green to red) and in %, and when the crew repairs it. A click on a box picks it. The aero is one part, as the
// shared memory has one number for it: the front wing, the body and the rear wing are one box. Engine and brakes are shown greyed: the
// game decides about them. Only draws and tells what was clicked. Pictures of it: tools/preview.cpp.
#pragma once

#include <string>

#include <imgui.h>

#include "layout.h"

namespace pitmod::damage_draw
{
    constexpr int kAero = 0, kSuspension = 1, kEngine = 5, kBrake = 6, kParts = 10;     // suspension and brakes: FL FR RL RR
    const char *name(int part);

    struct Part
    {
        float damage = -1;              // 0..1, -1 = not in the car
        std::string setting;            // "Auto, from 50%"; "" = the game decides, greyed
    };
    struct View
    {
        Part part[kParts];
        int selected = kAero;
        bool on = false;                // the settings count now (repairs ON, with custom limits); else they are dimmed
    };
    int draw(const View &view);         // in the window that is open now; the part that was clicked, -1 = none

    // The small Auto damage box on the screen (v1.1.4, on button_widget): a car with a wrench over OFF and ON. Green = repairs on, crossed
    // out = off, dark = nothing is damaged. alert: blinks yellow-orange, like a warning light in a car. works = false: grey and neither
    // chosen, the crew can't be told anything here. t: seconds, for the blinking. Returns where it is (empty when it is not shown).
    constexpr float kBoxAlpha = 0.88f, kBoxX = 0.985f, kBoxY = 0.30f;     // unless the driver moved it: at the right, above the middle
    struct Switch
    {
        bool visible = false, on = false, damaged = false, alert = false;
        bool works = true;
        float level = 1;                // v1.1.18: of the whole box, for fading out: 1 = there, 0 = gone
    };
    constexpr double kBlinkS = 0.9;
    inline bool blink_on(double t) { return t - kBlinkS * static_cast<double>(static_cast<long long>(t / kBlinkS)) < kBlinkS * 0.5; }
    void draw_box(ImDrawList *dl, ImVec2 at, float scale, float alpha, const Switch &view, double t);     // only the picture (scale 1.0 = 90 x 76)
    layout::Rect box(const Switch &view, const layout::Element &where, double t);
}
