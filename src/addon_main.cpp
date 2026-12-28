// EasyPit: ReShade add-on entry point.
// Step 2: shared-memory reader, session guard, recorder and a live debug panel (see monitor.cpp).
// Step 3: D-pad presses (dpad_input.cpp) with a test panel; since v1.1.24 from our own reading of the devices (input_probe.cpp).
// Step 4: tyre menu on pit request (tyre_menu.cpp state machine, tyre_menu_draw.cpp panel), visual only.
// Step 5: read-only memory hunt for the pit-menu tyre value (mem_hunt.cpp).
// Step 6: a confirmed tyre is set in the game (game_tyre.cpp).
// Step 7/8: fuel model (fuel_model.cpp) and the fuel bar while standing in the box (fuel_bar.cpp, fuel_bar_draw.cpp).

#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#include <reshade.hpp>

#include "input_probe.h"
#include "log.h"
#include "monitor.h"
#if PITMOD_DEV
#include "shot_camera.h"   // pit stop pictures: dev build only
#endif

extern "C" __declspec(dllexport) const char *NAME = "EasyPit";
extern "C" __declspec(dllexport) const char *DESCRIPTION =
    "Pit tyre menu, in-box fuel bar and early release for Automobilista 2 (single player). v" AMS2PITMOD_VERSION;

namespace
{
    bool g_first_frame_logged = false;

    // reshade_overlay fires every frame between ImGui::NewFrame and EndFrame, also when the ReShade UI is closed.
    reshade::api::effect_runtime *g_screen = nullptr;       // the one our panels are drawn on; in VR there are others

    void on_reshade_overlay(reshade::api::effect_runtime *runtime)
    {
        g_screen = runtime;
        if (!g_first_frame_logged)
        {
            g_first_frame_logged = true;
            [[maybe_unused]] const ImGuiIO &io = ImGui::GetIO();
            PITMOD_DLOG("First overlay frame, display %.0fx%.0f", io.DisplaySize.x, io.DisplaySize.y);
        }
        pitmod::monitor::on_frame();
    }

    // Everything of this frame is drawn, our panels too.
    void on_present([[maybe_unused]] reshade::api::effect_runtime *runtime)
    {
#if PITMOD_DEV
        if (runtime == g_screen)
            pitmod::shot_camera::on_present(runtime);
#endif
    }

    void on_init_runtime(reshade::api::effect_runtime *)
    {
        pitmod::monitor::runtime_started();
    }

    void on_destroy_runtime(reshade::api::effect_runtime *runtime)
    {
        pitmod::monitor::overlay_open(runtime, false);
        pitmod::monitor::runtime_destroyed();   // our timer tick stops with the last runtime
        // ReShade may unload us next: our thread has to be gone by then (DllMain can't wait for it).
        if (!pitmod::input_probe::stop(1000))
            pitmod::log::line("Input: our thread is still busy, not waiting for it");
        if (runtime != g_screen)
            return;
#if PITMOD_DEV
        pitmod::shot_camera::on_destroy(runtime);
#endif
        g_screen = nullptr;
    }

    // false = ReShade may go on opening or closing its overlay.
    bool on_open_overlay(reshade::api::effect_runtime *runtime, bool open, reshade::api::input_source)
    {
        pitmod::monitor::overlay_open(runtime, open);
        if (!open)
            pitmod::monitor::overlay_closed();
        return false;
    }

    // Content of the add-on's entry in the ReShade overlay (Add-ons tab).
    void on_settings_overlay(reshade::api::effect_runtime *runtime)
    {
        pitmod::monitor::draw_settings_tab(runtime);
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD fdwReason, LPVOID reserved)
{
    switch (fdwReason)
    {
    case DLL_PROCESS_ATTACH:
        if (!reshade::register_addon(hModule))
            return FALSE;
        {
            // v0.49.2: stay in memory until the game has closed. Without this, on quit (ReShade 6.9.1) the last reference to us went
            // when our timer thread ended inside on_destroy_runtime, and ReShade's call then returned into freed memory: crash on
            // every quit. Pinned, a FreeLibrary does nothing; DllMain gets DLL_PROCESS_DETACH only when the process ends.
            HMODULE self = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&DllMain), &self);
        }
        pitmod::log::open(hModule);
        pitmod::log::line("EasyPit v%s loaded (ReShade add-on API %d)", AMS2PITMOD_VERSION, RESHADE_API_VERSION);
        pitmod::monitor::init();
        reshade::register_event<reshade::addon_event::reshade_overlay>(on_reshade_overlay);
        reshade::register_event<reshade::addon_event::reshade_open_overlay>(on_open_overlay);
        reshade::register_event<reshade::addon_event::reshade_present>(on_present);
        reshade::register_event<reshade::addon_event::init_effect_runtime>(on_init_runtime);
        reshade::register_event<reshade::addon_event::destroy_effect_runtime>(on_destroy_runtime);
        reshade::register_overlay(nullptr, on_settings_overlay); // nullptr title = settings in the Add-ons tab
        break;
    case DLL_PROCESS_DETACH:
        if (reserved != nullptr)
        {
            // The game is closing (pinned, this is the only way we get here). ReShade may already be torn down: no calls into it.
            pitmod::monitor::shutdown(true);
            pitmod::log::line("EasyPit unloaded (game closed)");
            pitmod::log::close();
            break;
        }
        reshade::unregister_overlay(nullptr, on_settings_overlay);
        reshade::unregister_event<reshade::addon_event::destroy_effect_runtime>(on_destroy_runtime);
        reshade::unregister_event<reshade::addon_event::init_effect_runtime>(on_init_runtime);
        reshade::unregister_event<reshade::addon_event::reshade_present>(on_present);
        reshade::unregister_event<reshade::addon_event::reshade_open_overlay>(on_open_overlay);
        reshade::unregister_event<reshade::addon_event::reshade_overlay>(on_reshade_overlay);
        pitmod::monitor::shutdown(reserved != nullptr);   // non-null: the game is closing, not an unload
        pitmod::log::line("EasyPit unloaded");
        pitmod::log::close();
        reshade::unregister_addon(hModule);
        break;
    }
    return TRUE;
}
