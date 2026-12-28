// Draws the fuel bar without the game: made-up examples and the pit stops of a recording, as PNG files.
// Run: preview.exe <recording.csv, or "estimate" for only the ESTIMATE pictures> <output folder>     (uses the Windows software renderer, no window)
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include <imgui.h>
#include <backends/imgui_impl_dx11.h>

#include "tab_draw.h"
#include "fuel_bar.h"
#include "binds_draw.h"
#include "damage_draw.h"
#include "fuel_bar_draw.h"
#include "tyre_menu_draw.h"
#include "vr_draw.h"
#include "layout_edit.h"
#include "recording_csv.h"

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr UINT kW = 1920, kH = 1080;
    ComPtr<ID3D11Device> g_dev;
    ComPtr<ID3D11DeviceContext> g_ctx;
    ComPtr<ID3D11Texture2D> g_tex, g_copy;
    ComPtr<ID3D11RenderTargetView> g_rtv;
    std::wstring g_folder;
    pitmod::layout::Element g_fuel_at{.alpha = pitmod::fuel_bar_draw::kAlpha}, g_menu_at{.alpha = pitmod::tyre_menu_draw::kAlpha};

    bool init()
    {
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx)))
            return false;
        D3D11_TEXTURE2D_DESC d{kW, kH, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &g_tex)) || FAILED(g_dev->CreateRenderTargetView(g_tex.Get(), nullptr, &g_rtv)))
            return false;
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        return SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &g_copy));
    }

    // Saves the part of the screen the bar is in.
    bool save(const std::wstring &path, UINT x = 560, UINT y = 540, UINT w = 800, UINT h = 280)
    {
        g_ctx->CopyResource(g_copy.Get(), g_tex.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(g_ctx->Map(g_copy.Get(), 0, D3D11_MAP_READ, 0, &m)))
            return false;
        BYTE *from = static_cast<BYTE *>(m.pData) + y * m.RowPitch + x * 4;
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        const bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
            SUCCEEDED(f->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(w, h)) &&
            SUCCEEDED(frame->SetPixelFormat(&fmt)) && SUCCEEDED(frame->WritePixels(h, m.RowPitch, m.RowPitch * (h - 1) + w * 4, from)) &&
            SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
        g_ctx->Unmap(g_copy.Get(), 0);
        return ok;
    }

    // A part of the screen, k times bigger with whole pixels, to see the thin lines and stripes.
    bool save_zoom(const std::wstring &path, UINT x, UINT y, UINT w, UINT h, UINT k)
    {
        g_ctx->CopyResource(g_copy.Get(), g_tex.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(g_ctx->Map(g_copy.Get(), 0, D3D11_MAP_READ, 0, &m)))
            return false;
        std::vector<BYTE> big(static_cast<size_t>(w * k) * h * k * 4);
        for (UINT r = 0; r < h * k; ++r)
            for (UINT c = 0; c < w * k; ++c)
                std::memcpy(&big[(static_cast<size_t>(r) * w * k + c) * 4], static_cast<BYTE *>(m.pData) + (y + r / k) * m.RowPitch + (x + c / k) * 4, 4);
        g_ctx->Unmap(g_copy.Get(), 0);
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        const UINT stride = w * k * 4;
        return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
            SUCCEEDED(f->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(w * k, h * k)) &&
            SUCCEEDED(frame->SetPixelFormat(&fmt)) && SUCCEEDED(frame->WritePixels(h * k, stride, stride * h * k, big.data())) &&
            SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    }

    // Set by shot(): where the bar and the cooldown box were, for a close-up.
    pitmod::layout::Rect g_last_rect;

    void shot(const pitmod::FuelBar::View &view, const wchar_t *name, bool blink_off = false)
    {
        pitmod::FuelBar::View off;
        for (int i = 0; i < 80; ++i)   // out, in again, and settled
        {
            ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            ImGui::GetIO().DeltaTime = 1.0f / 60;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            g_last_rect = pitmod::fuel_bar_draw::draw(i < 20 ? off : view, g_fuel_at, 300);
            ImGui::Render();
        }
        // "FUEL STOPPED" and "NO FUEL ESTIMATE" blink: take the picture while they are on (or off, if asked). v0.48.0: REPAIRING's
        // outline after a press blinks 2.5 times a second (steady without a press).
        const auto lit = [&] {
            if (view.repairing)
                return !view.repair_blink || pitmod::fuel_bar_draw::repair_outline_on(ImGui::GetTime());
            return std::fmod(static_cast<float>(ImGui::GetTime()), 0.5f) < 0.3f;
        };
        for (int i = 0; i < 60 && lit() == blink_off; ++i)
        {
            ImGui::GetIO().DeltaTime = 1.0f / 60;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            g_last_rect = pitmod::fuel_bar_draw::draw(view, g_fuel_at, 300);
            ImGui::Render();
        }
        const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
        g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        std::wprintf(L"%s: %s\n", name, save(g_folder + L"\\" + name + L".png", 560, 470, 800, 316) ? L"saved" : L"FAILED");
    }

    // The tyre menu after these presses (the fuel view comes after the tyre).
    void menu(std::initializer_list<pitmod::DPadDir> presses, int rain, const wchar_t *name, pitmod::tyre_menu_draw::Result result = pitmod::tyre_menu_draw::Result::ok,
        uint32_t tyres = 0, const char *tyres_now = "")
    {
        pitmod::TyreMenu m;
        if (tyres != 0)
        {
            m.set_available(tyres, true);
            m.set_compound_layout(true);
        }
        pitmod::TyreMenu::FuelOptions f;
        f.ask = true;
        f.finish = 57;
        f.rain = rain;
        f.capacity = 93;
        m.set_fuel_options(f);
        pitmod::TyreMenu::Inputs in;
        in.playing = in.guard_active = true;
        m.update(in, 1000);
        in.pit_requested = true;
        m.update(in, 1010);
        pitmod::TyreMenu::Events ev;
        for (const auto d : presses)
            m.press(d, 1100, &ev);
        const pitmod::TyreMenu closed;
        for (int i = 0; i < 160; ++i)
        {
            ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            ImGui::GetIO().DeltaTime = 1.0f / 60;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            pitmod::tyre_menu_draw::draw(i < 60 ? closed : m, g_menu_at, 300, result, "Setting the fuel...", tyres_now);
            ImGui::Render();
        }
        const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
        g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        std::wprintf(L"%s: %s\n", name, save(g_folder + L"\\" + name + L".png", 1440, 520, 480, 280) ? L"saved" : L"FAILED");
    }

    // v0.39.0: the own tyre layouts. step: Next presses, box: a box button pressed once (-1 = none).
    void menu_layout(const pitmod::TyreLayout &layout, uint32_t tyres, int step, int box, bool one_press, const wchar_t *name)
    {
        pitmod::TyreMenu m;
        m.set_available(tyres, true);
        m.set_layout(true, layout);
        m.set_double_press(!one_press);
        pitmod::TyreMenu::Inputs in;
        in.playing = in.guard_active = true;
        m.update(in, 1000);
        in.pit_requested = true;
        m.update(in, 1010);
        for (int i = 0; i < step; ++i)
            m.step(1, 1100);
        if (box >= 0)
            m.press_box(box, 1100);
        const pitmod::TyreMenu closed;
        for (int i = 0; i < 160; ++i)
        {
            ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            ImGui::GetIO().DeltaTime = 1.0f / 60;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            pitmod::tyre_menu_draw::draw(i < 60 ? closed : m, g_menu_at, 300, pitmod::tyre_menu_draw::Result::ok, "", "");
            ImGui::Render();
        }
        const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
        g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        std::wprintf(L"%s: %s\n", name, save(g_folder + L"\\" + name + L".png", 920, 300, 1000, 500) ? L"saved" : L"FAILED");
    }

    // A 20-lap race, 3 L and 100 s per lap, stopped after three laps. Same as tests/test_fuel_bar.cpp.
    void example(float fuel, float rain, double laps, const wchar_t *name, bool aim_for_rain = true, bool raining = false, const char *hint = "", bool ready = false)
    {
        pitmod::FuelModel m;
        pitmod::FuelBar b;
        pitmod::FuelModel::Sample s;
        s.session = 5;
        s.race_state = 1;
        s.track_len = 5000;
        s.capacity = 70;
        s.laps_in_event = 20;
        s.fuel = 20;
        m.update(s);
        s.race_state = 2;
        double dist = 0;
        for (int i = 0; i < static_cast<int>(laps * 500); ++i)
        {
            dist += 0.002;
            s.fuel -= 0.006f;
            s.ms += 200;
            s.laps = static_cast<uint32_t>(dist + 1e-7);
            s.lap_dist = static_cast<float>((dist + 1e-7 - s.laps) * 5000);
            m.update(s);
            b.update(m, s, rain);
        }
        s.pit_mode = 2;
        for (int i = 0; i < 2; ++i)
        {
            s.ms += 200;
            m.update(s);
            b.update(m, s, rain, aim_for_rain, raining);
            s.fuel = fuel;
        }
        b.set_hint(hint, ready);
        shot(b.view(), name);
    }

    // v0.29: a race at 3 L and 100 s a lap (1.8 L a minute), three laps driven, then into the box. Timed when left_s > 0.
    struct Race
    {
        float fuel = 30, capacity = 70;
        uint32_t laps = 20;            // laps in the event, 0 = timed
        float left_s = 0;              // timed race: clock left when the car stops
        float rain_in = 0;             // minutes from the stop to the rain, 0 = none
        const char *hint = "";
        bool ready = false;
        float stop_s = -1;
        double driven = 3;             // laps driven before the stop
        bool yellow = false;           // driven under the safety car (full course yellow)
        bool zoom_box = false;         // also a close-up of the cooldown box
        bool blink_off = false;        // the picture while the blinking text is dim
        int add_laps = 0;              // v0.45: extra laps after the clock (timed race)
        bool repair = false;           // v0.48.0: REPAIRING (FuelBar::set_repair), after the hint
        float repair_s = -1;
        bool repair_pressed = false, repair_message = false;
        float extra_laps = 1;          // v1.1.21: "Extra fuel after the finish"
        bool margin = true;            // "Safety margin"
        float crew = -1;               // litres the crew was told, < 0 = not known
    };
    pitmod::FuelBar::View race(const Race &r, const wchar_t *name)
    {
        pitmod::FuelModel m;
        pitmod::FuelBar b;
        pitmod::FuelModel::Sample s;
        pitmod::FuelModel::Settings set;
        set.cooldown_laps = r.extra_laps;
        set.safety_margin = r.margin;
        m.set_settings(set);
        s.session = 5;
        s.race_state = 1;
        s.track_len = 5000;
        s.capacity = r.capacity;
        s.laps_in_event = r.left_s > 0 ? 0 : r.laps;
        s.duration = r.left_s > 0 ? static_cast<float>(r.driven * 100.0) + r.left_s : 0;
        s.fuel = std::min(r.capacity, 20.0f);
        s.add_laps = r.add_laps;
        auto clock = [&] { s.time_left = s.duration > 0 ? s.duration - static_cast<float>(s.ms) / 1000.0f : -1; };
        clock();
        m.update(s);
        s.race_state = 2;
        const float rain = r.rain_in > 0 ? static_cast<float>(r.driven * 100.0 / 60.0) + r.rain_in : 0.0f;
        if (r.yellow)
        {
            s.flag = 7;
            s.yellow_state = 1;
        }
        double dist = 0;
        for (int i = 0; i < static_cast<int>(r.driven * 500); ++i)
        {
            dist += 0.002;
            s.fuel -= 0.006f;
            s.ms += 200;
            clock();
            s.laps = static_cast<uint32_t>(dist + 1e-7);
            s.lap_dist = static_cast<float>((dist + 1e-7 - s.laps) * 5000);
            m.update(s);
            b.update(m, s, rain);
        }
        s.pit_mode = 2;
        for (int i = 0; i < 2; ++i)
        {
            s.ms += 200;
            clock();
            m.update(s);
            b.update(m, s, rain, false);
            b.set_crew_litres(r.crew);
            s.fuel = r.fuel;
        }
        b.set_hint(r.hint, r.ready);
        b.set_repair(r.repair, r.repair_s, r.repair_pressed, r.repair_message);
        b.set_stop_time(r.stop_s);
        if (name == nullptr)
            return b.view();
        shot(b.view(), name, r.blink_off);
        if (r.zoom_box && b.view().finish_box_to > 0)
        {
            // The bar is 16 px in from the panel; the box and a bit around it, 4 times bigger.
            const pitmod::FuelBar::View &v = b.view();
            const float x0 = g_last_rect.x + 16.0f, x1 = g_last_rect.x + g_last_rect.w - 16.0f;
            auto at = [&](float l) { return x0 + (x1 - x0) * l / v.capacity; };
            const UINT bx = static_cast<UINT>(std::max(0.0f, at(v.finish_box_from) - 30.0f));
            const UINT bw = static_cast<UINT>(at(v.finish_box_to) - at(v.finish_box_from) + 60.0f);
            const UINT by = static_cast<UINT>(g_last_rect.y + 16.0f + 26.0f + 8.0f);   // pad, the big line, its gap: the signs over the bar
            const std::wstring z = std::wstring(name) + L"_closeup";
            std::wprintf(L"%s: %s\n", z.c_str(), save_zoom(g_folder + L"\\" + z + L".png", bx, by, bw, 28 + 44 + 6, 4) ? L"saved" : L"FAILED");
        }
        return b.view();
    }

    // v1.1.9: ESTIMATE under the laps of fuel, in the states that put something near it. Flat at 1080p and as the VR panel (960 x 960,
    // the bar at the top, as vr_panel.cpp draws it). One lap and a bit driven: an estimate; three: measured, no box.
    struct Look { Race r; const wchar_t *name; bool raining; };
    void both_looks(const wchar_t *prefix, const std::vector<Look> &looks);
    void estimate_shots()
    {
        both_looks(L"fuel_estimate_v1.1.9_", {
            {{.fuel = 30, .left_s = 795, .stop_s = 6.4f, .driven = 1.2}, L"in_the_box", false},
            {{.fuel = 30, .left_s = 795, .rain_in = 6.02f, .stop_s = 6.4f, .driven = 1.2}, L"in_the_box_rain", false},
            {{.fuel = 24, .left_s = 1500, .rain_in = 13.0f, .stop_s = 6.4f, .driven = 1.2}, L"rain_sign_in_the_middle", false},
            {{.fuel = 40, .laps = 9, .stop_s = 9.1f, .driven = 1.2}, L"flag_in_the_middle", false},
            {{.fuel = 30, .left_s = 795, .rain_in = 6.02f, .driven = 1.2}, L"no_stop_time", true},
            {{.fuel = 41, .left_s = 1080, .hint = "Pit button: stop the fuel and go", .ready = true, .stop_s = 4.1f, .driven = 1.2}, L"pit_button", false},
            {{.fuel = 41, .left_s = 1080, .hint = "Fuel stopped, changing tyres, 8 s left", .stop_s = 12.7f, .driven = 1.2}, L"fuel_stopped", false},
            {{.fuel = 52, .laps = 40, .stop_s = 21.8f, .driven = 1.2}, L"finish_beyond_the_tank", false},
            {{.fuel = 30, .left_s = 795, .stop_s = 6.4f}, L"measured_no_box", false}});
    }
    // v1.1.21: the safety margin after the flag, then the white box.
    void margin_shots()
    {
        both_looks(L"fuel_margin_v1.1.22_", {
            {{.fuel = 24, .left_s = 795, .stop_s = 6.4f, .driven = 1.2}, L"estimate", false},
            {{.fuel = 24, .left_s = 795, .stop_s = 6.4f}, L"clean_lap", false},
            {{.fuel = 14, .capacity = 97, .left_s = 795, .stop_s = 6.4f}, L"clean_lap_97_l_tank", false},
            {{.fuel = 24, .left_s = 795, .stop_s = 6.4f, .driven = 1.2, .margin = false}, L"margin_off", false},
            {{.fuel = 24, .left_s = 795, .stop_s = 6.4f, .driven = 1.2, .extra_laps = 0}, L"checkered_flag", false},
            {{.fuel = 36, .left_s = 795, .stop_s = 14.4f, .driven = 1.2}, L"estimate_fuel_past_the_margin", false},
            {{.fuel = 24, .laps = 12, .stop_s = 6.4f, .driven = 1.2}, L"lap_race", false},
            {{.fuel = 24, .left_s = 795, .rain_in = 6.02f, .stop_s = 6.4f, .driven = 1.2}, L"rain", false},
            {{.fuel = 24, .left_s = 795, .stop_s = 6.4f, .driven = 1.2, .crew = 24}, L"crew_told_at_the_request", false},
            {{.fuel = 14, .capacity = 40, .stop_s = 6.4f, .driven = 1.2}, L"short_fuel", false},
            {{.fuel = 14, .capacity = 40, .stop_s = 6.4f, .driven = 1.2, .margin = false}, L"short_fuel_margin_off", false},
            {{.fuel = 14, .capacity = 40, .rain_in = 11.0f, .stop_s = 6.4f, .driven = 1.2}, L"short_fuel_rain_near", false},
            {{.fuel = 25, .capacity = 40, .stop_s = 6.4f, .driven = 1.2}, L"short_fuel_reached", false},
            {{.fuel = 5, .capacity = 58, .stop_s = 6.4f, .driven = 1.2}, L"short_fuel_flag_on_the_bar", false}});
    }
    void both_looks(const wchar_t *prefix, const std::vector<Look> &looks)
    {
        const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
        for (const auto &l : looks)
        {
            pitmod::FuelBar::View v = race(l.r, nullptr);
            v.raining = l.raining;
            for (const bool vr : {false, true})
            {
                const pitmod::layout::Element at = vr ? pitmod::layout::Element{.x = 0.5f, .y = 0.0f, .scale = 1.0f, .alpha = pitmod::fuel_bar_draw::kAlpha} : g_fuel_at;
                const ImVec2 screen = vr ? ImVec2(960, 960) : ImVec2(static_cast<float>(kW), static_cast<float>(kH));
                pitmod::layout::Rect r;
                for (int i = 0; i < 80 || std::fmod(static_cast<float>(ImGui::GetTime()), 0.5f) >= 0.3f; ++i)
                {
                    ImGui::GetIO().DeltaTime = 1.0f / 60;
                    ImGui_ImplDX11_NewFrame();
                    ImGui::GetIO().DisplaySize = screen;
                    ImGui::NewFrame();
                    r = pitmod::fuel_bar_draw::draw(i < 20 ? pitmod::FuelBar::View{} : v, at, vr ? 0.0f : 300.0f);
                    ImGui::Render();
                }
                g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
                g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
                const std::wstring name = std::wstring(prefix) + (vr ? L"vr_" : L"flat_") + l.name;
                const float x = std::max(0.0f, r.x - 10), y = std::max(0.0f, r.y - 10);
                const bool inside = r.x >= 0 && r.y >= 0 && r.x + r.w <= screen.x && r.y + r.h <= (vr ? 480.0f : screen.y);   // VR: the top half is the bar's
                std::wprintf(L"%ls: %.0f x %.0f, %ls, %ls\n", name.c_str(), r.w, r.h, inside ? L"fits" : L"FAILED: outside",
                    save(g_folder + L"\\" + name + L".png", static_cast<UINT>(x), static_cast<UINT>(y), static_cast<UINT>(r.w + 20), static_cast<UINT>(r.h + 20)) ? L"saved" : L"FAILED");
            }
        }
    }

    // A tyre picked: the box fills, then a grey circle wipes it, and the title says "Setting tyres...". Picture at `at` seconds after the pick.
    void menu_flash(uint32_t tyres, std::initializer_list<pitmod::DPadDir> before, pitmod::DPadDir pick, float at, const wchar_t *name)
    {
        pitmod::TyreMenu m;
        m.set_available(tyres, true);
        pitmod::TyreMenu::Inputs in;
        in.playing = in.guard_active = true;
        m.update(in, 1000);
        in.pit_requested = true;
        m.update(in, 1010);
        for (const auto d : before)
            m.press(d, 1100);
        const pitmod::TyreMenu closed;
        auto frame = [&](const pitmod::TyreMenu &x) {
            ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            ImGui::GetIO().DeltaTime = 1.0f / 60;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            pitmod::tyre_menu_draw::draw(x, g_menu_at, 300, pitmod::tyre_menu_draw::Result::pending, "", "");
            ImGui::Render();
        };
        for (int i = 0; i < 60; ++i)
            frame(closed);
        for (int i = 0; i < 60; ++i)
            frame(m);
        m.press(pick, 2000);
        m.press(pick, 2100);
        for (int i = 0; i < static_cast<int>(at * 60.0f); ++i)
            frame(m);
        const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
        g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        std::wprintf(L"%s: %s\n", name, save(g_folder + L"\\" + name + L".png", 1440, 520, 480, 280) ? L"saved" : L"FAILED");
        for (int i = 0; i < 200; ++i)   // let it close
            frame(closed);
    }

    // v1.1.11: the VR tab, narrow with the grid, and wide without it.
    void vr_page()
    {
        namespace vl = pitmod::vr_layout;
        pitmod::vr_draw::State s;
        const float grey[4] = {0.10f, 0.10f, 0.11f, 1.0f};
        auto frame = [&](float w) {
            ImGuiIO &io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            io.DeltaTime = 1.0f / 60;
            io.AddMousePosEvent(5, 1000);
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(w, static_cast<float>(kH)), ImGuiCond_Always);
            ImGui::Begin("EasyPit VR", nullptr, ImGuiWindowFlags_NoTitleBar);
            pitmod::vr_draw::draw(s);
            ImGui::End();
            ImGui::Render();
        };
        auto picture = [&](const wchar_t *name, float w) {
            for (int i = 0; i < 5; ++i)
                frame(w);
            g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
            g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            std::wprintf(L"%s: %s\n", name, save(g_folder + L"\\" + name + L".png", 0, 0, static_cast<int>(w), kH) ? L"saved" : L"FAILED");
        };
        picture(L"150_vr_page", 620);
        // v1.1.19: as big as the owner's window; the box in the upper picture follows its size.
        ImGui::GetIO().FontGlobalScale = 1.5f;
        s.selected = vl::menu;
        s.layout.at[vl::menu].size = 1.6f;
        s.lit_size = ImGui::GetTime() + 10;
        picture(L"152_vr_page_size", 1139);
        s.layout.at[vl::menu].size = 1.0f;
        s.lit_size = -10;
        ImGui::GetIO().FontGlobalScale = 1.0f;
        s.selected = vl::damage;
        s.grid = false;
        s.layout.at[vl::damage] = {0.30f, -0.20f, 1.40f, 1.2f};
        picture(L"151_vr_page_wide_no_grid", static_cast<float>(kW < 1200 ? kW : 1200));
    }

    // v1.1.0: the car in the tab Damage: pictures, and a made-up mouse on every part.
    void damage()
    {
        namespace dd = pitmod::damage_draw;
        dd::View v;
        ImVec2 at;
        int last = -1;
        auto frame = [&](float x, float y, bool down) {
            ImGuiIO &io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            io.DeltaTime = 1.0f / 60;
            io.AddMousePosEvent(x, y);
            io.AddMouseButtonEvent(0, down);
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always);
            ImGui::Begin("EasyPit damage", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            at = ImGui::GetCursorScreenPos();
            last = dd::draw(v);
            ImGui::End();
            ImGui::Render();
        };
        auto picture = [&](const wchar_t *name) {
            for (int i = 0; i < 5; ++i)
                frame(5, 1000, false);
            const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
            g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
            g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            std::wprintf(L"%s: %s\n", name, save(g_folder + L"\\" + name + L".png", 0, 0, 560, 600) ? L"saved" : L"FAILED");
        };
        const char *const settings[5] = {"Auto, from 50%", "Auto, from 30%", "Always repair", "Never repair", "Auto, from 30%"};
        for (int i = 0; i < 5; ++i)
            v.part[i].setting = settings[i];
        picture(L"130_damage_menu_off");
        v.on = true;
        v.selected = 2;
        const float d[dd::kParts] = {0.28f, 0, 0.91f, 0.45f, 0.10f, 0.01f, 0, 0.02f, 0, 0};
        for (int i = 0; i < dd::kParts; ++i)
            v.part[i].damage = d[i];
        picture(L"131_damage_car");
        v.selected = dd::kAero;
        v.part[0].damage = 0.75f;
        picture(L"132_damage_aero_picked");
        int bad = 0;
        const struct { float x, y; int part; } spots[] = {{17, 4.5f, 0}, {17, 25, 0}, {17, 9, 0}, {5, 9, 1}, {28, 9, 2}, {5, 18, 3}, {28, 18, 4}, {17, 17, 5}, {5, 13, 6}, {28, 13, 7}, {5, 21.4f, 8}, {28, 21.4f, 9}, {17, 1, -1}};
        for (const auto &s : spots)
        {
            const float fs = ImGui::GetFontSize();
            int got = -1;
            for (const bool down : {false, false, true, false, false})
            {
                frame(at.x + s.x * fs, at.y + s.y * fs, down);
                got = last >= 0 ? last : got;
            }
            if (got != s.part)
                ++bad, std::printf("damage FAILED: click at %.1f %.1f gives %d, not %d\n", s.x, s.y, got, s.part);
        }
        std::printf("damage clicks: %d wrong\n", bad);

        // The Auto damage box (v1.1.4): all its looks, each at its own time.
        const struct { dd::Switch s; double t; const char *what; } looks[] = {
            {{true, false, false, false}, 0, "OFF, no damage"}, {{true, false, true, true}, 0.1, "OFF, damaged (lit)"}, {{true, false, true, true}, 0.6, "OFF, damaged (dark)"},
            {{true, true, true, false}, 0, "ON, damaged"}, {{true, true, false, false}, 0, "ON, no damage"}, {{true, false, true, false, false}, 0, "not active here"},
            {{true, false, true, false, true, 0.4f}, 0, "fading out"}};
        const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
        for (int i = 0; i < 7; ++i)
        {
            for (int k = 0; k < 3; ++k)
            {
                ImGui_ImplDX11_NewFrame();
                ImGui::NewFrame();
                const pitmod::layout::Rect r = dd::box(looks[i].s, {.x = 0.02f, .y = 0.02f, .alpha = dd::kBoxAlpha}, looks[i].t);
                if (k == 2 && (r.empty() || r.x < 0 || r.y < 0))
                    std::printf("damage box FAILED: look %d has no place\n", i);
                ImGui::Render();
            }
            g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
            g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            const std::wstring name = L"14" + std::to_wstring(i) + L"_damage_box";
            std::wprintf(L"%ls: %ls\n", name.c_str(), save(g_folder + L"\\" + name + L".png", 0, 0, 140, 120) ? L"saved" : L"FAILED");
        }
        // The first five on one picture: three times as big, and as they are at 1440p and 1080p.
        for (int k = 0; k < 3; ++k)
        {
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            for (int i = 0; i < 5; ++i)
            {
                const float x = 30.0f + 310.0f * static_cast<float>(i);
                dl->AddText(ImGui::GetFont(), 20.0f, ImVec2(x, 16), IM_COL32_WHITE, looks[i].what);
                dd::draw_box(dl, ImVec2(x, 46), 3.0f, dd::kBoxAlpha, looks[i].s, looks[i].t);
                dd::draw_box(dl, ImVec2(x, 300), 1440.0f / 1080.0f, dd::kBoxAlpha, looks[i].s, looks[i].t);
                dd::draw_box(dl, ImVec2(x + 150, 300), 1.0f, dd::kBoxAlpha, looks[i].s, looks[i].t);
            }
            ImGui::Render();
        }
        g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        std::wprintf(L"150_damage_button: %ls\n", save(g_folder + L"\\150_damage_button.png", 0, 0, 1570, 420) ? L"saved" : L"FAILED");
    }

    // v1.1.28: the symbols next to the letters of the Xbox buttons, in three fonts and sizes.
    void symbols()
    {
        for (int i = 0; i < 4; ++i)
        {
            ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            ImGui::GetIO().DeltaTime = 1.0f / 60;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            float y = 6;
            for (const auto &[font, size] : {std::pair{0, 13.0f}, {0, 19.5f}, {0, 26.0f}, {1, 16.0f}, {1, 24.0f}, {2, 17.0f}})
            {
                ImGui::PushFont(ImGui::GetIO().Fonts->Fonts[font], size);
                float x = 6;
                for (const char *name : {"B", "Y", "Cross", "Circle", "Square", "Triangle", "B / Circle", "Y / Triangle"})
                    x += pitmod::binds_draw::draw_name(dl, ImVec2(x, y), IM_COL32_WHITE, name) + size;
                ImGui::PopFont();
                y += size * 1.4f;
            }
            ImGui::Render();
        }
        const float dark[4] = {0.13f, 0.14f, 0.15f, 1.0f};
        g_ctx->ClearRenderTargetView(g_rtv.Get(), dark);
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        std::wprintf(L"56_symbols: %ls\n", save(g_folder + L"\\56_symbols.png", 0, 0, 1000, 180) ? L"saved" : L"FAILED");
    }

    // "Your buttons" in the tab Controls: pictures, and a made-up mouse on the boxes.
    void binds()
    {
        namespace bd = pitmod::binds_draw;
        bd::View v;
        const char *const buttons[5] = {"Cross Up (5)", "Cross Down (7)", "Cross Left (8)", "Cross Right (6)", "Btn 36"};
        const char *const dpad[4] = {"D-pad Up", "D-pad Down", "D-pad Left", "D-pad Right"};
        for (size_t i = 0; i < 5; ++i)
            v.box[i].button[0] = buttons[i];
        v.box[4].button[1] = "Btn 4";
        v.box[4].also = "leave early";
        v.box[pitmod::kDamageAction].button[0] = "Btn 21";
        v.box[pitmod::kDamageAction].also = "repairs: OFF";
        ImVec2 at;
        float narrow = 0.0f;
        pitmod::TopNote note = pitmod::TopNote::none;
        bd::Out last;
        auto frame = [&](float x, float y, bool down) {
            ImGuiIO &io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            io.DeltaTime = 1.0f / 60;
            io.AddMousePosEvent(x, y);
            io.AddMouseButtonEvent(0, down);
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(624, 0), ImGuiCond_Always);
            ImGui::Begin("EasyPit", nullptr, 0);
            if (note != pitmod::TopNote::none)
            {
                pitmod::tab_draw::top_note(note);
                if (ImGui::BeginTabBar("##tabs", 0))
                {
                    if (pitmod::tab_draw::tab("Controls", tab_icons::wheel_round))
                        ImGui::EndTabItem();
                    if (pitmod::tab_draw::tab("Layout", tab_icons::move_box))
                        ImGui::EndTabItem();
                    ImGui::EndTabBar();
                }
            }
            bd::begin_page();
            bd::steps();
            ImGui::Spacing();
            at = ImGui::GetCursorScreenPos();
            last = bd::draw(v, narrow);
            bd::end_page();
            ImGui::End();
            ImGui::Render();
        };
        auto picture = [&](const wchar_t *name) {
            for (int i = 0; i < 5; ++i)
                frame(5, 900, false);
            const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
            g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
            g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            std::wprintf(L"%s: %s\n", name, save(g_folder + L"\\" + name + L".png", 0, 0, 760, 700) ? L"saved" : L"FAILED");
        };
        // What a click at this place (in font heights from the corner) does.
        auto click = [&](float x, float y) {
            const float fs = ImGui::GetFontSize();
            bd::Out got;
            for (const bool down : {false, false, true, false, false})
            {
                frame(at.x + x * fs, at.y + y * fs, down);
                if (last.pick >= 0 || last.clear >= 0)
                    got = last;
            }
            return got;
        };
        v.message = "Saved: Up = Button 5.";
        v.tone = bd::Tone::good;
        picture(L"40_buttons");
        // v1.1.19: with "Repair box: Always", and Rotary.
        v.repairs_always = true;
        v.rotary = true;
        picture(L"44_buttons_rotary_always");
        v.repairs_always = v.rotary = false;
        picture(L"40_buttons");
        int bad = 0;
        const struct { float x, y; int pick, pick_slot, clear, clear_slot; } spots[] = {
            {17.2f, 3.8f, 0, 0, -1, 0}, {17.2f, 16.0f, 1, 0, -1, 0}, {3.0f, 9.0f, 2, 0, -1, 0}, {29.5f, 9.0f, 3, 0, -1, 0}, {38.0f, 9.0f, 4, 0, -1, 0}, {3.0f, 23.4f, pitmod::kDamageAction, 0, -1, 0},  // the boxes
            {17.2f, 6.1f, 0, 1, -1, 0},                                                                                                         // the + of Up
            {21.8f, 3.3f, -1, 0, 0, 0}, {45.2f, 17.7f, -1, 0, 4, 1}, {40.0f, 19.0f, 4, 1, -1, 0}, {17.2f, 11.2f, -1, 0, -1, 0}, {14.7f, 3.4f, 0, 0, -1, 0}, {3.0f, 4.0f, -1, 0, -1, 0},               // an x, the middle, no (?) on Up any more, nothing
            {6.2f, 23.3f, -1, 0, -1, 0}, {42.3f, 8.2f, -1, 0, -1, 0}};                                                                          // the (?) of Repairs and of the pit button
        for (const auto &s : spots)
        {
            const bd::Out o = click(s.x, s.y);
            if (o.pick != s.pick || o.clear != s.clear || (o.pick >= 0 && o.pick_slot != s.pick_slot) || (o.clear >= 0 && o.clear_slot != s.clear_slot))
                ++bad, std::printf("buttons FAILED: click at %.1f %.1f gives %d/%d %d/%d\n", s.x, s.y, o.pick, o.pick_slot, o.clear, o.clear_slot);
        }
        std::printf("buttons: %s\n", bad == 0 ? "ok" : "FAILED");
        // v1.1.24: a third button (the D-pad beside two from an older version), and its x.
        v.box[0].button = {"Cross Up (5)", "Btn 12", "D-pad Up"};
        const bd::Out third = click(21.8f, 7.4f);
        std::printf("buttons, the third: %s\n", third.clear == 0 && third.clear_slot == 2 && third.pick < 0 ? "ok" : "FAILED");
        picture(L"46_buttons_three");
        // What a new player sees: the D-pad, and a pit button box that asks for one.
        const bd::View kept = v;
        v = {};
        for (size_t i = 0; i < 4; ++i)
            v.box[i].button[0] = dpad[i];
        v.box[pitmod::kDamageAction].also = "repairs: OFF";
        picture(L"45_buttons_start");
        v.box[4].button[0] = "R1";                           // and with a gamepad, a key and a wheel together
        v.box[0].button[1] = "Key F5";
        v.box[pitmod::kDamageAction].button[0] = "Btn 21";
        v.message = "Saved: Pit button = R1.";
        v.tone = bd::Tone::good;
        picture(L"47_buttons_mixed");
        // v1.1.26: symbols, in wide and narrow boxes; empty boxes only say "Click to set", and no release box without a pit button.
        v = {};
        v.box[0].button = {"Triangle", "Square", "D-pad Up"};
        v.box[1].button = {"B / Circle", "Y / Triangle", ""};
        v.box[2].button = {"Cross", "", ""};
        v.box[pitmod::kPitAction].button = {"Circle", "Cross", ""};
        v.box[pitmod::kPitAction].lit[1] = true;
        v.pressed = "Cross";
        picture(L"50_buttons_symbols");
        narrow = 1.0f;
        picture(L"51_buttons_symbols_narrow");
        narrow = 0.0f;
        v = {};
        v.box[0].button[0] = "Triangle";
        v.box[1].button = {"Circle", "Btn 7", ""};
        picture(L"52_buttons_empty");
        const bd::Out none = click(38.0f, 18.5f), empty = click(3.0f, 11.5f);
        std::printf("buttons, empty: %s\n", none.pick < 0 && none.clear < 0 && empty.pick == 2 && empty.pick_slot == 0 ? "ok" : "FAILED");
        note = pitmod::TopNote::shared_memory;               // v1.1.27
        picture(L"53_buttons_shared_memory");
        note = pitmod::TopNote::no_pit_button;
        picture(L"54_buttons_no_pit");
        note = pitmod::TopNote::none;
        {
            const bd::View before = v;
            v.box[0].button = {"Key F5", "Btn 5", "D-pad Up"};
            v.box[0].gone[1] = true;
            v.box[1].gone[0] = true;
            v.box[0].note = v.box[1].note = v.box[pitmod::kPitAction].note = "not connected";
            v.box[pitmod::kPitAction].button = {"Key P", "Pedal Z", ""};
            v.box[pitmod::kPitAction].gone[1] = true;
            picture(L"55_buttons_not_connected");
            v = before;
        }
        // Keys that ReShade uses to move around do nothing on the page after a click on a box.
        ImGuiIO &keys = ImGui::GetIO();
        keys.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        click(17.2f, 3.8f);
        bool moved = false;
        for (const ImGuiKey k : {ImGuiKey_Space, ImGuiKey_Enter, ImGuiKey_RightArrow, ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_Tab, ImGuiKey_Enter})
            for (const bool down : {true, false})
            {
                keys.AddKeyEvent(k, down);
                for (int i = 0; i < 3; ++i)
                {
                    frame(5, 900, false);
                    moved = moved || last.pick >= 0 || last.clear >= 0 || keys.NavVisible;
                }
            }
        std::printf("buttons, keys: %s\n", moved ? "FAILED" : "ok");
        keys.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        v = kept;
        v.box[0].button = {"Cross Up (5)", "", ""};
        v.box[2].lit[0] = true;
        v.pressed = "Button 8";
        v.message.clear();
        picture(L"41_buttons_pressed");
        v.box[2].lit = {};
        v.box[4].button[1] = "Pedal Z";                      // v1.1.25: a pedal as the custom release button; its box lights up, not the one above it
        v.box[4].lit[1] = true;
        v.pressed = "Pedal Z";
        picture(L"48_buttons_pedal");
        v.box[4].lit = {};
        v.box[0].button[0] = "Key Up";
        v.box[0].lit[0] = true;
        v.pressed = "Key Up";
        picture(L"49_buttons_key");
        v.box[0].button[0] = "Cross Up (5)";
        v.box[0].lit = {};
        v.box[4].button[1] = "Btn 4";
        v.pressed.clear();
        v.box[0].waiting = 0;
        v.seconds = 4;
        v.message = "Step 1 of 5: press the button for Up (4 s).";
        v.tone = bd::Tone::none;
        picture(L"42_buttons_waiting");
        v.box[0].waiting = -1;
        v.box[0].button[0].clear();
        v.box[2].button = {"Btn 12", "", ""};                   // Button 8 has moved from Left to Right
        v.box[3].button = {"Cross Right (8)", ""};
        v.box[1].note = "R3 Racing Wheel and Pedals";
        v.message = "Saved: Right = Button 8.";
        v.warning = "Button 8 was on Left, now moved to Right.";
        v.tone = bd::Tone::good;
        picture(L"43_buttons_moved");
        ImGui::GetIO().AddMousePosEvent(-1, -1);
    }

    // The edit mode with a made-up mouse: drags both, clicks without moving, changes the size, and lets the settings draw.
    void edit_mode()
    {
        namespace le = pitmod::layout_edit;
        const pitmod::FuelBar::View bar = le::sample_fuel();
        const pitmod::TyreMenu menu = le::sample_menu();
        pitmod::layout::Element fuel_at{.alpha = pitmod::fuel_bar_draw::kAlpha}, menu_at{.alpha = pitmod::tyre_menu_draw::kAlpha};
        pitmod::layout::Rect br, mr;
        pitmod::layout::Grid grid;
        int drops = 0, bad = 0;
        auto frame = [&](float x, float y, bool down) {
            ImGuiIO &io = ImGui::GetIO();
            io.DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            io.DeltaTime = 1.0f / 60;
            io.AddMousePosEvent(x, y);
            io.AddMouseButtonEvent(0, down);
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            mr = pitmod::tyre_menu_draw::draw(menu, menu_at, 140, pitmod::tyre_menu_draw::Result::ok, "");
            br = pitmod::fuel_bar_draw::draw(bar, fuel_at, 300);
            const pitmod::layout::Rect both[2] = {br, mr};
            le::draw_grid(grid, both, 2);
            bool dropped = false, reset = false;
            le::handle("##e1", "Fuel bar", fuel_at, br, grid, &dropped);
            drops += dropped;
            le::handle("##e2", "Tyre menu", menu_at, mr, grid, &dropped);
            drops += dropped;
            ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always);
            ImGui::Begin("Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            le::grid_settings(grid);
            le::settings("a", "Fuel bar", fuel_at, &reset);
            le::settings("b", "Tyre menu", menu_at, &reset);
            ImGui::End();
            ImGui::Render();
        };
        auto check = [&](bool ok, const char *what) {
            if (!ok)
                ++bad, std::printf("edit mode FAILED: %s\n", what);
        };
        auto drag = [&](float x, float y, float to_x, float to_y) {
            frame(x, y, false);
            frame(x, y, false);
            frame(x, y, true);
            for (int i = 1; i <= 20; ++i)
                frame(x + (to_x - x) * static_cast<float>(i) / 20, y + (to_y - y) * static_cast<float>(i) / 20, true);
            frame(to_x, to_y, false);
            frame(to_x, to_y, false);
        };
        for (int i = 0; i < 90; ++i)
            frame(5, 900, false);
        const auto b0 = br, m0 = mr;
        drag(b0.x + 300, b0.y + 100, b0.x + 300, b0.y + 100);
        check(!fuel_at.moved() && drops == 0, "a click moves nothing");
        drag(b0.x + 300, b0.y + 100, b0.x + 100, b0.y - 250);
        check(drops == 1 && fuel_at.moved() && !menu_at.moved() && std::fabs(br.x - (b0.x - 200)) < 1 && std::fabs(br.y - (b0.y - 350)) < 1, "the bar follows the mouse");
        drag(m0.x + 50, m0.y + 50, -900, 5000);
        check(drops == 2 && mr.x == 0 && mr.y + mr.h == kH, "the menu stops at the edges");
        drag(mr.x + 50, mr.y + 50, 1200, 850);
        fuel_at.scale = 1.5f;
        menu_at.scale = 2.0f;
        menu_at.alpha = 0.3f;
        for (int i = 0; i < 60; ++i)
            frame(5, 900, false);
        check(br.x >= 0 && br.x + br.w <= kW && mr.y + mr.h <= kH && mr.w > 1.9f * m0.w, "bigger, and still on the screen");
        const float grey[4] = {0.30f, 0.33f, 0.36f, 1.0f};
        g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        save(g_folder + L"\\30_edit_mode.png", 0, 0, kW, kH);
        // v1.1.14: the grid: dropped close to the middle, the bar is exactly there.
        grid.on = true;
        fuel_at.scale = menu_at.scale = 1.0f;
        for (int i = 0; i < 60; ++i)
            frame(5, 900, false);
        const float hold_x = br.x + br.w * 0.5f, hold_y = br.y + br.h - 20;
        drag(hold_x, hold_y, hold_x + (kW - br.w) * 0.5f - br.x + 13, hold_y + (kH - br.h) * 0.5f - br.y - 11);
        check(fuel_at.x == 0.5f && fuel_at.y == 0.5f, "the grid takes the bar to the exact middle");
        g_ctx->ClearRenderTargetView(g_rtv.Get(), grey);
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        save(g_folder + L"\\31_edit_mode_grid.png", 0, 0, kW, kH);
        std::printf("edit mode: %s\n", bad == 0 ? "ok" : "FAILED");
        ImGui::GetIO().AddMousePosEvent(-1, -1);
    }
}

