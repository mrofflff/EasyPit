#include "input_probe.h"

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <unknwn.h>
#include <dinput.h>
#include <process.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <utility>

#include "dpad_hook.h"   // OwnRead
#include "log.h"

namespace
{
    using pitmod::input_probe::Pad;

    constexpr GUID kDirectInput8W = {0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};
    constexpr uint64_t kCountEveryMs = 2000, kAcquireEveryMs = 1000, kWantedMs = 1000;
    constexpr DWORD kReadEveryMs = 4;

    struct Handle
    {
        GUID id = {};
        IDirectInputDevice8W *device = nullptr;
        uint64_t acquire_at = 0;
        bool told = false;                   // that it can't be connected
    };

    // Between the threads. g_mutex is only held to swap or copy the view, never during a call of DirectInput.
    std::atomic<bool> g_stop{false}, g_failed{false}, g_rescan{true}, g_log_presses{false}, g_fresh{false};
    std::atomic<uint64_t> g_wanted_at{0}, g_step_at{0};
    std::atomic<const char *> g_step{""};
    std::mutex g_mutex;
    std::mutex g_calls;                      // held by our thread during all calls of DirectInput, see try_quiet
    pitmod::input_probe::View g_shared;

    // Of the overlay thread.
    HANDLE g_thread = nullptr;
    bool g_stuck_logged = false;

    // Of our own thread.
    IDirectInput8W *g_input = nullptr;
    UINT g_count = 0;                        // of Windows' input devices at the last look
    uint64_t g_count_at = 0;
    std::vector<Pad> g_pads;                 // the same order as g_handles
    std::vector<Handle> g_handles;

    // Around calls that may take long, so that the overlay can tell what is not finished.
    struct Step
    {
        explicit Step(const char *what) { g_step = what; g_step_at = GetTickCount64(); }
        ~Step() { g_step_at = 0; }
    };

    std::string utf8(const wchar_t *text)
    {
        char out[MAX_PATH * 3] = {};
        WideCharToMultiByte(CP_UTF8, 0, text, -1, out, sizeof(out) - 1, nullptr, nullptr);
        return out;
    }

    bool open_input()
    {
        if (g_input != nullptr || g_failed)
            return g_input != nullptr;
        const Step step("starting DirectInput");
        using CreateFn = HRESULT(WINAPI *)(HINSTANCE, DWORD, REFIID, void **, IUnknown *);
        HMODULE module = GetModuleHandleW(L"dinput8.dll");   // the one the game uses
        if (module == nullptr)
            module = LoadLibraryExW(L"dinput8.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto create = module == nullptr ? nullptr : reinterpret_cast<CreateFn>(reinterpret_cast<void *>(GetProcAddress(module, "DirectInput8Create")));
        const HRESULT hr = create == nullptr ? E_FAIL : create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, kDirectInput8W, reinterpret_cast<void **>(&g_input), nullptr);
        if (FAILED(hr) || g_input == nullptr)
        {
            g_input = nullptr;
            g_failed = true;
            pitmod::log::line("Input: OFF, DirectInput could not be used (0x%08lX)", static_cast<unsigned long>(hr));
        }
        return g_input != nullptr;
    }

    void let_go(Handle &h)
    {
        if (h.device == nullptr)
            return;
        h.device->Unacquire();
        h.device->Release();
        h.device = nullptr;
    }

    BOOL CALLBACK found(const DIDEVICEINSTANCEW *d, void *out)
    {
        static_cast<std::vector<DIDEVICEINSTANCEW> *>(out)->push_back(*d);
        return DIENUM_CONTINUE;
    }

