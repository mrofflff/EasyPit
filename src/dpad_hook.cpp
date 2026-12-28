#include "dpad_hook.h"

#include "build_guard.h"

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <unknwn.h>
#include <dinput.h>
#include <xinput.h>

#include <atomic>
#include <cstring>
#include <mutex>

#include "dpad_filter.h"
#include "game_tyre.h"   // swap_slot

namespace
{
    using pitmod::HoldFilter;

    // From dinput.h, here so nothing has to be linked.
    constexpr GUID kDirectInput8W = {0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};
    constexpr GUID kSysKeyboard = {0x6F1D2B61, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
    constexpr GUID kPov = {0xA36D02F2, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};

    constexpr int kGetCapabilities = 3, kGetProperty = 5, kGetState = 9, kGetData = 10, kSetFormat = 11;   // entries in the function table of a device
    constexpr int kMaxTables = 4, kMaxDevices = 32, kMaxHats = 4;

    static_assert(sizeof(DIJOYSTATE) == 80 && sizeof(DIJOYSTATE2) == 272 && offsetof(DIJOYSTATE, rgdwPOV) == 32 && offsetof(DIJOYSTATE2, rgdwPOV) == 32);
    static_assert(offsetof(DIJOYSTATE, rgbButtons) == 48 && offsetof(DIJOYSTATE2, rgbButtons) == 48);
    static_assert(XINPUT_GAMEPAD_DPAD_UP == pitmod::kDPadBitUp && XINPUT_GAMEPAD_DPAD_DOWN == pitmod::kDPadBitDown &&
        XINPUT_GAMEPAD_DPAD_LEFT == pitmod::kDPadBitLeft && XINPUT_GAMEPAD_DPAD_RIGHT == pitmod::kDPadBitRight);

    using GetStateFn = HRESULT(STDMETHODCALLTYPE *)(void *, DWORD, void *);
    using GetDataFn = HRESULT(STDMETHODCALLTYPE *)(void *, DWORD, DIDEVICEOBJECTDATA *, DWORD *, DWORD);
    using SetFormatFn = HRESULT(STDMETHODCALLTYPE *)(void *, const DIDATAFORMAT *);
    using GetPropertyFn = HRESULT(STDMETHODCALLTYPE *)(void *, const GUID &, DIPROPHEADER *);
    using GetCapabilitiesFn = HRESULT(STDMETHODCALLTYPE *)(void *, DIDEVCAPS *);
    using XInputFn = DWORD(WINAPI *)(DWORD, XINPUT_STATE *);

    // One function pointer we put ours in front of.
    struct Hook
    {
        void **slot = nullptr;
        std::atomic<void *> original{nullptr};
        bool buried = false;         // something else hooked on top of ours: it still calls us, so never hook a second time
    };
    // A hooked function table. Never removed once used: a call may still be on its way through our function.
    struct Table
    {
        std::atomic<void **> vtable{nullptr};
        Hook state, data, format;
    };
    Table g_tables[kMaxTables];
    Hook g_xinput;
    bool g_installed = false;

    struct Device
    {
        void *self = nullptr;
        DWORD size = 0;              // of the state in its data format
        int hats = 0;                // 0: known, and not for us (keyboard, mouse)
        DWORD offset[kMaxHats] = {};
        HoldFilter filter[kMaxHats];
        bool joystick = false;       // one of the two usual joystick formats: button N is the byte at 48 + N - 1
        bool asked = false;          // for its VID:PID
        bool keyboard = false, asked_type = false;
        uint32_t id = 0;             // VID << 16 | PID, 0 = not known
        HoldFilter buttons;          // those of our menu: bit i = WheelMask::buttons[i]
        ULONGLONG seen_at = 0;
    };
    struct Pad
    {
        HoldFilter filter;
        ULONGLONG seen_at = 0;
    };
    std::mutex g_mutex;              // the devices and pads; never held while a function of somebody else runs
    Device g_devices[kMaxDevices];
    Pad g_pads[XUSER_MAX_COUNT];
    pitmod::dpad_hook::Masks g_masks;
    pitmod::KeyFilter g_keys;
    bool g_keyboard_seen = false;

    std::atomic<bool> g_active{false}, g_filtering{false}, g_filtering_buttons{false}, g_filtering_damage{false};
    std::atomic<ULONGLONG> g_filtering_at{0};
    std::atomic<uint32_t> g_presses{0}, g_reads{0};
    std::atomic<int> g_inside{0};
    std::atomic<DWORD> g_own_thread{0};      // reads of this thread are ours, not the game's

    struct Inside
    {
        Inside() { ++g_inside; }
        ~Inside() { --g_inside; }
    };

    bool for_game() { return g_active && g_own_thread.load() != GetCurrentThreadId(); }
    bool current(ULONGLONG now) { return now - g_filtering_at.load() < pitmod::dpad_hook::kStaleMs; }
    bool filtering(ULONGLONG now) { return g_filtering.load() && current(now); }
    uint32_t hidden_buttons(const pitmod::dpad_hook::WheelMask &w, ULONGLONG now)
    {
        return !current(now) ? 0u : (g_filtering_buttons.load() ? ~w.damage : 0u) | (g_filtering_damage.load() ? w.damage : 0u);
    }

    void *original(void *self, Hook Table::*fn)
    {
        void **vtable = *static_cast<void ***>(self);
        for (Table &t : g_tables)
            if (t.vtable.load(std::memory_order_acquire) == vtable)
                return (t.*fn).original.load(std::memory_order_acquire);
        return (g_tables[0].*fn).original.load(std::memory_order_acquire);   // all tables of dinput8 do the same
    }

    Device *find(void *self)
    {
        for (Device &d : g_devices)
            if (d.self == self)
                return &d;
        return nullptr;
    }

    Device &slot_for(void *self)
    {
        Device *d = find(self);
        if (d == nullptr)
        {
            d = &g_devices[0];
            for (Device &x : g_devices)
                if (x.self == nullptr || x.seen_at < d->seen_at)
                {
                    d = &x;
                    if (x.self == nullptr)
                        break;
                }
        }
        *d = Device{};
        d->self = self;
        return *d;
    }

    constexpr uint32_t button_bit(int i) { return 1u << i; }

    DWORD button_offset(const Device &d, int number)       // 0 = none
    {
        const DWORD at = offsetof(DIJOYSTATE, rgbButtons) + static_cast<DWORD>(number) - 1;
        const DWORD end = offsetof(DIJOYSTATE, rgbButtons) + (d.size == sizeof(DIJOYSTATE) ? 32u : 128u);
        return number >= 1 && at < end ? at : 0;
    }

    const pitmod::dpad_hook::WheelMask *mask_of(const Device &d)
    {
        if (d.joystick && d.id != 0)
            for (const auto &w : g_masks.wheels)
                if (w.device == d.id)
                    return &w;
        return nullptr;
    }

    // Which wheel is this? Asked once per device, in the game's own read of it, so never while we draw and without our lock.
    uint32_t ask_id(void *self)
    {
        DIPROPDWORD p = {};
        p.diph.dwSize = sizeof(p);
        p.diph.dwHeaderSize = sizeof(p.diph);
        p.diph.dwHow = DIPH_DEVICE;
        const auto get = reinterpret_cast<GetPropertyFn>((*static_cast<void ***>(self))[kGetProperty]);
        if (FAILED(get(self, DIPROP_VIDPID, &p.diph)))
            return 0;
        return static_cast<uint32_t>(LOWORD(p.dwData)) << 16 | HIWORD(p.dwData);
    }

    bool ask_keyboard(void *self)            // the same rules
    {
        DIDEVCAPS caps = {};
        caps.dwSize = sizeof(caps);
        const auto get = reinterpret_cast<GetCapabilitiesFn>((*static_cast<void ***>(self))[kGetCapabilities]);
        return SUCCEEDED(get(self, &caps)) && GET_DIDEVICE_TYPE(caps.dwDevType) == DI8DEVTYPE_KEYBOARD;
    }

    // The device of this read, with what it is known if that matters. nullptr if it is gone meanwhile.
    Device *identify(Device *d, void *self, std::unique_lock<std::mutex> &lock)
    {
        if (d != nullptr && !d->joystick && d->hats == 0 && !d->asked_type && (g_masks.keys | g_masks.keys_damage).any())
        {
            d->asked_type = true;
            lock.unlock();
            const bool keyboard = ask_keyboard(self);
            lock.lock();
            d = find(self);
            if (d != nullptr)
                d->keyboard = keyboard;
            return d;
        }
        if (d == nullptr || !d->joystick || d->asked || g_masks.wheels.empty())
            return d;
        d->asked = true;
        lock.unlock();
        const uint32_t id = ask_id(self);
        lock.lock();
        d = find(self);
        if (d != nullptr)
            d->id = id;
        return d;
    }

    bool hide_key(int key, ULONGLONG now)
    {
        const auto k = static_cast<size_t>(key);
        return current(now) && ((g_filtering_buttons.load() && g_masks.keys[k]) || (g_filtering_damage.load() && g_masks.keys_damage[k]));
    }

    bool pass_key(int key, bool down, ULONGLONG now)
    {
        const uint32_t before = g_keys.presses_hidden();
        const bool seen = g_keys.apply(key, down, hide_key(key, now));
        g_presses += g_keys.presses_hidden() - before;
        if (seen != down)
            ++g_reads;
        return seen;
    }

    // The directions of one hat that are hidden now.
    uint32_t hidden_hat(const Device &d, int hat, ULONGLONG now)
    {
        const auto *w = mask_of(d);
        const uint32_t menu = w != nullptr ? w->hats >> (4 * hat) : hat == 0 ? g_masks.other_hats : 0u, damage = w != nullptr ? w->hats_damage >> (4 * hat) : 0u;
        return (filtering(now) ? menu & pitmod::kDPadMask : 0u) | (g_filtering_damage.load() && current(now) ? damage & pitmod::kDPadMask : 0u);
    }

    uint32_t pass_pov(HoldFilter &f, uint32_t value, uint32_t hide)
    {
        const uint32_t before = f.presses_hidden();
        const uint32_t out = f.apply_pov_some(value, hide);
        g_presses += f.presses_hidden() - before;
        if (out != value)
            ++g_reads;
        return out;
    }

    // The buttons of a WheelMask; hide: those that are hidden now.
    uint32_t pass_buttons(HoldFilter &f, uint32_t raw, uint32_t hide)
    {
        const uint32_t before = f.presses_hidden();
        const uint32_t out = f.apply_some(raw, hide);
        g_presses += f.presses_hidden() - before;
        if (out != raw)
            ++g_reads;
        return out;
    }

    HRESULT STDMETHODCALLTYPE hooked_set_format(void *self, const DIDATAFORMAT *format)
    {
        Inside inside;
        const HRESULT hr = reinterpret_cast<SetFormatFn>(original(self, &Table::format))(self, format);
        if (FAILED(hr) || !for_game() || format == nullptr || format->rgodf == nullptr || format->dwObjSize < sizeof(DIOBJECTDATAFORMAT))
            return hr;
        std::lock_guard<std::mutex> lock(g_mutex);
        Device &d = slot_for(self);
        d.size = format->dwDataSize;
        d.seen_at = GetTickCount64();
        for (DWORD i = 0; i < format->dwNumObjs && d.hats < kMaxHats; ++i)
        {
            const auto *o = reinterpret_cast<const DIOBJECTDATAFORMAT *>(reinterpret_cast<const uint8_t *>(format->rgodf) + static_cast<size_t>(format->dwObjSize) * i);
            const bool is_pov = (o->dwType & DIDFT_POV) != 0 || (o->pguid != nullptr && std::memcmp(o->pguid, &kPov, sizeof(GUID)) == 0);
            if (is_pov && o->dwOfs + sizeof(DWORD) <= d.size)
                d.offset[d.hats++] = o->dwOfs;
        }
        if (d.size == sizeof(DIJOYSTATE) || d.size == sizeof(DIJOYSTATE2))
            for (DWORD i = 0; i < format->dwNumObjs && !d.joystick; ++i)
            {
                const auto *o = reinterpret_cast<const DIOBJECTDATAFORMAT *>(reinterpret_cast<const uint8_t *>(format->rgodf) + static_cast<size_t>(format->dwObjSize) * i);
                d.joystick = o->dwOfs == offsetof(DIJOYSTATE, rgbButtons) && (o->dwType & DIDFT_BUTTON) != 0;
            }
        return hr;
    }

    HRESULT STDMETHODCALLTYPE hooked_get_state(void *self, DWORD size, void *data)
    {
        Inside inside;
        const HRESULT hr = reinterpret_cast<GetStateFn>(original(self, &Table::state))(self, size, data);
        if (!for_game())
            return hr;
        std::unique_lock<std::mutex> lock(g_mutex);
        Device *d = find(self);
        if (FAILED(hr) || data == nullptr)
        {
            if (d != nullptr)
            {
                for (HoldFilter &f : d->filter)
                    f.reset();
                d->buttons.reset();
                if (d->keyboard)
                    g_keys.reset();
            }
            return hr;
        }
        if (d == nullptr || d->size != size)
        {
            // Its format was set before we were here. The two joystick formats everybody uses have their own size.
            d = &slot_for(self);
            d->size = size;
            d->joystick = size == sizeof(DIJOYSTATE) || size == sizeof(DIJOYSTATE2);
            if (d->joystick)
                for (; d->hats < kMaxHats; ++d->hats)
                    d->offset[d->hats] = static_cast<DWORD>(offsetof(DIJOYSTATE, rgdwPOV) + sizeof(DWORD) * d->hats);
        }
        d = identify(d, self, lock);
        if (d == nullptr)
            return hr;
        const ULONGLONG now = GetTickCount64();
        d->seen_at = now;
        if (d->keyboard)
        {
            g_keyboard_seen = true;
            const std::bitset<256> ours = g_masks.keys | g_masks.keys_damage | g_keys.hidden();
            for (int k = 0; size == 256 && k < 256; ++k)
                if (uint8_t &key = static_cast<uint8_t *>(data)[k]; ours[static_cast<size_t>(k)] && !pass_key(k, (key & 0x80) != 0, now))
                    key = 0;
            return hr;
        }
        if (const auto *w = mask_of(*d); w != nullptr)
        {
            uint8_t *bytes = static_cast<uint8_t *>(data);
            uint32_t raw = 0;
            for (int i = 0; i < pitmod::dpad_hook::kMaskButtons; ++i)
                if (const DWORD at = button_offset(*d, w->buttons[i]); at != 0 && (bytes[at] & 0x80) != 0)
                    raw |= button_bit(i);
            const uint32_t seen = pass_buttons(d->buttons, raw, hidden_buttons(*w, now));
            for (int i = 0; i < pitmod::dpad_hook::kMaskButtons; ++i)
                if (const DWORD at = button_offset(*d, w->buttons[i]); at != 0 && (raw & ~seen & button_bit(i)) != 0)
                    bytes[at] = 0;
        }
        for (int i = 0; i < d->hats; ++i)
        {
            uint8_t *p = static_cast<uint8_t *>(data) + d->offset[i];
            DWORD value;
            std::memcpy(&value, p, sizeof(value));
            const DWORD seen = pass_pov(d->filter[i], value, hidden_hat(*d, i, now));
            if (seen != value)
                std::memcpy(p, &seen, sizeof(seen));
        }
        return hr;
    }

    // Buffered input. An event is not dropped but changed to what the game may see ("centred"): if a direction was already down when
    // the menu opened, the game then still hears that it was let go.
    HRESULT STDMETHODCALLTYPE hooked_get_data(void *self, DWORD size, DIDEVICEOBJECTDATA *events, DWORD *count, DWORD flags)
    {
        Inside inside;
        const HRESULT hr = reinterpret_cast<GetDataFn>(original(self, &Table::data))(self, size, events, count, flags);
        if (!for_game() || FAILED(hr) || events == nullptr || count == nullptr || size < offsetof(DIDEVICEOBJECTDATA, dwTimeStamp))
            return hr;
        std::unique_lock<std::mutex> lock(g_mutex);
        Device *d = find(self);
        if (d == nullptr && (g_masks.keys | g_masks.keys_damage).any())
            d = &slot_for(self);     // the game reads its keyboard only like this, and set its format before we were here
        d = identify(d, self, lock);
        if (d == nullptr || (d->hats == 0 && !d->joystick && !d->keyboard))
            return hr;               // not known to be a wheel, gamepad or keyboard
        const ULONGLONG now = GetTickCount64();
        d->seen_at = now;
        g_keyboard_seen = g_keyboard_seen || d->keyboard;
        for (DWORD i = 0; i < *count; ++i)
        {
            auto *e = reinterpret_cast<DIDEVICEOBJECTDATA *>(reinterpret_cast<uint8_t *>(events) + static_cast<size_t>(size) * i);
            if (d->keyboard)
            {
                const DWORD k = e->dwOfs;
                if (k < 256 && (g_masks.keys | g_masks.keys_damage | g_keys.hidden())[k] && !pass_key(static_cast<int>(k), (e->dwData & 0x80) != 0, now))
                    e->dwData = 0;
                continue;
            }
            for (int h = 0; h < d->hats; ++h)
                if (e->dwOfs == d->offset[h])
                    e->dwData = pass_pov(d->filter[h], e->dwData, hidden_hat(*d, h, now));
            if (const auto *w = mask_of(*d); w != nullptr)
                for (int b = 0; b < pitmod::dpad_hook::kMaskButtons; ++b)
                    if (const DWORD at = button_offset(*d, w->buttons[b]); at != 0 && e->dwOfs == at)
                    {
                        const bool down = (e->dwData & 0x80) != 0;
                        const uint32_t raw = down ? d->buttons.raw() | button_bit(b) : d->buttons.raw() & ~button_bit(b);
                        if ((pass_buttons(d->buttons, raw, hidden_buttons(*w, now)) & button_bit(b)) == 0 && down)
                            e->dwData = 0;
                    }
        }
        return hr;
    }

    DWORD WINAPI hooked_xinput(DWORD user, XINPUT_STATE *state)
    {
        Inside inside;
        const DWORD rc = reinterpret_cast<XInputFn>(g_xinput.original.load(std::memory_order_acquire))(user, state);
        if (!g_active || user >= XUSER_MAX_COUNT || state == nullptr)
            return rc;
        std::lock_guard<std::mutex> lock(g_mutex);
        Pad &p = g_pads[user];
        if (rc != ERROR_SUCCESS)
        {
            p.filter.reset();
            return rc;
        }
        const ULONGLONG now = GetTickCount64();
        p.seen_at = now;
        const bool live = current(now);
        const uint32_t hide = (live && g_filtering.load() ? g_masks.pad & pitmod::kDPadMask : 0u) | (live && g_filtering_buttons.load() ? g_masks.pad & ~pitmod::kDPadMask : 0u) |
            (live && g_filtering_damage.load() ? g_masks.pad_damage : 0u);
        state->Gamepad.wButtons = static_cast<WORD>(pass_buttons(p.filter, state->Gamepad.wButtons, hide));
        return rc;
    }

    bool put_in(Hook &h, void **slot, void *ours)
    {
        void *now = *slot;
        h.slot = slot;
        if (now == ours || h.buried)
        {
            h.buried = h.buried && now != ours;
            return true;
        }
        h.original.store(now, std::memory_order_release);   // before the first call can come in
        return pitmod::game_tyre::swap_slot(slot, now, ours);
    }

    bool put_back(Hook &h, void *ours)
    {
        if (h.slot == nullptr || *h.slot == h.original.load() || (*h.slot == ours && pitmod::game_tyre::swap_slot(h.slot, ours, h.original.load())))
            return true;
        h.buried = true;
        return false;
    }

    template <class F>
    void *address(F *f) { return reinterpret_cast<void *>(f); }

    BOOL CALLBACK first_controller(const DIDEVICEINSTANCEW *device, void *out)
    {
        *static_cast<GUID *>(out) = device->guidInstance;
        return DIENUM_STOP;
    }

    // Makes a keyboard device, and one for the first wheel or gamepad, only to learn where DirectInput keeps its functions.
    bool patch_dinput(const char **why)
    {
        const HMODULE module = GetModuleHandleW(L"dinput8.dll");
        using CreateFn = HRESULT(WINAPI *)(HINSTANCE, DWORD, REFIID, void **, IUnknown *);
        const auto create = module == nullptr ? nullptr : reinterpret_cast<CreateFn>(reinterpret_cast<void *>(GetProcAddress(module, "DirectInput8Create")));
        IDirectInput8W *input = nullptr;
        if (create == nullptr || FAILED(create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, kDirectInput8W, reinterpret_cast<void **>(&input), nullptr)) || input == nullptr)
        {
            *why = "DirectInput could not be reached";
            return false;
        }
        bool ok = false;
        auto patch = [&](const GUID &guid) {
            IDirectInputDevice8W *device = nullptr;
            if (FAILED(input->CreateDevice(guid, &device, nullptr)) || device == nullptr)
                return;
            ok = pitmod::dpad_hook::patch_device(device) || ok;
            device->Release();
        };
        patch(kSysKeyboard);
        GUID wheel = {};
        if (SUCCEEDED(input->EnumDevices(DI8DEVCLASS_GAMECTRL, &first_controller, &wheel, DIEDFL_ATTACHEDONLY)) && wheel.Data1 != 0)
            patch(wheel);
        input->Release();
        if (!ok)
            *why = "DirectInput could not be hooked";
        return ok;
    }
}