// v1.1.15: the tab names, headings and the cone line as monitor.cpp draws them, in ReShade's own font at two sizes.
void tab_symbols()
{
    namespace td = pitmod::tab_draw;
    using namespace tab_icons;
    int n = 0;
    for (const float scale : {1.0f, 1.5f, 2.0f})
    {
        ImGui::GetIO().FontGlobalScale = scale;
        for (int frame = 0; frame < 3; ++frame)
        {
            ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            ImGui::GetIO().DeltaTime = 1.0f / 60;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(1250, 700));
            ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, 5.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4 * 1.6f, 3));
            ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(0.85f, 0.42f, 0.10f, 1.0f));
            ImGui::Begin("EasyPit", nullptr, ImGuiWindowFlags_NoTitleBar);
            if (ImGui::BeginTabBar("##tabs"))
            {
                const struct { const char *name; td::Icon icon; } tabs[] = {{"Controls", wheel_round}, {"Layout", move_box}, {"VR", vr_outline}, {"Damage", car_wrench}, {"Settings", gear_eight}};
                for (const auto &t : tabs)
                    if (td::tab(t.name, t.icon))
                        ImGui::EndTabItem();
                ImGui::PushStyleColor(ImGuiCol_Text, td::kWorkInProgress);
                const bool open = td::tab("Work in progress", cone);
                ImGui::PopStyleColor();
                if (open)
                    ImGui::EndTabItem();
                ImGui::EndTabBar();
            }
            td::work_in_progress("Work in progress");
            const struct { const char *name; td::Icon icon; } sections[] = {{"Tyre menu", tyre}, {"Fuel", fuel_pump}, {"Rain", rain}, {"Pit button", pit_button}};
            for (const auto &s : sections)
                td::section(s.name, s.icon);
            for (int tenths : {0, 10, 15})
            {
                ImGui::PushID(tenths);
                td::extra_fuel("Extra fuel after the finish", &tenths, pitmod::laps_text(tenths).c_str());
                ImGui::PopID();
            }
            bool ticked = true;
            td::warning_checkbox("Custom damage limits", &ticked);
            ImGui::Checkbox("Safety margin", &ticked);
            int none = 0;
            ImGui::BeginDisabled();
            td::warning_checkbox("Custom damage limits (grey)", &ticked);
            td::extra_fuel("Extra fuel after the finish##grey", &none, pitmod::laps_text(none).c_str());
            ImGui::EndDisabled();
            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
            ImGui::Render();
        }
        const float clear[4] = {0.1f, 0.1f, 0.1f, 1};
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        g_ctx->ClearRenderTargetView(g_rtv.Get(), clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        save(g_folder + L"\\150_tabs_" + std::to_wstring(++n) + L".png", 0, 0, 1250, 560);
    }
    ImGui::GetIO().FontGlobalScale = 1.0f;
}

