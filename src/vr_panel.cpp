// EasyPit: EasyPitVR.dll, see vr_panel.h.
#include <d3d11.h>
#include <wrl/client.h>

#include <cmath>

#include <imgui.h>
#include <backends/imgui_impl_dx11.h>
#include <openvr.h>

#include "fuel_bar_draw.h"
#include "vr_panel.h"

using Microsoft::WRL::ComPtr;

namespace
{
    // The panel: kW x kH pixels, kWidthM wide. Placed from the seated centre (the eyes at the last recentre), tilted to face them.
    // It stays in place like a dash display; looking around does not move it. Height and distance come from the add-on's settings.
    // One texture, two overlays: the fuel bar is the top half (fixed straight ahead), the tyre menu the bottom half (placed by the driver).
    constexpr UINT kW = 960, kH = 960;
    constexpr float kWidthM = 0.8f;
    constexpr float kBarDown = 0.12f, kBarAhead = 1.0f;   // the bar: a little below the eyes, 1 m ahead
    float g_placed[3] = {1e9f, 1e9f, 1e9f};

    vr::IVROverlay *g_ovl = nullptr;
    vr::VROverlayHandle_t g_handle = vr::k_ulOverlayHandleInvalid;   // the fuel bar
    vr::VROverlayHandle_t g_menu_handle = vr::k_ulOverlayHandleInvalid;
    bool g_visible = false;
    ComPtr<ID3D11Device> g_dev;
    ComPtr<ID3D11DeviceContext> g_ctx;
    // Two textures, drawn in turn, so SteamVR never reads the one being drawn (blinking with SetOverlayRaw in v0.24.4).
    // Shared (D3D11_RESOURCE_MISC_SHARED), the way SteamVR wants a texture from another device; v0.24.1 had none and crashed the driver.
    ComPtr<ID3D11Texture2D> g_tex[2];
    ComPtr<ID3D11RenderTargetView> g_rtvs[2];
    int g_next = 0;
    bool g_imgui = false;
    int g_failed = -1;   // a step that failed for good: do not try again every frame

    float g_want[3] = {0.0f, -0.45f, 0.9f};   // the menu: x, y, z (m)

    // SteamVR's side: the overlay interface and our overlay. Only from pitmod_vr_submit (without the add-on's lock).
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
            g_handle = g_menu_handle = vr::k_ulOverlayHandleInvalid;
            g_visible = false;
            g_placed[0] = 1e9f;
            return pitmod::vr_panel::no_overlay_interface;   // SteamVR not ready yet, or gone: try again
        }
        if (now != g_ovl)
            g_handle = g_menu_handle = vr::k_ulOverlayHandleInvalid, g_visible = false, g_placed[0] = 1e9f;
        g_ovl = now;
        if (g_handle == vr::k_ulOverlayHandleInvalid)
        {
            if (g_ovl->FindOverlay("ams2pitmod.panel", &g_handle) != vr::VROverlayError_None &&
                g_ovl->CreateOverlay("ams2pitmod.panel", "EasyPit", &g_handle) != vr::VROverlayError_None)
                return g_failed = pitmod::vr_panel::overlay_failed;
            if (g_ovl->FindOverlay("ams2pitmod.menu", &g_menu_handle) != vr::VROverlayError_None &&
                g_ovl->CreateOverlay("ams2pitmod.menu", "EasyPit menu", &g_menu_handle) != vr::VROverlayError_None)
                return g_failed = pitmod::vr_panel::overlay_failed;
            g_ovl->SetOverlayWidthInMeters(g_handle, kWidthM);
            g_ovl->SetOverlayWidthInMeters(g_menu_handle, kWidthM);
            const vr::VRTextureBounds_t top{0, 0, 1, 0.5f}, bottom{0, 0.5f, 1, 1};
            g_ovl->SetOverlayTextureBounds(g_handle, &top);
            g_ovl->SetOverlayTextureBounds(g_menu_handle, &bottom);
            // The bar: fixed, tilted to face the eyes.
            const float a = -std::atan2(kBarDown, kBarAhead), c = std::cos(a), s = std::sin(a);
            vr::HmdMatrix34_t m = {{{1, 0, 0, 0}, {0, c, -s, -kBarDown}, {0, s, c, -kBarAhead}}};
            g_ovl->SetOverlayTransformAbsolute(g_handle, vr::TrackingUniverseSeated, &m);
        }
        return pitmod::vr_panel::shown;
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
    g_want[0] = f->menu_x_m;
    g_want[1] = f->menu_y_m;
    g_want[2] = f->menu_z_m;
    namespace pl = pitmod::layout;
    // Fixed places on the panel: the menu at the top, the bar at the bottom, both in the middle.
    // The bar at the bottom of the top half (so it sits on the panel's middle line), the menu at the top of the bottom half.
    pl::Element menu_at{.x = 0.5f, .y = 1.0f, .scale = 1.0f, .alpha = f->alpha_menu};
    pl::Element bar_at{.x = 0.5f, .y = 0.0f, .scale = 1.0f, .alpha = f->alpha_bar};
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
    io.DeltaTime = f->dt > 0.0f ? f->dt : 1.0f / 30;
    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    if (f->menu != nullptr)
        pitmod::tyre_menu_draw::draw(*f->menu, menu_at, 0, f->result, f->ok_note != nullptr ? f->ok_note : "", f->tyres_now != nullptr ? f->tyres_now : "");
    if (f->bar != nullptr)
        pitmod::fuel_bar_draw::draw(*f->bar, bar_at, 0);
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
    if (g_want[0] != g_placed[0] || g_want[1] != g_placed[1] || g_want[2] != g_placed[2])
    {
        // The menu: at x (right), y (up), z (ahead) from the eyes, upright, turned left/right to face the head (no tipping over).
        const float x = g_want[0], y = g_want[1], z = g_want[2];
        const float t = std::atan2(-x, z), c = std::cos(t), s = std::sin(t);
        vr::HmdMatrix34_t m = {{{c, 0, s, x}, {0, 1, 0, y}, {-s, 0, c, -z}}};
        g_ovl->SetOverlayTransformAbsolute(g_menu_handle, vr::TrackingUniverseSeated, &m);   // fixed in the car, from the seated centre
        for (int i = 0; i < 3; ++i)
            g_placed[i] = g_want[i];
    }
    const float clear[4] = {0, 0, 0, 0};
    ID3D11RenderTargetView *rtv = g_rtvs[g_next].Get();
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->ClearRenderTargetView(rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_ctx->Flush();
    vr::Texture_t t{g_tex[g_next].Get(), vr::TextureType_DirectX, vr::ColorSpace_Auto};
    g_next ^= 1;
    for (const auto h : {g_handle, g_menu_handle})
        if (const vr::EVROverlayError err = g_ovl->SetOverlayTexture(h, &t); err != vr::VROverlayError_None)
            return 100 + static_cast<int>(err);
    if (!g_visible)
        g_visible = g_ovl->ShowOverlay(g_handle) == vr::VROverlayError_None && g_ovl->ShowOverlay(g_menu_handle) == vr::VROverlayError_None;
    return pitmod::vr_panel::shown;
}

extern "C" __declspec(dllexport) void __cdecl pitmod_vr_hide()
{
    if (g_ovl != nullptr && g_handle != vr::k_ulOverlayHandleInvalid && g_visible)
    {
        g_ovl->HideOverlay(g_handle);
        g_ovl->HideOverlay(g_menu_handle);
    }
    g_visible = false;
}
