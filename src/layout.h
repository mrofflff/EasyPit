// EasyPit: where the fuel bar and the tyre menu are, how big, and how dark their background is.
//
// Pure C++, no game, Windows or ImGui dependency, tested offline (tests/test_layout.cpp).
//
// A place is stored as two fractions of the FREE space of the screen (the screen minus the element): 0 = left / top edge,
// 1 = right / bottom edge, 0.5 = centred. So a stored place is never off the screen, and it means the same on another resolution and
// with another scale. "Screen" is any canvas: for VR the same values can be used on the panel in the headset.
//
// An element the driver never moved has no stored place (kNotMoved) and follows the rule from before v0.18.0: a number of
// pixels from the bottom, in the middle or at the right. That also keeps a gap set with the old sliders.
#pragma once

namespace pitmod::layout
{
    struct Size
    {
        float w = 0, h = 0;
    };
    struct Rect
    {
        float x = 0, y = 0, w = 0, h = 0;
        bool empty() const { return !(w > 0 && h > 0); }
    };

    constexpr float kNotMoved = -1.0f;
    constexpr float kMinScale = 0.5f, kMaxScale = 2.0f;

    struct Element
    {
        float x = kNotMoved, y = kNotMoved;   // fractions of the free space
        float scale = 1.0f;
        float alpha = 0.9f;                   // of the background: 0 = none, 1 = solid

        bool moved() const { return x >= 0.0f && y >= 0.0f; }
        bool operator==(const Element &) const = default;
    };

    // The place from before v0.18.0.
    struct OldPlace
    {
        bool right = false;                   // at the right edge, else in the middle
        float margin = 0;                     // pixels from the right edge
        float bottom = 0;                     // pixels from the bottom edge
    };

    // Values from ReShade.ini: whatever is in there, this is something usable. A half or odd place counts as not moved.
    Element checked(Element e, float default_alpha);

    // The scale to draw with, so an element of this size (at scale 1) fits on the screen.
    float fit_scale(float scale, Size at_1, Size screen);

    Rect clamp(Rect r, Size screen);          // onto the screen; what is too big is centred
    Rect place(const Element &e, const OldPlace &old, Size size, Size screen);
    // Puts the element where r is (onto the screen). place() then gives the same rectangle, up to rounding to whole pixels.
    void move_to(Element &e, Rect r, Size screen);

    // v1.1.14, the grid of the edit mode: lines every px pixels, counted from the middle of the screen. On: the middle of a dragged element
    // jumps from line to line, so also exactly to the middle of the screen; dragged against an edge it still goes all the way.
    struct Grid
    {
        bool on = false;
        int px = 40;
    };
    constexpr int kMinGrid = 10, kMaxGrid = 200;
    Rect snap(Rect r, Size screen, const Grid &grid);
    int grid_line_step(int px);                // between the lines that are drawn: a multiple of px, never closer than 20 pixels
    struct Centred
    {
        bool x = false, y = false;
    };
    Centred centred(Rect r, Size screen);      // up to the rounding to whole pixels

    // Sliding in and out, shown = 0 to 1. Close to the left or right edge: from outside the screen. Elsewhere: a short way, while fading.
    struct Slide
    {
        float dx = 0, alpha = 1;
    };
    Slide slide(Rect r, Size screen, float shown);
}
