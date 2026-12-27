// EasyPit (v1.1.4): the look of a small button on the screen, to start new ones from: a box with a symbol on top and a row of choices
// under it (OFF / ON), drawn like the tyre menu's boxes. First user: the Auto damage box (damage_draw::draw_box).
// Everything is given in pixels at 1080p and multiplied by one scale. Only draws. Pictures: tools/preview.cpp.
#pragma once

#include <functional>
#include <initializer_list>

#include <imgui.h>

namespace pitmod::button_widget
{
    constexpr float kW = 90.0f, kH = 76.0f;             // the outer box
    constexpr float kChoiceW = 36.0f, kChoiceH = 21.0f, kChoiceGap = 4.0f, kChoiceY = 47.0f;   // a choice; the row's top in the box

    // The state colours: symbol and chosen outline.
    constexpr ImU32 kGrey = IM_COL32(0x6d, 0x71, 0x78, 255), kGreyLine = IM_COL32(0x9a, 0x9d, 0xa2, 255);
    constexpr ImU32 kGreen = IM_COL32(0x43, 0xc9, 0x57, 255), kDarkGreen = IM_COL32(0x2c, 0x7a, 0x3a, 255);
    constexpr ImU32 kOrange = IM_COL32(0xff, 0x9e, 0x0d, 255), kDarkOrange = IM_COL32(0x5a, 0x3c, 0x10, 255), kDarkOrangeLine = IM_COL32(0x7a, 0x52, 0x16, 255);
    constexpr ImU32 kPanel = IM_COL32(15, 17, 19, 255); // the box's own colour, to cut a gap into a symbol

    // The outer box. outline: 0 = the thin white line, else a thick line in this colour.
    void draw_box(ImDrawList *dl, ImVec2 at, float scale, float alpha, ImU32 outline = 0);

    // The choices next to each other, centred under the symbol. chosen: its number, -1 = none. dim: the chosen word light grey, not white.
    void draw_choices(ImDrawList *dl, ImVec2 at, float scale, std::initializer_list<const char *> words, int chosen, ImU32 colour, bool dim);

    struct Look
    {
        std::initializer_list<const char *> words;
        int chosen = -1;
        ImU32 colour = kGreyLine;                       // outline of the chosen one
        bool dim = false;
        ImU32 outline = 0;                              // of the outer box
        float alpha = 1;                                // of its background
    };
    // Box, symbol, choices. symbol draws at `at` (the box's top left corner) in the same scale.
    using Symbol = std::function<void(ImDrawList *dl, ImVec2 at, float scale)>;
    void draw(ImDrawList *dl, ImVec2 at, float scale, const Look &look, const Symbol &symbol);
}
