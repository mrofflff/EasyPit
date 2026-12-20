#include "game_probe.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "build_guard.h"
#include "game_build.h"
#include "log.h"

using namespace pitmod::game_probe;

namespace
{
    // The objects, from the image base, in this game build (game_build.h): environment, drivers, strategies (0x295D000, 0x297AA00 and
    // 0x29809C0 in 1.6.9.96, returned by 0x5A3F70, 0x629710 and 0x647770).
    const pitmod::game_build::Addresses &A() { return pitmod::game_build::current(); }

    constexpr size_t kEnvTypes = 0x448, kEnvState = 0x4B10, kEnvForecast = 0x11F00, kEnvClock = 0x120A4, kEnvRate = 0x120A8;
    constexpr size_t kStateNow = 0x4658, kStateNext = 0x465C, kStateMix = 0x4660;

    bool lea_points_to(const uint8_t *image, size_t rva, size_t target)
    {
        const int32_t disp = static_cast<int32_t>(static_cast<int64_t>(target) - static_cast<int64_t>(rva) - 7);
        return pitmod::build_guard::same_bytes(image + rva + 3, &disp, 4);
    }

    int filter(unsigned long code)
    {
        return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR || code == STATUS_GUARD_PAGE_VIOLATION
            ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
    }

    bool copy(void *to, const uint8_t *from, size_t n)
    {
        if (reinterpret_cast<uintptr_t>(from) < 0x10000)
            return false;
        __try
        {
            std::memcpy(to, from, n);
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            pitmod::build_guard::fault(pitmod::build_guard::Feature::game_reads);
            return false;
        }
    }
    template <class T>
    bool get(const uint8_t *p, size_t off, T *v) { return p != nullptr && copy(v, p + off, sizeof(T)); }

    // The game's list type: element size +0, count +0x48, elements in one block +0x4C, block +0x58.
    struct List
    {
        uint32_t stride = 0, count = 0, inline_count = 0;
        const uint8_t *data = nullptr;
    };
    bool get_list(const uint8_t *p, List *l)
    {
        return get(p, 0, &l->stride) && get(p, 0x48, &l->count) && get(p, 0x4C, &l->inline_count) && get(p, 0x58, &l->data) &&
            l->count < 4096 && l->stride >= 4 && l->stride < 0x10000;
    }

    void type_name(const List &types, int type, char (&out)[32])
    {
        out[0] = '\0';
        const uint8_t *entry = nullptr, *name = nullptr;
        if (type < 0 || static_cast<uint32_t>(type) >= types.count || static_cast<uint32_t>(type) >= types.inline_count)
            return;
        if (!get(types.data, static_cast<size_t>(types.stride) * static_cast<size_t>(type), &entry) || !get(entry, 8, &name))
            return;
        for (size_t i = 0; i + 1 < sizeof(out); ++i)
        {
            char c = 0;
            if (!get(name, i, &c) || c < 0x20 || c > 0x7E)
                c = 0;
            out[i] = c;
            out[i + 1] = '\0';
            if (c == 0)
                break;
        }
    }

    constexpr int kMaxLines = 600;   // per session, so the log can't grow without end
    int g_state = 0;                 // 0 = not checked, 1 = known version, -1 = another version
    int g_lines = 0;
    uint64_t g_forecast_at = 0, g_clock_at = 0, g_pit_at = 0, g_setup_at = 0;
    char g_last_slots[1024] = "", g_last_pit[256] = "", g_last_setup[128] = "";
    bool g_was_in_box = false, g_warned = false;
}

bool pitmod::game_probe::verify(const uint8_t *image, size_t image_size)
{
    // The three "lea rax, [object]" instructions of the getters, plus the functions whose layout we rely on.
    const pitmod::game_build::Addresses &a = A();
    if (!a.known())
        return false;
    for (const pitmod::game_build::Check &c : a.probe_checks)
        if (c.size == 0 || c.rva + 24 > image_size || !pitmod::build_guard::same_bytes(image + c.rva, c.bytes, c.size))
            return false;
    return lea_points_to(image, a.env_lea, a.env) && lea_points_to(image, a.drivers_lea, a.drivers) && lea_points_to(image, a.strategies_lea, a.strategies);
}