// v1.1.23: the top of the tab Damage. The note is the real one (tab_draw.h), the rest is copied from monitor.cpp. As wide as the owner's
// ReShade window at his font size, and narrow at the normal size.
void damage_page()
{
    namespace td = pitmod::tab_draw;
    const struct { const wchar_t *name; float w, h, scale; } looks[] = {{L"damage_tab", 1139, 400, 1.5f}, {L"damage_tab_narrow", 400, 300, 1.0f}};
    const auto help = [] { ImGui::SameLine(); ImGui::TextDisabled("(?)"); };
    for (const auto &l : looks)
    {
        ImGui::GetIO().FontGlobalScale = l.scale;
        for (int frame = 0; frame < 3; ++frame)
        {
            ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(kW), static_cast<float>(kH));
            ImGui::GetIO().DeltaTime = 1.0f / 60;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(l.w, l.h));
            ImGui::Begin("EasyPit damage tab", nullptr, ImGuiWindowFlags_NoTitleBar);
            td::work_in_progress("Work in progress");
            help();
            bool on = true, custom = false;
            int always = 0;
            ImGui::Checkbox("Repairs", &on);
            help();
            td::repairs_note();
            ImGui::Spacing();
            ImGui::TextUnformatted("Button: Btn 4");
            ImGui::SameLine();
            ImGui::Button("Press its button");
            ImGui::SameLine();
            ImGui::Button("Clear");
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Repair box:");
            ImGui::SameLine();
            ImGui::RadioButton("Dynamic", &always, 0);
            ImGui::SameLine();
            ImGui::RadioButton("Always", &always, 1);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("Pops up when you ask for a stop or drive into the pits, if the car is damaged.");
            ImGui::PopStyleColor();
            ImGui::Spacing();
            ImGui::Button("Move the repair box");
            ImGui::Separator();
            td::warning_checkbox("Custom damage limits", &custom);
            help();
            ImGui::End();
            ImGui::Render();
        }
        const float clear[4] = {0.1f, 0.1f, 0.1f, 1};
        g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
        g_ctx->ClearRenderTargetView(g_rtv.Get(), clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        std::wprintf(L"%ls: %ls\n", l.name, save(g_folder + L"\\" + l.name + L".png", 0, 0, static_cast<UINT>(l.w), static_cast<UINT>(l.h)) ? L"saved" : L"FAILED");
    }
    ImGui::GetIO().FontGlobalScale = 1.0f;
}

