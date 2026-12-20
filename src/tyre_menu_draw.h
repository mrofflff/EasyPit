// EasyPit: draws the tyre menu (Step 4) with ReShade's Dear ImGui overlay.
// A small panel, in the bottom-right corner unless the driver moved it, that slides in (ease-out, ~200 ms) when the menu opens and out when it
// closes. Visual only: it reads the TyreMenu state and never changes it.
#pragma once

#include "layout.h"
#include "tyre_menu.h"

namespace pitmod::tyre_menu_draw
{
    constexpr float kAlpha = 0.88f;            // background, unless the driver chose another
    constexpr unsigned kBottomPx = 140;        // gap to the bottom edge, as long as the menu was not moved
    // v0.40.0: a menu that was never moved (and whose old bottom gap is the default) sits roughly middle-left (on the other
    // side of the wheel from the rev counter, not at the left edge), no longer bottom right. As fractions of the free space (layout.h).
    // A place the driver chose, or an old bottom gap of their own, is kept.
    constexpr float kDefaultX = 0.15f, kDefaultY = 0.5f;
    // What happened to the confirmed tyre in the game (shown in the confirm message).
    // unavailable: this game version (or car) does not let the mod set tyres (build guard, tyre names).
    enum class Result { preview, pending, ok, failed, unavailable };
    constexpr const char *kUnavailable = "Tyre choice not available on this game version";
    // ok_note: shown under "... set", for example what happened to the fuel.
    // tyres_now: what a stop fits while nothing is picked ("no change"), shown at the top; "" = not shown.
    // Call every overlay frame. Returns where the menu is when it is not sliding (empty when it is not shown).
    layout::Rect draw(const TyreMenu &menu, const layout::Element &where, float bottom_px, Result result, const char *ok_note, const char *tyres_now = "");
}
