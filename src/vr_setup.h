#pragma once

// v0.49.1: "Set up ReShade for VR". In VR, SteamVR loads Windows' own dxgi.dll before the game folder is looked at, so ReShade as
// dxgi.dll never loads; as dinput8.dll it does (flat screen too). The button renames the ReShade that hosts EasyPit from dxgi.dll to
// dinput8.dll in the game folder; Undo renames it back. Nothing is deleted or overwritten, no other file is touched.
// decide() is pure (tested); vr_setup.cpp finds the host and renames.

#include <string>

namespace pitmod::vr_setup
{
    struct State
    {
        bool host_found = false;        // the ReShade module EasyPit runs in was found
        bool host_in_game_folder = false;
        std::wstring host_name;         // its file name, any case ("dxgi.dll")
        bool dxgi_exists = false;       // in the game folder
        bool dinput8_exists = false;
    };

    struct Decision
    {
        bool rename = false;            // true: rename from -> to in the game folder
        const wchar_t *from = L"", *to = L"";
        const char *reason = "";        // why not (rename false), shown under the button
    };

    // undo false: dxgi.dll -> dinput8.dll. undo true: dinput8.dll -> dxgi.dll.
    Decision decide(const State &s, bool undo);

    // Reads the state of this process and the game folder.
    State read_state();
    // Does what decide() says. Returns the text to show; every attempt goes to the log.
    std::string run(bool undo);

    // v0.49.1: EasyPitVR.dll is inside the add-on (resource 101). Writes it next to the add-on if missing; a different file there is
    // renamed EasyPitVR.dll.old first (never deleted or overwritten). Returns the path to load, "" if it could not be written.
    std::wstring unpack_vr_dll();
}
