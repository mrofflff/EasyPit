// EasyPit: EasyPitVR.dll, see vr_panel.h.
#include <d3d11.h>
#include <wrl/client.h>

#include <cstdio>

#include <imgui.h>
#include <backends/imgui_impl_dx11.h>
#include <openvr.h>

#include "fuel_bar_draw.h"
#include "vr_panel.h"

using Microsoft::WRL::ComPtr;

namespace
{
    // One texture of kW x kH pixels, three overlays that each show a part of it: the fuel bar the top half, the tyre menu the bottom
    // half, the damage box the top right corner (the bar is 640 pixels wide in the middle, so the corner is free). Each is placed from
    // the seated centre (the eyes at the last recentre) and faces them. It stays in place like a dash display.
    constexpr UINT kW = 960, kH = 960;
    constexpr float kMetresPerPixel = 0.8f / 960.0f;    // at 1 m ahead and size 1
    constexpr float kMenuGrow = 1.0f / 0.85f;           // the menu was made to be seen at 0.85 m (vr_layout::extent has it in)
    constexpr float kDamageScale = 1.5f;                // drawn bigger than the others, to be sharp
    constexpr float kBarMiddle = 120.0f;                // pixels from the top: the middle of a usual bar, fixed so that it never jumps

    namespace vl = pitmod::vr_layout;
    // A part of the texture, and in it the middle of the box, in pixels.
    struct Part
    {
        float x = 0, y = 0, w = 1, h = 1, mid_x = 0, mid_y = 0;
        float metres = kMetresPerPixel;                 // of a pixel at 1 m ahead, size 1
        bool operator==(const Part &) const = default;
    };
    struct Panel
    {
        vr::VROverlayHandle_t handle = vr::k_ulOverlayHandleInvalid;
        Part part, part_set;
        vl::Place place, place_set;
        bool fresh = true;                              // nothing of it is set in SteamVR yet
        bool wanted = false, visible = false;
    };
    Panel g_panel[vl::kBoxes];
    constexpr const char *kKeys[vl::kBoxes] = {"ams2pitmod.panel", "ams2pitmod.menu", "ams2pitmod.damage"};
    constexpr const char *kTitles[vl::kBoxes] = {"EasyPit", "EasyPit menu", "EasyPit damage"};

    void forget_overlays()                              // SteamVR is gone or another one: its handles mean nothing any more
    {
        for (Panel &p : g_panel)
        {
            p.handle = vr::k_ulOverlayHandleInvalid;
            p.fresh = true;
            p.visible = false;
        }
    }

    vr::IVROverlay *g_ovl = nullptr;
    ComPtr<ID3D11Device> g_dev;
    ComPtr<ID3D11DeviceContext> g_ctx;
    // Two textures, drawn in turn, so SteamVR never reads the one being drawn (blinking with SetOverlayRaw in v0.24.4).
    // Shared (D3D11_RESOURCE_MISC_SHARED), the way SteamVR wants a texture from another device; v0.24.1 had none and crashed the driver.
    ComPtr<ID3D11Texture2D> g_tex[2];
    ComPtr<ID3D11RenderTargetView> g_rtvs[2];
    int g_next = 0;
    bool g_imgui = false;
    int g_failed = -1;   // a step that failed for good: do not try again every frame

    // SteamVR's side: the overlay interface and our overlays. Only from pitmod_vr_submit (without the add-on's lock).
    int start_vr()
    {
        if (g_failed >= 0)
            return g_failed;
        // Only a SteamVR the game has already started. Never load it ourselves.
        const HMODULE api = GetModuleHandleW(L"openvr_api.dll");
        if (api == nullptr)
            return pitmod::vr_panel::no_steamvr;   // may come later, try again
        // Asked again every frame: when the game shuts SteamVR down (at quit) the old pointer is gone (crash in v0.24.0).
        using GetFn = void *(VR_CALLTYPE *)(const char *, vr::EVRInitError *);
        const auto get = reinterpret_cast<GetFn>(GetProcAddress(api, "VR_GetGenericInterface"));
        vr::EVRInitError e = vr::VRInitError_None;
        vr::IVROverlay *now = get != nullptr ? static_cast<vr::IVROverlay *>(get(vr::IVROverlay_Version, &e)) : nullptr;
        if (now == nullptr || e != vr::VRInitError_None)
        {
            g_ovl = nullptr;
            forget_overlays();
            return pitmod::vr_panel::no_overlay_interface;   // SteamVR not ready yet, or gone: try again
        }
        if (now != g_ovl)
            forget_overlays();
        g_ovl = now;
        for (int i = 0; i < vl::kBoxes; ++i)
            if (g_panel[i].handle == vr::k_ulOverlayHandleInvalid && g_ovl->FindOverlay(kKeys[i], &g_panel[i].handle) != vr::VROverlayError_None &&
                g_ovl->CreateOverlay(kKeys[i], kTitles[i], &g_panel[i].handle) != vr::VROverlayError_None)
                return g_failed = pitmod::vr_panel::overlay_failed;
        return pitmod::vr_panel::shown;
    }

