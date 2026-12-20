// EasyPit: edit mode for the layout. While it is on, the fuel bar and the tyre menu are shown with sample content (monitor.cpp),
// and this part draws an outline with a name on each of them, lets the mouse drag them, and draws the "Layout" settings.
// The mouse only works while the ReShade overlay is open, so closing that ends the edit mode (monitor.cpp).
#pragma once

#include "fuel_bar.h"
#include "layout.h"
#include "tyre_menu.h"

namespace pitmod::layout_edit
{
    // Outline, name and dragging of one element that was just drawn at `rect`. True while its place changes.
    bool handle(const char *id, const char *name, layout::Element &e, layout::Rect rect, bool *dropped);
    // Size, background and reset, for the settings tab. True if something was changed and has to be saved. *reset: back to the default.
    bool settings(const char *id, const char *name, layout::Element &e, bool *reset);

    FuelBar::View sample_fuel();    // everything the bar can show, so it has its full size
    TyreMenu sample_menu();
}