Forecast pitmod::game_probe::read_forecast(const uint8_t *base)
{
    Forecast f;
    const uint8_t *env = base + A().env, *types_at = nullptr;
    List slots, types;
    if (!get(env, kEnvTypes, &types_at) || types_at == nullptr || !get_list(types_at + 0x18, &types) || !get_list(env + kEnvForecast, &slots))
        return f;
    if (slots.stride != 0x1C)
        return f;
    f.count = static_cast<int>(slots.count);
    for (int i = 0; i < f.count && i < Forecast::kMaxSlots; ++i)
    {
        if (static_cast<uint32_t>(i) >= slots.inline_count)
            break;
        const size_t off = static_cast<size_t>(slots.stride) * static_cast<size_t>(i);
        if (!get(slots.data, off, &f.slots[i].hour) || !get(slots.data, off + 8, &f.slots[i].type) || !std::isfinite(f.slots[i].hour))
            return f;
        type_name(types, f.slots[i].type, f.slots[i].name);
    }
    const uint8_t *state = env + kEnvState;
    f.ok = get(env, kEnvClock, &f.clock) && get(env, kEnvRate, &f.rate) && get(state, kStateNow, &f.now) && get(state, kStateNext, &f.next) && get(state, kStateMix, &f.mix);
    type_name(types, f.now, f.now_name);
    type_name(types, f.next, f.next_name);
    return f;
}

Pit pitmod::game_probe::read_pit(const uint8_t *base)
{
    Pit p;
    const uint8_t *drivers = base + A().drivers, *mine = nullptr, *car = nullptr, *entry = nullptr, *active = nullptr;
    uint32_t id = 0, strategy = 0;
    List list;
    if (!get(drivers, 0xF40, &mine) || !get(mine, 0x15E0, &id) || !get(drivers, 0x668 + 8 * static_cast<size_t>(id & 63), &car) || car == nullptr)
        return p;
    if (!get(base + A().strategies, 0x2B80, &strategy) || !get_list(car + 0x40 + 0x1488, &list) || strategy >= list.count || strategy >= list.inline_count)
        return p;
    if (!get(list.data, static_cast<size_t>(list.stride) * strategy, &entry) || entry == nullptr)
        return p;
    if (!get(car, A().car_fuel + 0xA20, &p.tank) || !get(car, A().car_fuel + 0xB20, &p.capacity) || !get(entry, 0x108 + 0x1C, &p.request_add) || !get(entry, 0x90, &active) ||
        !copy(p.share, entry + 0x108 + 0x30, sizeof(p.share)) ||
        !get(entry, 0x108 + 0x18, &p.automatic) || !get(entry, 0x108 + 0x19, &p.refuel) || !get(entry, 0x158 + 0x1C, &p.auto_add))
        return p;
    if (!get(entry, 0x2C, &p.state) || !get(entry, 0x34, &p.stop_add))
        return p;
    p.active = active != nullptr && copy(p.values, active + 0x0C, sizeof(p.values));
    p.crew_ok = p.active && copy(p.crew, active, sizeof(p.crew));
    p.ok = true;
    // Unverified game version: the car's fuel offsets must give a sane tank (does nothing on a known build).
    char what[96];
    std::snprintf(what, sizeof(what), "fuel %.1f L of a %.1f L tank", p.tank, p.capacity);
    pitmod::build_guard::live(pitmod::build_guard::Feature::game_reads, std::isfinite(p.tank) && std::isfinite(p.capacity) && p.capacity > 1.0f &&
        p.capacity < 1000.0f && p.tank >= 0.0f && p.tank <= p.capacity + 0.5f, what);
    return p;
}

int pitmod::game_probe::read_crews(const uint8_t *base, CrewCar *out)
{
    const uint8_t *drivers = base + A().drivers;
    uint32_t strategy = 0;
    if (!get(base + A().strategies, 0x2B80, &strategy))
        return 0;
    int n = 0;
    for (size_t i = 0; i < kMaxCars; ++i)
    {
        const uint8_t *car = nullptr, *entry = nullptr, *data = nullptr, *model = nullptr, *path = nullptr;
        List list;
        uint8_t other = 0;
        CrewCar c;
        if (!get(drivers, 0x668 + 8 * i, &car) || car == nullptr || !get_list(car + 0x40 + 0x1488, &list) || strategy >= list.count || strategy >= list.inline_count)
            continue;
        if (!get(list.data, static_cast<size_t>(list.stride) * strategy, &entry) || !get(entry, 0x90, &data) || data == nullptr || !copy(c.crew, data, sizeof(c.crew)))
            continue;
        // The folder the game itself builds the name of pitcontroller.bin with (0xA304EF to 0xA3056D).
        if (!get(car, A().car_model, &model) || !get(model, 0x1D0, &other) || !get(model, other != 0 ? 0x28 : 0x1C8, &path) || path == nullptr)
            continue;
        for (size_t k = 0; k + 1 < sizeof(c.folder); ++k)
        {
            char ch = 0;
            if (!get(path, k, &ch) || ch == '\0')
                break;
            c.folder[k] = ch >= 32 && ch < 127 ? ch : '?';
        }
        get(car, 0x1528, &c.number);
        if (c.folder[0] != '\0')
            out[n++] = c;
    }
    return n;
}