    // Tells SteamVR which part of the texture a panel shows and where it is, when that changed.
    void place(Panel &p)
    {
        if (!p.fresh && p.part == p.part_set && p.place == p.place_set)
            return;
        const Part &q = p.part;
        const vr::VRTextureBounds_t bounds{q.x / kW, q.y / kH, (q.x + q.w) / kW, (q.y + q.h) / kH};
        const vl::Pose pose = vl::pose(p.place, (q.mid_x - q.x - q.w * 0.5f) * q.metres, (q.y + q.h * 0.5f - q.mid_y) * q.metres);
        vr::HmdMatrix34_t m;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                m.m[r][c] = pose.m[r][c];
        g_ovl->SetOverlayTextureBounds(p.handle, &bounds);
        g_ovl->SetOverlayWidthInMeters(p.handle, q.w * q.metres * pose.grow);
        g_ovl->SetOverlayTransformAbsolute(p.handle, vr::TrackingUniverseSeated, &m);
        p.part_set = p.part;
        p.place_set = p.place;
        p.fresh = false;
    }

    // The VR tab is open and this box is the chosen one: an outline and its name, above or below it, inside its part of the texture.
    void mark(int box, const pitmod::layout::Rect &r, const vl::Place &p)
    {
        if (r.empty())
            return;
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        dl->AddRect(ImVec2(r.x + 1.5f, r.y + 1.5f), ImVec2(r.x + r.w - 1.5f, r.y + r.h - 1.5f), IM_COL32_WHITE, 8.0f, 0, 3.0f);
        char text[64];
        const int cm = static_cast<int>(p.depth * 100.0f + 0.5f);
        if (box == vl::damage)                          // small: no room for its name
            std::snprintf(text, sizeof(text), "%d cm", cm);
        else
            std::snprintf(text, sizeof(text), "%s, %d cm", vl::kNames[box], cm);
        const ImVec2 z = ImGui::CalcTextSize(text);
        const float w = z.x + 14, h = z.y + 6, x = r.x + (r.w - w) * 0.5f, y = box == vl::menu ? r.y - h - 4 : r.y + r.h + 4;
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32_WHITE, 3.0f);
        dl->AddText(ImVec2(x + 7, y + 3), IM_COL32(17, 17, 17, 255), text);
    }

    // Our own device and ImGui. No SteamVR call in here, so it is safe under the add-on's lock.
    int start_d3d()
    {
        if (g_failed >= 0)
            return g_failed;
        if (GetModuleHandleW(L"openvr_api.dll") == nullptr)
            return pitmod::vr_panel::no_steamvr;
        if (!g_dev)
        {
            if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx)))
                return g_failed = pitmod::vr_panel::no_d3d;
            D3D11_TEXTURE2D_DESC d{kW, kH, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0,
                D3D11_RESOURCE_MISC_SHARED};
            for (int i = 0; i < 2; ++i)
                if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &g_tex[i])) || FAILED(g_dev->CreateRenderTargetView(g_tex[i].Get(), nullptr, &g_rtvs[i])))
                    return g_failed = pitmod::vr_panel::texture_failed;
        }
        if (!g_imgui)
        {
            ImGui::CreateContext();
            ImGui::GetIO().IniFilename = nullptr;
            ImGui::GetIO().LogFilename = nullptr;
            if (!ImGui_ImplDX11_Init(g_dev.Get(), g_ctx.Get()))
                return g_failed = pitmod::vr_panel::no_d3d;
            g_imgui = true;
        }
        return pitmod::vr_panel::shown;
    }
}

