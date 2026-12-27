// EasyPit: "Your buttons" in the tab "Controls", drawn like our menu in the game: the cross of boxes for Up, Down, Left and Right
// in the same places, and a box for the pit button. Each box shows its buttons (two places: the second with the small "+"), lights up
// while one of them (or the D-pad that way) is pressed, and a click on it picks another button.
// Only draws and tells what was clicked. Pictures of it, and clicks on them: tools/preview.cpp.
#pragma once

#include <array>
#include <string>

#include "wheel_layout.h"

namespace pitmod::binds_draw
{
    enum class Tone { none, good, ask };
    struct Box
    {
        std::array<std::string, kSlots> button;              // "Btn 36", "Cross Up (5)"; "" = none
        std::string note;                                    // the device, or "not connected"; "" = nothing
        bool connected = true;
        bool lit = false;                                    // pressed now
        int waiting = -1;                                    // the place that waits for the driver's button, -1 = none
        std::string also;                                    // "+ D-pad Up": what moves it without any setup
    };
    struct View
    {
        std::array<Box, kActions> box;                       // in the order of kActionNames
        int seconds = 0;                                     // left to press one
        std::string pressed;                                 // what is pressed now, in the middle of the cross
        std::string message;
        Tone tone = Tone::none;
        std::string warning;                                 // "Button 5 was on Down, now moved to Up. ...", in yellow below; "" = none
        // v0.43.0: false = Buttons (the cross), true = Rotary (Move left, Move right, Confirm in one row). The pit button is in both,
        // with its second place as a small "Custom release button" box under it.
        bool rotary = false;
        bool repairs_always = false;                         // v1.1.19: "Repair box: Always": the Repairs button works all the time while driving
        bool hides_buttons = true;                           // "Hide menu buttons from the game": the game does not get a button while it is ours
    };
    struct Out
    {
        int pick = -1, pick_slot = 0;                        // the box (or its "+") that was clicked
        int clear = -1, clear_slot = 0;                      // the x that was clicked
    };
    // In the window that is open now. max_width > 0: the boxes get narrower to fit (down to 70%), the text keeps its size.
    Out draw(const View &view, float max_width = 0.0f);
    float natural_width();                                   // its width without max_width
}
