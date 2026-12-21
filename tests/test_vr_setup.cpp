// Offline unit tests for src/vr_setup (v0.49.1): which cases of "Set up ReShade for VR" / Undo rename and which refuse.

#include "vr_setup.h"

#include <cstdio>
#include <cstring>

namespace
{
    int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                                                    \
    do                                                                                 \
    {                                                                                  \
        ++g_checks;                                                                    \
        if (!(cond))                                                                   \
        {                                                                              \
            ++g_failed;                                                                \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                              \
    } while (0)

    using pitmod::vr_setup::decide;
    using pitmod::vr_setup::State;

    State state(const wchar_t *host, bool dxgi, bool dinput8, bool in_folder = true, bool found = true)
    {
        State s;
        s.host_found = found;
        s.host_in_game_folder = in_folder;
        s.host_name = host;
        s.dxgi_exists = dxgi;
        s.dinput8_exists = dinput8;
        return s;
    }

    bool is(const wchar_t *a, const wchar_t *b) { return std::wcscmp(a, b) == 0; }
}

int main()
{
    // Set up: ReShade is the game folder's dxgi.dll, no dinput8.dll: rename (any case of the name).
    auto d = decide(state(L"dxgi.dll", true, false), false);
    CHECK(d.rename && is(d.from, L"dxgi.dll") && is(d.to, L"dinput8.dll"));
    CHECK(decide(state(L"DXGI.DLL", true, false), false).rename);
    // Refused: a dinput8.dll is there already (another tool), ReShade is already dinput8, not ReShade's name, not in the game
    // folder (global install), not found.
    d = decide(state(L"dxgi.dll", true, true), false);
    CHECK(!d.rename && std::strstr(d.reason, "already a dinput8.dll") != nullptr);
    CHECK(!decide(state(L"dinput8.dll", false, true), false).rename);
    CHECK(!decide(state(L"d3d11.dll", false, false), false).rename);
    CHECK(!decide(state(L"ReShade64.dll", false, false, false), false).rename);
    CHECK(!decide(state(L"dxgi.dll", true, false, false), false).rename);
    CHECK(!decide(state(L"", false, false, false, false), false).rename);

    // Undo: ReShade is the game folder's dinput8.dll, no dxgi.dll: rename back.
    d = decide(state(L"dinput8.dll", false, true), true);
    CHECK(d.rename && is(d.from, L"dinput8.dll") && is(d.to, L"dxgi.dll"));
    // Refused: a dxgi.dll is there (ReShade's setup put one back), ReShade is dxgi already, not in the game folder.
    d = decide(state(L"dinput8.dll", true, true), true);
    CHECK(!d.rename && std::strstr(d.reason, "already a dxgi.dll") != nullptr);
    CHECK(!decide(state(L"dxgi.dll", true, false), true).rename);
    CHECK(!decide(state(L"dinput8.dll", false, true, false), true).rename);
    CHECK(!decide(state(L"", false, false, false, false), true).rename);

    std::printf("%s vr_setup decisions\n%d checks, %d failed\n", g_failed == 0 ? "PASS" : "FAIL", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