void pitmod::game_probe::session_over()
{
    g_lines = 0;
    g_forecast_at = g_clock_at = g_pit_at = g_setup_at = 0;
    g_last_slots[0] = g_last_pit[0] = g_last_setup[0] = '\0';
    g_was_in_box = g_warned = false;
}

namespace
{
    const uint8_t *checked_base()
    {
        if (!pitmod::build_guard::allows(pitmod::build_guard::Feature::game_reads))
            return nullptr;
        const auto *base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
        if (g_state == 0)
        {
            const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
            g_state = verify(base, nt->OptionalHeader.SizeOfImage) ? 1 : -1;
            pitmod::log::line("Game reads: %s", g_state > 0 ? "game version known, rain forecast and pit data can be read (read only)" : "not the game version this was made for, off");
        }
        return g_state > 0 ? base : nullptr;
    }
}

Forecast pitmod::game_probe::live_forecast()
{
    const uint8_t *base = checked_base();
    return base == nullptr ? Forecast{} : read_forecast(base);
}

int pitmod::game_probe::live_crews(CrewCar *out)
{
    const uint8_t *base = checked_base();
    return base == nullptr ? 0 : read_crews(base, out);
}

Pit pitmod::game_probe::live_pit()
{
    const uint8_t *base = checked_base();
    return base == nullptr ? Pit{} : read_pit(base);
}

void pitmod::game_probe::update(uint64_t now_ms, bool in_box)
{
    const uint8_t *base = checked_base();
    if (base == nullptr || g_lines >= kMaxLines)
        return;

    if (now_ms >= g_forecast_at)
    {
        g_forecast_at = now_ms + 1000;
        const Forecast f = read_forecast(base);
        if (!f.ok)
        {
            if (!g_warned)
            {
                g_warned = true;
                ++g_lines;
                log::line("Probe: forecast not readable (yet)");
            }
        }
        else
        {
            char text[sizeof(g_last_slots)];
            int n = std::snprintf(text, sizeof(text), "%d slots:", f.count);
            for (int i = 0; i < f.count && i < Forecast::kMaxSlots && n > 0 && n < static_cast<int>(sizeof(text)) - 64; ++i)
                n += std::snprintf(text + n, sizeof(text) - static_cast<size_t>(n), " %.1f s %s (%d);", f.slots[i].hour, f.slots[i].name, f.slots[i].type);
            const bool changed = std::strcmp(text, g_last_slots) != 0;
            if (changed)
            {
                std::memcpy(g_last_slots, text, sizeof(text));
                ++g_lines;
                log::line("Probe: forecast %s", text);
            }
            if (changed || now_ms >= g_clock_at)
            {
                g_clock_at = now_ms + 30000;
                ++g_lines;
                log::line("Probe: weather clock %.1f s, rate %.3f, now %s (%d), next %s (%d), mix %.3f", f.clock, f.rate, f.now_name, f.now, f.next_name, f.next, f.mix);
            }
        }
    }

    // The fuel in the pit setup, whenever it changes: does changing the tyre lose the fuel amount?
    if (now_ms >= g_setup_at)
    {
        g_setup_at = now_ms + 100;
        const Pit p = read_pit(base);
        char text[sizeof(g_last_setup)] = "";
        if (p.ok)
            std::snprintf(text, sizeof(text), "add %.1f L, automatic %u, refuel %u, automatic setup would add %.1f L", p.request_add, p.automatic, p.refuel, p.auto_add);
        if (p.ok && std::strcmp(text, g_last_setup) != 0)
        {
            std::memcpy(g_last_setup, text, sizeof(text));
            ++g_lines;
            log::line("Probe: pit setup %s", text);
        }
    }

    // Every change during a stop, and the value left behind after it.
    if ((in_box || g_was_in_box) && (now_ms >= g_pit_at || in_box != g_was_in_box))
    {
        g_pit_at = now_ms + 100;
        const Pit p = read_pit(base);
        char text[sizeof(g_last_pit)];
        if (p.ok)
            std::snprintf(text, sizeof(text), "tank %.2f / %.1f L, this stop adds %.2f (state %d), request add %.2f, active %s [%.2f %.2f %.2f %.2f %.2f]", p.tank, p.capacity, p.stop_add, p.state, p.request_add,
                p.active ? "yes" : "no", p.values[0], p.values[1], p.values[2], p.values[3], p.values[4]);
        else
            std::snprintf(text, sizeof(text), "not readable");
        if (in_box != g_was_in_box || std::strcmp(text, g_last_pit) != 0)
        {
            std::memcpy(g_last_pit, text, sizeof(text));
            ++g_lines;
            log::line("Probe: %s %s", in_box ? "in the box:" : "left the box:", text);
        }
    }
    g_was_in_box = in_box;
}