int wmain(int argc, wchar_t **argv)
{
    if (argc != 3)
    {
        std::puts("usage: preview <recording.csv> <output folder>");
        return 2;
    }
    g_folder = argv[2];
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) || !init())
        return 1;
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplDX11_Init(g_dev.Get(), g_ctx.Get());

    ImGui::GetIO().Fonts->AddFontDefault();
    ImGui::GetIO().Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeui.ttf", 16.0f);
    ImGui::GetIO().Fonts->AddFontFromFileTTF("C:/Windows/Fonts/consola.ttf", 17.0f);

    if (std::wcscmp(argv[1], L"vr") == 0)
    {
        vr_page();
        return 0;
    }
    if (std::wcscmp(argv[1], L"tabs") == 0)
    {
        tab_symbols();
        return 0;
    }
    if (std::wcscmp(argv[1], L"buttons") == 0)
    {
        symbols();
        binds();
        return 0;
    }
    if (std::wcscmp(argv[1], L"damage") == 0)
    {
        damage_page();
        return 0;
    }
    if (std::wcscmp(argv[1], L"margin") == 0)
    {
        margin_shots();
        return 0;
    }
    estimate_shots();
    if (std::wcscmp(argv[1], L"estimate") == 0)
        return 0;
    example(30, 0, 3, L"1_red");
    example(49.5f, 0, 3, L"2_yellow");
    example(58, 0, 3, L"3_green");
    example(24, 15, 3, L"4_rain");
    example(60, 0, 0.6, L"5_estimate");
    example(40, 15, 3, L"8_rain_and_finish", false);
    example(54.5f, 0, 3, L"9_in_the_box", false, true);
    example(54.5f, 30, 3, L"10_rain_near_finish", false);
    example(54.5f, 0, 3, L"11_pit_button", false, false, "Pit button: stop the fuel and go", true);
    example(40, 0, 3, L"12_pit_button_wait", false, false, "Fuel stopped, changing tyres, 12 s left");
    using D = pitmod::DPadDir;
    menu({}, 31, L"20_tyres");
    menu({D::up, D::up}, 31, L"21_fuel");
    menu({D::up, D::up, D::left}, 31, L"22_fuel_rain_highlight");
    menu({D::up, D::up, D::up}, -1, L"23_fuel_no_rain");
    menu({D::up, D::up, D::right, D::right, D::up}, 31, L"24_fuel_amount");
    menu({D::up, D::up, D::left, D::left}, 31, L"25_fuel_set");

    using C = pitmod::Compound;
    const uint32_t soft_wet = pitmod::compound_bit(C::soft) | pitmod::compound_bit(C::wet);
    const auto ok = pitmod::tyre_menu_draw::Result::ok;
    menu({}, 31, L"26_soft_wet_no_change", ok, soft_wet, "no change");
    menu({D::left}, 31, L"27_soft_wet_highlight", ok, soft_wet, "no change");
    menu({D::down}, 31, L"28_rsr", ok, pitmod::kUsualCompounds & ~pitmod::compound_bit(C::inter), "no change");

    // v0.29: the new fuel bar.
    race({.fuel = 30, .left_s = 721, .rain_in = 7.02f, .stop_s = 14.2f}, L"50_rain_7_flag_12");
    race({.fuel = 32, .left_s = 841, .rain_in = 9.02f, .stop_s = 9.6f}, L"51_rain_9_flag_14");
    race({.fuel = 52, .laps = 40, .stop_s = 21.8f}, L"52_finish_beyond_short_fuel");
    race({.fuel = 30, .laps = 40, .stop_s = 6.3f}, L"53_too_little_fuel");
    race({.fuel = 70, .laps = 100, .stop_s = 30.1f}, L"54_long_race_full_tank");
    race({.fuel = 41, .left_s = 1080, .hint = "Fuel stopped, changing tyres, 8 s left", .stop_s = 12.7f}, L"55_fuel_stopped");
    race({.fuel = 41, .left_s = 1080, .hint = "Pit button: stop the fuel and go", .ready = true, .stop_s = 4.1f}, L"56_pit_button_ready");
    race({.fuel = 19, .laps = 8, .stop_s = 3.4f}, L"57_splash_and_dash");
    race({.fuel = 31, .left_s = 900}, L"58_cooldown_box");
    race({.fuel = 58, .left_s = 900}, L"59_cooldown_box_reached");
    // v0.34: the stripes 4 px apart, 1.5 px lines, the cooldown box from the flag with its label, and no fuel estimate yet.
    race({.fuel = 31, .left_s = 900, .zoom_box = true}, L"70_cooldown_box");
    race({.fuel = 55, .left_s = 900, .zoom_box = true}, L"71_cooldown_box_filling");
    race({.fuel = 30, .capacity = 100, .left_s = 470, .hint = "Pit button: stop the fuel and go", .ready = true, .stop_s = 1.2f, .driven = 0.2, .yellow = true},
        L"72_no_estimate");
    race({.fuel = 30, .capacity = 100, .left_s = 470, .hint = "Pit button: stop the fuel and go", .ready = true, .stop_s = 1.2f, .driven = 0.2, .yellow = true,
             .blink_off = true}, L"73_no_estimate_blink_dim");
    // v0.36: 0.9 laps behind the safety car: the estimate from it is not trusted, so the same as no estimate, and the bar says why.
    race({.fuel = 30, .capacity = 100, .left_s = 470, .hint = "Pit button: stop the fuel and go", .ready = true, .stop_s = 1.2f, .driven = 0.9, .yellow = true},
        L"77_safety_car_estimate_not_trusted");
    race({.fuel = 30, .capacity = 100, .left_s = 470, .hint = "Pit button: stop the fuel and go", .ready = true, .stop_s = 1.2f, .driven = 0.9, .yellow = true,
             .blink_off = true}, L"78_safety_car_estimate_not_trusted_blink_dim");
    race({.fuel = 40, .laps = 12, .stop_s = 8.0f, .zoom_box = true}, L"75_cooldown_box_lap_race");
    race({.fuel = 21, .capacity = 25, .left_s = 430, .stop_s = 7.5f, .zoom_box = true}, L"76_cooldown_box_label");
    // v0.45: the adaptive ruler. Driving time to the real finish, 0:00 where the race clock runs out, the last lap(s) to the flag at the
    // green, Back to pits a lap on.
    race({.fuel = 30, .left_s = 855, .add_laps = 1}, L"90_adaptive_timed_plus_lap");
    race({.fuel = 22, .left_s = 795, .stop_s = 11.0f}, L"91_adaptive_timed_red");
    race({.fuel = 47, .left_s = 795, .stop_s = 18.4f}, L"92_adaptive_timed_at_flag");
    race({.fuel = 52, .left_s = 795, .stop_s = 20.1f}, L"93_adaptive_timed_back_to_pits");
    race({.fuel = 30, .left_s = 795, .rain_in = 6.02f}, L"94_adaptive_timed_rain");
    race({.fuel = 40, .laps = 15, .stop_s = 8.0f}, L"95_adaptive_lap_race");
    race({.fuel = 30, .left_s = 795, .driven = 1.2}, L"96_adaptive_timed_estimate");
    race({.fuel = 26, .capacity = 30, .left_s = 260, .add_laps = 1}, L"97_adaptive_short_race_small_tank");
    race({.fuel = 17, .capacity = 30, .left_s = 455, .stop_s = 9.2f, .add_laps = 1}, L"98_adaptive_like_clean_test");
    // v0.48.0: REPAIRING in place of FUEL STOPPED: steady with the counter; after a press the outline blinks (on, off), the message
    // for 3 s, then the counter again; a 0 L stop pressed while the tyres still go on (no counter yet). 55 is FUEL STOPPED to compare.
    race({.fuel = 41, .left_s = 1080, .stop_s = 19.4f, .repair = true, .repair_s = 4.2f}, L"120_repairing");
    race({.fuel = 41, .left_s = 1080, .hint = "Repairing, repair not finished, the crew finishes", .stop_s = 21.0f, .repair = true, .repair_s = 5.8f,
             .repair_pressed = true, .repair_message = true}, L"121_repairing_pressed_blink_on");
    race({.fuel = 41, .left_s = 1080, .hint = "Repairing, repair not finished, the crew finishes", .stop_s = 21.0f, .blink_off = true, .repair = true,
             .repair_s = 5.8f, .repair_pressed = true, .repair_message = true}, L"122_repairing_pressed_blink_off");
    race({.fuel = 41, .left_s = 1080, .hint = "Repairing, repair not finished, the crew finishes", .stop_s = 24.3f, .repair = true, .repair_s = 9.1f,
             .repair_pressed = true}, L"123_repairing_pressed_counter_back");
    race({.fuel = 30, .left_s = 1080, .stop_s = 6.0f, .repair = true, .repair_pressed = true, .repair_message = true}, L"124_repairing_0L_pressed_during_tyres");
    // The new tyre menu.
    menu({}, 31, L"60_tyres_open", ok, 0, "");
    menu({D::down, D::down}, 31, L"61_wet_sub", ok, pitmod::kUsualCompounds);
    menu({D::down, D::down}, 31, L"62_wet_sub_extreme", ok, pitmod::kAllCompounds);
    menu({D::down, D::down, D::up}, 31, L"63_wet_sub_extreme_highlight", ok, pitmod::kAllCompounds);
    menu_flash(pitmod::kUsualCompounds, {}, D::right, 1.30f, L"67_picked_after_flash");
    // v0.46.3: the highlight in the tyre's own colour (box outline and centre ring), and the pick: the box fills with the colour for
    // 0.25 s, then a grey circle wipes it back from the middle in 0.55 s. Dry layout (Soft) and the wet sub-menu (Inter).
    menu({D::right}, 31, L"100_highlight_soft", ok, pitmod::kUsualCompounds);
    menu({D::down}, 31, L"101_highlight_wet_entry", ok, pitmod::kUsualCompounds);
    menu({D::down, D::down, D::left}, 31, L"102_highlight_inter", ok, pitmod::kUsualCompounds);
    menu_flash(pitmod::kUsualCompounds, {}, D::right, 0.10f, L"103_soft_fill");
    menu_flash(pitmod::kUsualCompounds, {}, D::right, 0.25f + 0.55f * 0.4f, L"104_soft_wipe_40");
    menu_flash(pitmod::kUsualCompounds, {}, D::right, 0.25f + 0.55f * 0.8f, L"105_soft_wipe_80");
    menu_flash(pitmod::kUsualCompounds, {}, D::right, 0.78f, L"106_soft_wiped");
    menu_flash(pitmod::kUsualCompounds, {D::down, D::down}, D::left, 0.10f, L"107_inter_fill");
    menu_flash(pitmod::kUsualCompounds, {D::down, D::down}, D::left, 0.25f + 0.55f * 0.4f, L"108_inter_wipe_40");
    menu_flash(pitmod::kUsualCompounds, {D::down, D::down}, D::left, 0.25f + 0.55f * 0.8f, L"109_inter_wipe_80");
    menu_flash(pitmod::kUsualCompounds, {D::down, D::down}, D::left, 0.78f, L"110_inter_wiped");
    menu_flash(pitmod::kUsualCompounds, {D::down, D::down}, D::left, 1.30f, L"111_inter_after");
    menu_flash(pitmod::kUsualCompounds, {}, D::left, 0.25f + 0.55f * 0.4f, L"112_hard_wipe_40");

    // v0.39.0: own layouts.
    {
        using P = pitmod::LayoutPreset;
        using T = pitmod::TyreLayout;
        menu_layout(T::make(P::cross), pitmod::kUsualCompounds, 0, -1, false, L"80_layout_cross");
        menu_layout(T::make(P::row), pitmod::kUsualCompounds, 2, -1, false, L"81_layout_row_next_twice");
        menu_layout(T::make(P::row), pitmod::kAllCompounds, 0, 5, false, L"82_layout_row_six_box6");
        menu_layout(T::make(P::two_two), pitmod::kUsualCompounds, 0, 1, false, L"83_layout_2_2_box2");
        menu_layout(T::make(P::six), pitmod::kUsualCompounds, 0, -1, false, L"84_layout_six_no_extreme");
        T custom = T::make(P::six);
        custom.move(5, 4.0f, 0.5f);
        menu_layout(custom, pitmod::kAllCompounds, 0, -1, false, L"85_layout_custom");
        menu_layout(T::make(P::cross), pitmod::kUsualCompounds, 0, 1, true, L"86_layout_cross_one_press");
    }

    binds();
    damage();
    vr_page();
    edit_mode();
    tab_symbols();
    damage_page();

    // The recording: one picture half-way through the fill of the sixth stop, one at the end of it.
    std::string path;
    for (const wchar_t *c = argv[1]; *c; ++c)
        path += static_cast<char>(*c);
    pitmod::FuelModel m;
    pitmod::FuelBar b;
    int stops = 0;
    bool half = false;
    for (const auto &s : load_recording(path))
    {
        m.update(s);
        const auto e = b.update(m, s, 0);
        stops += e.type == pitmod::FuelBar::Event::Type::stopped;
        if (stops != 6)
            continue;
        if (!half && b.view().fuel > b.view().arrived + 5)
        {
            half = true;
            shot(b.view(), L"6_recorded_filling");
        }
        if (e.type == pitmod::FuelBar::Event::Type::left)
            shot(b.view(), L"7_recorded_done");
    }
    ImGui_ImplDX11_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
