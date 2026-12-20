// Draws the fuel bar without the game: made-up examples and the pit stops of a recording, as PNG files.
// Run: preview.exe <recording.csv> <output folder>     (uses the Windows software renderer, no window)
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

#include "binds_draw.h"
#include "fuel_bar_draw.h"
#include "tyre_menu_draw.h"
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
    };
    pitmod::FuelBar::View race(const Race &r, const wchar_t *name)
    {
        pitmod::FuelModel m;
        pitmod::FuelBar b;
        pitmod::FuelModel::Sample s;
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
            s.fuel = r.fuel;
        }
        b.set_hint(r.hint, r.ready);
        b.set_repair(r.repair, r.repair_s, r.repair_pressed, r.repair_message);
        b.set_stop_time(r.stop_s);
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

    // "Your buttons" in the tab Controls: pictures, and a made-up mouse on the boxes.
    void binds()
    {
        namespace bd = pitmod::binds_draw;
        bd::View v;
        const char *const buttons[5] = {"Cross Up (5)", "Cross Down (7)", "Cross Left (8)", "Cross Right (6)", "Btn 36"};
        const char *const also[5] = {"+ D-pad Up", "+ D-pad Down", "+ D-pad Left", "+ D-pad Right", ""};
        for (size_t i = 0; i < 5; ++i)
        {
            v.box[i].button[0] = buttons[i];
            v.box[i].also = also[i];
        }
        v.box[4].button[1] = "Btn 4";
        ImVec2 at;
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
            ImGui::Begin("EasyPit", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::SeparatorText("Your buttons");
            at = ImGui::GetCursorScreenPos();
            last = bd::draw(v);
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
            std::wprintf(L"%s: %s\n", name, save(g_folder + L"\\" + name + L".png", 0, 0, 760, 520) ? L"saved" : L"FAILED");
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
        int bad = 0;
        const struct { float x, y; int pick, pick_slot, clear, clear_slot; } spots[] = {
            {17.2f, 3.8f, 0, 0, -1, 0}, {17.2f, 16.0f, 1, 0, -1, 0}, {3.0f, 9.0f, 2, 0, -1, 0}, {29.5f, 9.0f, 3, 0, -1, 0}, {38.0f, 9.0f, 4, 0, -1, 0},  // the boxes
            {17.2f, 6.1f, 0, 1, -1, 0},                                                                                                         // the + of Up
            {21.8f, 3.3f, -1, 0, 0, 0}, {45.2f, 17.7f, -1, 0, 4, 1}, {40.0f, 19.0f, 4, 1, -1, 0}, {17.2f, 11.2f, -1, 0, -1, 0}, {3.0f, 4.0f, -1, 0, -1, 0}};               // an x, the middle, nothing
        for (const auto &s : spots)
        {
            const bd::Out o = click(s.x, s.y);
            if (o.pick != s.pick || o.clear != s.clear || (o.pick >= 0 && o.pick_slot != s.pick_slot) || (o.clear >= 0 && o.clear_slot != s.clear_slot))
                ++bad, std::printf("buttons FAILED: click at %.1f %.1f gives %d/%d %d/%d\n", s.x, s.y, o.pick, o.pick_slot, o.clear, o.clear_slot);
        }
        std::printf("buttons: %s\n", bad == 0 ? "ok" : "FAILED");
        v.box[2].lit = true;
        v.pressed = "Button 8";
        v.message.clear();
        picture(L"41_buttons_pressed");
        v.box[2].lit = false;
        v.pressed.clear();
        v.box[0].waiting = 0;
        v.seconds = 4;
        v.message = "Step 1 of 5: press the button for Up (4 s).";
        v.tone = bd::Tone::none;
        picture(L"42_buttons_waiting");
        v.box[0].waiting = -1;
        v.box[0].button[0].clear();
        v.box[2].button = {"Btn 12", ""};                   // Button 8 has moved from Left to Right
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
            bool dropped = false, reset = false;
            le::handle("##e1", "Fuel bar", fuel_at, br, &dropped);
            drops += dropped;
            le::handle("##e2", "Tyre menu", menu_at, mr, &dropped);
            drops += dropped;
            ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always);
            ImGui::Begin("Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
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
        std::printf("edit mode: %s\n", bad == 0 ? "ok" : "FAILED");
        ImGui::GetIO().AddMousePosEvent(-1, -1);
    }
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
    edit_mode();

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
