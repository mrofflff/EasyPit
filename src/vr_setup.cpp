// EasyPit: "Set up ReShade for VR", see vr_setup.h.

#include "vr_setup.h"

#include <windows.h>
#include <psapi.h>

#include <cstdint>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <vector>

#include "log.h"

namespace
{
    std::wstring lower(std::wstring s)
    {
        for (wchar_t &c : s)
            c = static_cast<wchar_t>(std::towlower(c));
        return s;
    }

    std::wstring folder_of(const std::wstring &path) { return path.substr(0, path.find_last_of(L"\\/") + 1); }
    std::wstring name_of(const std::wstring &path) { return path.substr(path.find_last_of(L"\\/") + 1); }

    std::wstring module_path(HMODULE m)
    {
        std::vector<wchar_t> buf(32768);
        const DWORD n = GetModuleFileNameW(m, buf.data(), static_cast<DWORD>(buf.size()));
        return n == 0 || n >= buf.size() ? std::wstring() : std::wstring(buf.data(), n);
    }

    bool exists(const std::wstring &path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

    std::string narrow(const std::wstring &w)
    {
        std::string s;
        for (wchar_t c : w)
            s += c < 128 ? static_cast<char>(c) : '?';
        return s;
    }

    // The ReShade module EasyPit runs in: the one that exports ReShade's add-on registration.
    std::wstring host_path()
    {
        HMODULE mods[1024];
        DWORD bytes = 0;
        if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &bytes))
            return {};
        for (DWORD i = 0; i < bytes / sizeof(HMODULE) && i < 1024; ++i)
            if (GetProcAddress(mods[i], "ReShadeRegisterAddon") != nullptr)
                return module_path(mods[i]);
        return {};
    }
}

pitmod::vr_setup::Decision pitmod::vr_setup::decide(const State &s, bool undo)
{
    Decision d;
    const std::wstring name = lower(s.host_name);
    const wchar_t *from = undo ? L"dinput8.dll" : L"dxgi.dll";
    const wchar_t *to = undo ? L"dxgi.dll" : L"dinput8.dll";
    if (!s.host_found)
        d.reason = "ReShade was not found in the game";
    else if (!s.host_in_game_folder)
        d.reason = "ReShade is not in the game folder (installed another way): rename it yourself if needed";
    else if (!undo && name == L"dinput8.dll")
        d.reason = "Already set up: ReShade is dinput8.dll";
    else if (undo && name == L"dxgi.dll")
        d.reason = "Nothing to undo: ReShade is dxgi.dll";
    else if (name != from)
        d.reason = undo ? "ReShade is not dinput8.dll here: nothing changed" : "ReShade is not dxgi.dll here: nothing changed";
    else if (undo ? s.dxgi_exists : s.dinput8_exists)
        d.reason = undo ? "There is already a dxgi.dll in the game folder: nothing changed" : "There is already a dinput8.dll in the game folder (another tool?): nothing changed";
    else
    {
        d.rename = true;
        d.from = from;
        d.to = to;
    }
    return d;
}

pitmod::vr_setup::State pitmod::vr_setup::read_state()
{
    State s;
    const std::wstring game = folder_of(module_path(nullptr));
    const std::wstring host = host_path();
    s.host_found = !host.empty();
    s.host_in_game_folder = s.host_found && !game.empty() && lower(folder_of(host)) == lower(game);
    s.host_name = name_of(host);
    s.dxgi_exists = exists(game + L"dxgi.dll");
    s.dinput8_exists = exists(game + L"dinput8.dll");
    return s;
}

std::string pitmod::vr_setup::run(bool undo)
{
    const State s = read_state();
    const Decision d = decide(s, undo);
    const char *what = undo ? "Undo VR set-up" : "Set up ReShade for VR";
    if (!d.rename)
    {
        pitmod::log::line("%s: nothing changed: %s (ReShade: %s)", what, d.reason, s.host_found ? narrow(s.host_name).c_str() : "-");
        return d.reason;
    }
    const std::wstring game = folder_of(module_path(nullptr));
    // No MOVEFILE_REPLACE_EXISTING: never overwrites. Windows allows renaming a DLL that is loaded.
    if (!MoveFileExW((game + d.from).c_str(), (game + d.to).c_str(), 0))
    {
        const DWORD e = GetLastError();
        pitmod::log::line("%s: renaming %s to %s FAILED (error %lu), nothing changed", what, narrow(d.from).c_str(), narrow(d.to).c_str(), e);
        return "Could not rename (no permission?): nothing changed. Rename it yourself, see the README.";
    }
    pitmod::log::line("%s: renamed %s to %s in the game folder", what, narrow(d.from).c_str(), narrow(d.to).c_str());
    return undo ? "Done: ReShade is dxgi.dll again. Restart the game." : "Done: ReShade is now dinput8.dll. Restart the game. Works for flat screen too.";
}

// v0.49.1 (branch vr-embed): EasyPitVR.dll is inside the add-on (resource 101). Makes sure the file next to the add-on is that
// one: written if missing; if a different one is there, it is renamed to EasyPitVR.dll.old (never deleted or overwritten; an
// older .old is renamed .old2 ... first). Returns the path to load, or "" if the file can't be made (logged).
std::wstring pitmod::vr_setup::unpack_vr_dll()
{
    HMODULE self = nullptr;
    wchar_t path[MAX_PATH] = {};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&pitmod::vr_setup::unpack_vr_dll), &self);
    const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    const std::wstring folder = std::wstring(path, n).substr(0, std::wstring(path, n).find_last_of(L"\\/") + 1);
    const std::wstring file = folder + L"EasyPitVR.dll";
    const HRSRC res = FindResourceW(self, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));   // 10 = RT_RCDATA
    const HGLOBAL mem = res != nullptr ? LoadResource(self, res) : nullptr;
    const uint8_t *data = mem != nullptr ? static_cast<const uint8_t *>(LockResource(mem)) : nullptr;
    const DWORD size = res != nullptr ? SizeofResource(self, res) : 0;
    if (data == nullptr || size == 0)
        return file;   // a build without the inside copy: use the file as before
    std::ifstream in(file, std::ios::binary);
    if (in)
    {
        const std::string have((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        if (have.size() == size && std::memcmp(have.data(), data, size) == 0)
            return file;   // already ours
        if (GetModuleHandleW(file.c_str()) != nullptr)
            return file;   // loaded already (can't be): leave it
        std::wstring old = folder + L"EasyPitVR.dll.old";
        for (int i = 2; GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES && i < 100; ++i)
            old = folder + L"EasyPitVR.dll.old" + std::to_wstring(i);
        if (!MoveFileExW(file.c_str(), old.c_str(), 0))
        {
            pitmod::log::line("VR panel: EasyPitVR.dll next to the add-on is another version and could not be moved aside (error %lu): using it", GetLastError());
            return file;
        }
        pitmod::log::line("VR panel: EasyPitVR.dll next to the add-on was another version: moved aside (EasyPitVR.dll.old...)");
    }
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char *>(data), size);
    out.close();
    if (!out)
    {
        pitmod::log::line("VR panel: could not write EasyPitVR.dll next to the add-on (no permission?)");
        DeleteFileW(file.c_str());   // only our own half-written file
        return L"";
    }
    pitmod::log::line("VR panel: wrote EasyPitVR.dll next to the add-on (%lu bytes, from inside the add-on)", size);
    return file;
}