    void open_device(const DIDEVICEINSTANCEW &d, Handle &h, Pad &p)
    {
        h.id = d.guidInstance;
        p.name = utf8(d.tszInstanceName);
        p.vid = LOWORD(d.guidProduct.Data1);
        p.pid = HIWORD(d.guidProduct.Data1);
        DIDEVCAPS caps = {};
        caps.dwSize = sizeof(caps);
        HRESULT hr = g_input->CreateDevice(d.guidInstance, &h.device, nullptr);
        if (SUCCEEDED(hr))
            hr = h.device->SetDataFormat(&c_dfDIJoystick2);
        if (SUCCEEDED(hr))
            hr = h.device->SetCooperativeLevel(nullptr, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
        if (SUCCEEDED(hr))
            hr = h.device->GetCapabilities(&caps);
        if (FAILED(hr))
        {
            pitmod::log::line("Input: %s can't be read (0x%08lX)", p.name.c_str(), static_cast<unsigned long>(hr));
            let_go(h);
            return;
        }
        p.buttons = static_cast<int>(caps.dwButtons);
        p.hats = static_cast<int>(caps.dwPOVs);
    }

    // Devices that are still there and answer are kept as they are.
    void scan()
    {
        const Step step("looking for devices");
        LARGE_INTEGER f, a, b;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        std::vector<DIDEVICEINSTANCEW> there;
        g_input->EnumDevices(DI8DEVCLASS_GAMECTRL, &found, &there, DIEDFL_ATTACHEDONLY);
        std::vector<Pad> pads;
        std::vector<Handle> handles;
        for (const DIDEVICEINSTANCEW &d : there)
        {
            size_t i = 0;
            while (i < g_handles.size() && std::memcmp(&g_handles[i].id, &d.guidInstance, sizeof(GUID)) != 0)
                ++i;
            if (i < g_handles.size() && g_handles[i].device != nullptr && g_pads[i].ok)
            {
                handles.push_back(g_handles[i]);
                pads.push_back(g_pads[i]);
                g_handles[i].device = nullptr;       // moved
                continue;
            }
            Handle h;
            Pad p;
            open_device(d, h, p);                    // also listed if it can't be read
            handles.push_back(h);
            pads.push_back(p);
        }
        for (Handle &h : g_handles)
            let_go(h);
        g_handles = std::move(handles);
        g_pads = std::move(pads);
        QueryPerformanceCounter(&b);
        pitmod::log::line("Input: %zu device(s), looked in %.1f ms", g_pads.size(), 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(f.QuadPart));
        for (const Pad &p : g_pads)
            pitmod::log::line("Input: %s (%04X:%04X), %d buttons, %d hats", p.name.c_str(), p.vid, p.pid, p.buttons, p.hats);
    }

    void read(Handle &h, Pad &p, uint64_t now, bool log_presses)
    {
        if (h.device == nullptr || (!p.ok && now < h.acquire_at))
            return;
        if (!p.ok)
        {
            h.acquire_at = now + kAcquireEveryMs;
            const Step step("connecting to a device");
            const HRESULT hr = h.device->Acquire();
            const uint64_t ms = GetTickCount64() - now;
            if (ms >= 50 || (FAILED(hr) && !h.told))
                pitmod::log::line("Input: %s, connecting took %llu ms (0x%08lX)", p.name.c_str(), static_cast<unsigned long long>(ms), static_cast<unsigned long>(hr));
            h.told = FAILED(hr);
            if (FAILED(hr))
                return;
        }
        const Step step("reading a device");
        DIJOYSTATE2 s = {};
        HRESULT hr = h.device->Poll();
        if (SUCCEEDED(hr))
            hr = h.device->GetDeviceState(sizeof(s), &s);
        if (FAILED(hr))
        {
            if (p.ok)
                pitmod::log::line("Input: %s does not answer any more (0x%08lX)", p.name.c_str(), static_cast<unsigned long>(hr));
            p.ok = false;
            p.track.reset();
            return;
        }
        if (!p.ok)
            pitmod::log::line("Input: %s answers", p.name.c_str());
        p.ok = true;
        uint32_t pov[pitmod::kMaxHats];
        static_assert(sizeof(pov) == sizeof(s.rgdwPOV) && sizeof(s.rgbButtons) == pitmod::kMaxButtons);
        std::memcpy(pov, s.rgdwPOV, sizeof(pov));
        for ([[maybe_unused]] const std::string &change : p.track.update(pitmod::InputState::from_raw(s.rgbButtons, pov, p.buttons, p.hats), now))
            if (log_presses)
                PITMOD_DLOG("Input: %s: %s", p.name.c_str(), change.c_str());
    }

    void look(uint64_t now, bool log_presses)
    {
        if (now >= g_count_at + kCountEveryMs)
        {
            g_count_at = now;
            UINT n = 0;
            if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != static_cast<UINT>(-1) && n != g_count)
            {
                g_count = n;
                g_rescan = true;
            }
        }
        if (g_rescan.exchange(false))
            scan();
        for (size_t i = 0; i < g_pads.size(); ++i)
            read(g_handles[i], g_pads[i], now, log_presses);
    }

