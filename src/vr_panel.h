// EasyPit: the fuel bar and the tyre menu in the headset (VR plan A).
//
// A small DLL of its own (EasyPitVR.dll, next to the add-on) draws them with its own Dear ImGui into a D3D11 texture and shows
// it as a SteamVR overlay, fixed low in front of the driver. Its own DLL because the add-on's ImGui is ReShade's, which can not draw
// into a texture of ours. The add-on loads it only when the box is on and SteamVR is already in the game, and calls it only from its
// timer thread (the one that runs while the game shows its picture in the headset). The DLL never loads SteamVR itself.
#pragma once

#include "fuel_bar.h"
#include "layout.h"
#include "tyre_menu.h"
#include "tyre_menu_draw.h"

namespace pitmod::vr_panel
{
    struct Frame
    {
        const FuelBar::View *bar = nullptr;     // nullptr = no fuel bar
        const TyreMenu *menu = nullptr;
        tyre_menu_draw::Result result = tyre_menu_draw::Result::preview;
        const char *ok_note = "";
        const char *tyres_now = "";
        float alpha_bar = 0.9f, alpha_menu = 0.9f;
        float dt = 1.0f / 30;                   // seconds since the last frame
        // Where the tyre menu is, from the eyes at the last recentre (the fuel bar is fixed straight ahead).
        float menu_x_m = 0.0f;                  // left (-) or right (+)
        float menu_y_m = -0.45f;                // down (-) or up (+)
        float menu_z_m = 0.9f;                  // ahead
    };

    // Results, for the log.
    enum Status : int { shown = 0, no_steamvr = 1, no_overlay_interface = 2, overlay_failed = 3, no_d3d = 4, texture_failed = 5 };   // 100 + n: SteamVR refused the pixels with EVROverlayError n

    // Exported by EasyPitVR.dll as "pitmod_vr_frame", "pitmod_vr_submit" and "pitmod_vr_hide". frame lays out (reads the add-on's
    // state, so under its tick lock); submit draws it and gives it to SteamVR, and must run without that lock.
    using FrameFn = int(__cdecl *)(const Frame *f);
    using SubmitFn = int(__cdecl *)();
    using HideFn = void(__cdecl *)();
}
