// EasyPit: Step 2 telemetry monitor. Once per frame it reads shared memory, updates the session guard,
// logs state changes to EasyPit.log, feeds the recorder and draws the debug panel.
#pragma once

namespace reshade::api { struct effect_runtime; }

namespace pitmod::monitor
{
    void init();      // after log::open
    void shutdown(bool process_exit);   // process_exit: Windows has already ended our threads
    void runtime_started();        // an effect runtime was made: the timer tick runs (it drives the logic when no frames are shown, VR)
    void runtime_destroyed();      // the last one gone: the timer stops (ReShade may unload us next)
    void on_frame();               // reshade_overlay event: read + guard + log + record + panel
    void overlay_closed();         // the ReShade overlay was closed: no mouse any more
    void overlay_open(const void *runtime, bool open);   // the same, of each runtime; also false when it is gone
    void draw_settings_tab(reshade::api::effect_runtime *runtime);      // ReShade overlay "Add-ons" tab content
}
