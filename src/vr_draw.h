// EasyPit (v1.1.11): the two pictures and the sliders of the VR tab. Above: what the driver sees from the seat, to drag a box left / right
// and up / down as on the flat screen. Below: the car from above, to drag a box closer or further away. The car and the driver are black
// and white, only the boxes have colours. Only draws and changes the places it is given. Pictures of it: tools/preview.cpp.
#pragma once

#include "vr_layout.h"

namespace pitmod::vr_draw
{
    struct State
    {
        vr_layout::Layout layout = vr_layout::standard();
        int selected = vr_layout::bar;
        bool grid = true;               // lines shown, and a moved box jumps from line to line
        int grid_cm = 5;
        double lit_box = -10, lit_grid = -10;   // ImGui time of the last change: the lines it is on, or the whole grid, light up
        double lit_size = -10;          // and its name shows the size in %
    };
    constexpr int kMinGrid = 1, kMaxGrid = 20;
    constexpr double kLitS = 0.8;       // how long the lines stay lit

    // In the window that is open now. True when something has to be saved: a drag or a slider was let go, or a button was pressed.
    bool draw(State &s);
}