extern "C" __declspec(dllexport) int __cdecl pitmod_vr_frame(const pitmod::vr_panel::Frame *f)
{
    if (const int r = start_d3d(); r != pitmod::vr_panel::shown)
        return r;
    namespace pl = pitmod::layout;
    // Fixed places on the texture: the bar at the top and the menu at the bottom, both in the middle, the damage box in the top right corner.
    pl::Element menu_at{.x = 0.5f, .y = 1.0f, .scale = 1.0f, .alpha = f->alpha_menu};
    pl::Element bar_at{.x = 0.5f, .y = 0.0f, .scale = 1.0f, .alpha = f->alpha_bar};
    pl::Element damage_at{.x = 1.0f, .y = 0.0f, .scale = kDamageScale, .alpha = f->alpha_damage};
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
    io.DeltaTime = f->dt > 0.0f ? f->dt : 1.0f / 30;
    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    pl::Rect shown[vl::kBoxes];
    if (f->menu != nullptr)
        shown[vl::menu] = pitmod::tyre_menu_draw::draw(*f->menu, menu_at, 0, f->result, f->ok_note != nullptr ? f->ok_note : "", f->tyres_now != nullptr ? f->tyres_now : "");
    if (f->bar != nullptr)
        shown[vl::bar] = pitmod::fuel_bar_draw::draw(*f->bar, bar_at, 0);
    shown[vl::damage] = pitmod::damage_draw::box(f->damage, damage_at, f->time);
    constexpr float kHalf = kH * 0.5f, kMid = kW * 0.5f;
    // The bar's part ends left of the damage box's corner, and as far from the left, so its middle is the bar's.
    g_panel[vl::bar].part = {160.0f, 0, kW - 320.0f, kHalf, kMid, kBarMiddle, kMetresPerPixel};
    {
        // The menu's own middle is taken when it opens and kept: it may grow a line while it is open.
        static bool open = false;
        static float mid_y = kH - 93.0f;
        const pl::Rect &r = shown[vl::menu];
        if (!r.empty() && (!open || f->marked >= 0))
            mid_y = r.y + r.h * 0.5f;
        open = !r.empty();
        g_panel[vl::menu].part = {0, kHalf, kW, kHalf, kMid, mid_y, kMetresPerPixel * kMenuGrow};
    }
    if (const pl::Rect &r = shown[vl::damage]; !r.empty())
    {
        const float x = r.x, w = kW - r.x;              // with room under it for its label
        g_panel[vl::damage].part = {x, 0, w, r.h + 28.0f, r.x + r.w * 0.5f, r.y + r.h * 0.5f, vl::extent(vl::damage).w / r.w};
    }
    // The bar and the menu slide out after their last moment, so their panels stay as long as frames come. The damage box just goes.
    g_panel[vl::bar].wanted = f->bar != nullptr;
    g_panel[vl::menu].wanted = f->menu != nullptr;
    g_panel[vl::damage].wanted = !shown[vl::damage].empty();
    for (int i = 0; i < vl::kBoxes; ++i)
        g_panel[i].place = f->places.at[i];
    if (f->marked >= 0 && f->marked < vl::kBoxes)
        mark(f->marked, shown[f->marked], f->places.at[f->marked]);
    ImGui::Render();
    return pitmod::vr_panel::shown;
}

// Part two, called WITHOUT the add-on's tick lock: SteamVR may wait for the game's thread here, and that thread may wait for the
// lock (the game froze when track loading began in v0.25.0). Draws what pitmod_vr_frame laid out and hands it to SteamVR.
extern "C" __declspec(dllexport) int __cdecl pitmod_vr_submit()
{
    if (!g_imgui || ImGui::GetDrawData() == nullptr)
        return pitmod::vr_panel::no_d3d;
    if (const int r = start_vr(); r != pitmod::vr_panel::shown)
        return r;
    const float clear[4] = {0, 0, 0, 0};
    ID3D11RenderTargetView *rtv = g_rtvs[g_next].Get();
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->ClearRenderTargetView(rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_ctx->Flush();
    vr::Texture_t t{g_tex[g_next].Get(), vr::TextureType_DirectX, vr::ColorSpace_Auto};
    g_next ^= 1;
    for (Panel &p : g_panel)
    {
        if (!p.wanted)
        {
            if (p.visible)
                g_ovl->HideOverlay(p.handle);
            p.visible = false;
            continue;
        }
        place(p);
        if (const vr::EVROverlayError err = g_ovl->SetOverlayTexture(p.handle, &t); err != vr::VROverlayError_None)
        {
            // SteamVR restarted behind the same interface pointer: our handles are from before. Made again on the next frame.
            if (err == vr::VROverlayError_UnknownOverlay || err == vr::VROverlayError_InvalidHandle)
                forget_overlays();
            return 100 + static_cast<int>(err);
        }
        if (!p.visible)
            p.visible = g_ovl->ShowOverlay(p.handle) == vr::VROverlayError_None;
    }
    return pitmod::vr_panel::shown;
}

extern "C" __declspec(dllexport) void __cdecl pitmod_vr_hide()
{
    for (Panel &p : g_panel)
    {
        if (g_ovl != nullptr && p.handle != vr::k_ulOverlayHandleInvalid && p.visible)
            g_ovl->HideOverlay(p.handle);
        p.visible = false;
    }
}