bool pitmod::dpad_hook::patch_device(void *device)
{
    void **vtable = *static_cast<void ***>(device);
    for (Table &t : g_tables)
    {
        void **known = t.vtable.load();
        if (known != nullptr && known != vtable)
            continue;
        if (known == nullptr)
        {
            // All three have to be known before our functions can look the table up.
            t.state.original = vtable[kGetState];
            t.data.original = vtable[kGetData];
            t.format.original = vtable[kSetFormat];
            t.vtable.store(vtable, std::memory_order_release);
        }
        const bool s = put_in(t.state, vtable + kGetState, address(&hooked_get_state));
        const bool d = put_in(t.data, vtable + kGetData, address(&hooked_get_data));
        const bool f = put_in(t.format, vtable + kSetFormat, address(&hooked_set_format));
        return s && d && f;
    }
    return false;
}

bool pitmod::dpad_hook::patch_xinput(void *module)
{
    auto *base = static_cast<uint8_t *>(module);
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0)
        return false;
    for (const auto *d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR *>(base + dir.VirtualAddress); d->Name != 0; ++d)
    {
        if (_strnicmp(reinterpret_cast<const char *>(base + d->Name), "xinput", 6) != 0 || d->OriginalFirstThunk == 0)
            continue;
        const auto *names = reinterpret_cast<const IMAGE_THUNK_DATA64 *>(base + d->OriginalFirstThunk);
        auto *slots = reinterpret_cast<IMAGE_THUNK_DATA64 *>(base + d->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++slots)
        {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal))
                continue;
            if (std::strcmp(reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>(base + names->u1.AddressOfData)->Name, "XInputGetState") != 0)
                continue;
            return put_in(g_xinput, reinterpret_cast<void **>(&slots->u1.Function), address(&hooked_xinput));
        }
    }
    return false;
}

