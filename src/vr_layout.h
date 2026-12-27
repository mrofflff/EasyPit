// EasyPit (v1.1.11): where the fuel bar, the tyre menu and the damage box are in the headset. Pure C++, tested offline
// (tests/test_vr_layout.cpp).
//
// A place is a direction, a depth and a size. The direction is what the driver sees: how far to the right and up, in metres at 1 m
// ahead. The depth moves a box along that line, and its real size grows with it: it stays at the same spot and looks as big as before,
// only how far away it seems changes. (Until v1.1.10 it was x / y / z: another distance also moved and resized the menu.)
#pragma once

namespace pitmod::vr_layout
{
    enum Box : int { bar = 0, menu = 1, damage = 2, kBoxes = 3 };
    constexpr const char *kNames[kBoxes] = {"Fuel bar", "Tyre menu", "Repair box"};

    struct Place
    {
        float right = 0, up = 0;        // metres at 1 m ahead of the eyes (as they were at the last SteamVR recentre)
        float depth = 1;                // metres ahead
        float size = 1;                 // 1 = as made
        bool operator==(const Place &) const = default;
    };
    struct Layout
    {
        Place at[kBoxes];
    };

    constexpr float kMaxRight = 0.75f, kMinUp = -0.55f, kMaxUp = 0.45f;     // of a box's middle
    constexpr float kMinDepth = 0.4f, kMaxDepth = 2.0f, kMinSize = 0.5f, kMaxSize = 2.0f;

    // What the pictures and the sliders of the VR tab allow is above. A place from before v1.1.11 could be outside that, for example far
    // down on the dash: it is kept as it is until the driver moves the box.
    constexpr float kKeptRight = 3.5f, kKeptDown = -3.8f, kKeptUp = 1.5f, kKeptNear = 0.3f, kKeptSmall = 0.4f, kKeptBig = 3.0f;

    // How big a box looks at size 1: metres at 1 m ahead.
    struct Extent
    {
        float w = 0, h = 0;
    };
    Extent extent(int box);

    Place standard(int box);                            // the default: bar ahead, menu to the left, damage box to the right
    Layout standard();
    Place checked(Place p, int box);                    // whatever is in ReShade.ini, this is something usable
    // The tyre menu's place in ReShade.ini of v1.1.10 and before (cm from the eyes): the menu looks the same as it did there.
    Place from_old_menu(int x_cm, int y_cm, int z_cm);
    constexpr int kOldMenuCm[3] = {-25, 0, 85};         // where it was when the driver never moved it
    Place old_bar();                                    // where the fuel bar was then (it could not be moved)

    float snap(float metres, int grid_cm);              // to the nearest line of the grid; grid_cm 0 = no grid
    inline bool centred(const Place &p) { return p.right < 0.0005f && p.right > -0.0005f; }

    // For SteamVR: a flat picture whose middle is at the place, turned to face the eyes and never tipped to one side. x right, y up,
    // z backwards; the columns are the picture's right, its up, its front and its middle. off_right / off_up: how far the box's middle
    // is from the picture's own middle, in metres at 1 m ahead and size 1. grow: the real width is this times the width at 1 m, size 1.
    struct Pose
    {
        float m[3][4] = {};
        float grow = 1;
    };
    Pose pose(const Place &p, float off_right = 0, float off_up = 0);
}
