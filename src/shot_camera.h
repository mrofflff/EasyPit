// EasyPit: takes pictures of the game's window (with our fuel bar and menu in them) and saves them as JPG.
//
// The picture is copied on the graphics card after ReShade has drawn everything, fetched a few frames later when it is ready, so that the
// game does not have to wait for it, and packed and written by a thread of our own that only lives while there is something to write.
// After a stop the same thread deletes the pictures of the oldest stops: the newest kKeepStops stay, if they are not
// more than kRoomBytes together. Only files and folders with the names the mod gives them. The log keeps its lines about the stops.
// If the folder is full anyway (kMaxBytes), no more pictures are taken.
#pragma once

#include <cstdint>
#include <string>

namespace reshade::api
{
    struct effect_runtime;
}

namespace pitmod::shot_camera
{
    constexpr uint64_t kMaxBytes = 200ull * 1024 * 1024, kRoomBytes = 160ull * 1024 * 1024;
    constexpr size_t kKeepStops = 20;

    // Overlay thread. A new folder in EasyPit_shots; false = full, or it can't be made (written to the log).
    bool begin(const std::string &folder);
    void take(const std::string &file);                             // a picture of this frame
    void end();                                                     // the log says how it went, once the last picture is fetched

    void on_present(reshade::api::effect_runtime *runtime);         // every frame, after everything has been drawn
    void on_destroy(reshade::api::effect_runtime *runtime);         // gives back the copies on the graphics card
}