bool pitmod::dpad_hook::install(const char **why)
{
    *why = "";
    if (g_installed)
        return true;
    if (!build_guard::allows(build_guard::Feature::input_hooks))
    {
        *why = "not on this game version (build guard)";
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (Device &d : g_devices)
            d = Device{};
        for (Pad &p : g_pads)
            p = Pad{};
        g_keys.reset();
        g_keyboard_seen = false;
    }
    g_filtering = g_filtering_buttons = g_filtering_damage = false;
    bool dinput = false;
    for (Table &t : g_tables)        // known from an earlier session: no need to ask DirectInput again
        if (void **vtable = t.vtable.load(); vtable != nullptr)
            dinput = patch_device(&vtable) || dinput;
    dinput = dinput || patch_dinput(why);
    const bool xinput = patch_xinput(GetModuleHandleW(nullptr));
    if (dinput && !xinput)
        *why = "the game's XInput could not be hooked, gamepads are not filtered";
    g_installed = dinput || xinput;
    g_active = g_installed;
    return g_installed;
}

void pitmod::dpad_hook::uninstall()
{
    if (!g_installed)
        return;
    // No lock here: at the end of the game a thread that held it may be gone already.
    g_active = false;
    g_filtering = g_filtering_buttons = g_filtering_damage = false;
    bool ok = true;
    for (Table &t : g_tables)
    {
        ok = put_back(t.state, address(&hooked_get_state)) && ok;
        ok = put_back(t.data, address(&hooked_get_data)) && ok;
        ok = put_back(t.format, address(&hooked_set_format)) && ok;
    }
    ok = put_back(g_xinput, address(&hooked_xinput)) && ok;
    if (!ok)
    {
        // Somebody hooked on top of us and will go on calling our functions: they have to stay in memory.
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&hooked_get_state), &self);
    }
    for (int i = 0; i < 50 && g_inside > 0; ++i)
        Sleep(1);
    g_installed = false;
}