    void close()
    {
        const std::lock_guard<std::mutex> calls(g_calls);
        const Step step("letting the devices go");
        for (Handle &h : g_handles)
            let_go(h);
        g_handles.clear();
        g_pads.clear();
        if (g_input != nullptr)
            g_input->Release();
        g_input = nullptr;
        g_rescan = true;
    }

    void publish(bool looked)
    {
        pitmod::input_probe::View v{looked, GetTickCount64(), g_pads};
        const std::lock_guard<std::mutex> lock(g_mutex);
        std::swap(g_shared, v);
        g_fresh = true;
    }

    // The C runtime keeps this module loaded for as long as a thread made by _beginthreadex runs.
    unsigned __stdcall work(void *)
    {
        const pitmod::dpad_hook::OwnRead own;    // the D-pad filter is for the game's devices, not for ours
        bool idle = false;
        while (!g_stop)
        {
            const uint64_t now = GetTickCount64();
            if (now > g_wanted_at + kWantedMs)
            {
                if (!idle)
                {
                    for (Pad &p : g_pads)
                        p.track.reset();
                    publish(true);
                }
                idle = true;
                Sleep(50);
                continue;
            }
            idle = false;
            {
                const std::lock_guard<std::mutex> calls(g_calls);
                if (!open_input())
                    break;
                look(now, g_log_presses);
            }
            publish(true);
            Sleep(kReadEveryMs);
        }
        close();
        publish(false);
        return 0;
    }
}

void pitmod::input_probe::want(uint64_t now, bool log_presses)
{
    g_wanted_at = now;
    g_log_presses = log_presses;
    if (const char *what = stuck(now); what != nullptr && !g_stuck_logged)
    {
        g_stuck_logged = true;
        log::line("Input: DirectInput has not finished %s after %llu ms; only our own thread waits for it", what, static_cast<unsigned long long>(kStuckMs));
    }
    else if (what == nullptr)
        g_stuck_logged = false;
    if (g_thread != nullptr && WaitForSingleObject(g_thread, 0) == WAIT_OBJECT_0)
    {
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    if (g_thread != nullptr || g_failed)
        return;
    g_stop = false;
    g_thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &work, nullptr, 0, nullptr));
    if (g_thread == nullptr)
    {
        g_failed = true;
        log::line("Input: OFF, no thread for it");
    }
}

bool pitmod::input_probe::stop(uint32_t wait_ms)
{
    if (g_thread == nullptr)
        return true;
    g_stop = true;
    if (WaitForSingleObject(g_thread, wait_ms) != WAIT_OBJECT_0)
        return false;
    CloseHandle(g_thread);
    g_thread = nullptr;
    return true;
}

std::unique_lock<std::mutex> pitmod::input_probe::try_quiet() { return std::unique_lock<std::mutex>(g_calls, std::try_to_lock); }

void pitmod::input_probe::rescan() { g_rescan = true; }
bool pitmod::input_probe::failed() { return g_failed; }

const char *pitmod::input_probe::stuck(uint64_t now)
{
    const uint64_t since = g_step_at;
    return since != 0 && now > since + kStuckMs ? g_step.load() : nullptr;
}

const pitmod::input_probe::View &pitmod::input_probe::view()
{
    static View mine;                        // of the overlay thread
    if (g_fresh)
        if (const std::unique_lock<std::mutex> lock(g_mutex, std::try_to_lock); lock.owns_lock())
        {
            mine = g_shared;
            g_fresh = false;
        }
    return mine;
}

std::string pitmod::input_probe::held_line(uint64_t now)
{
    std::string text;
    for (const Pad &p : view().pads)
    {
        text += (text.empty() ? "" : " | ") + p.name + ": " + (p.ok ? held_text(p.track.state()) : "does not answer");
        if (const InputState gone = p.track.let_go(now); gone.any())
            text += " (just let go: " + held_text(gone) + ")";
    }
    return text.empty() ? "no devices" : text;
}