pitmod::dpad_hook::OwnRead::OwnRead() { g_own_thread = GetCurrentThreadId(); }
pitmod::dpad_hook::OwnRead::~OwnRead() { g_own_thread = 0; }

bool pitmod::dpad_hook::installed() { return g_installed; }

void pitmod::dpad_hook::set_filtering(bool hats, uint64_t now_ms, bool buttons, bool damage)
{
    g_filtering_at = now_ms;
    g_filtering = hats && g_installed;
    g_filtering_buttons = buttons && g_installed;
    g_filtering_damage = damage && g_installed;
}

void pitmod::dpad_hook::set_buttons(const std::vector<WheelMask> &wheels)
{
    Masks m;
    m.wheels = wheels;
    set_masks(m);
}

void pitmod::dpad_hook::set_masks(const Masks &masks)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (masks == g_masks)
        return;
    if (masks.wheels != g_masks.wheels)
        for (Device &d : g_devices)
            d.buttons.reset();       // other buttons now
    g_masks = masks;
}

uint32_t pitmod::dpad_hook::raw_mask(uint64_t now_ms)
{
    if (!g_active)
        return 0;
    uint32_t mask = 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Device &d : g_devices)
        if (d.hats > 0 && now_ms < d.seen_at + kStaleMs)
            for (int i = 0; i < d.hats; ++i)
                mask |= d.filter[i].raw();
    for (const Pad &p : g_pads)
        if (p.seen_at != 0 && now_ms < p.seen_at + kStaleMs)
            mask |= p.filter.raw() & kDPadMask;
    return mask;
}

pitmod::dpad_hook::Stats pitmod::dpad_hook::stats()
{
    Stats s;
    for (const Table &t : g_tables)
        s.tables += t.vtable.load() != nullptr;
    s.xinput = g_installed && g_xinput.slot != nullptr && *g_xinput.slot == address(&hooked_xinput);
    s.presses_hidden = g_presses;
    s.reads_changed = g_reads;
    std::lock_guard<std::mutex> lock(g_mutex);
    s.keyboard = g_keyboard_seen;
    for (const Device &d : g_devices)
    {
        s.hats += d.self != nullptr && d.hats > 0;
        s.wheels += d.self != nullptr && mask_of(d) != nullptr;
    }
    return s;
}
