#include "crew_log.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "build_guard.h"
#include "fuel_count.h"
#include "game_build.h"
#include "game_tyre.h"
#include "log.h"

using namespace pitmod::crew_log;

namespace
{
    // Where the crew's function and the rest are in this game build (game_build.h; dev notes, Step 10 and "Port to 1.7.0.24").
    const pitmod::game_build::Addresses &A() { return pitmod::game_build::current(); }

    template <typename T>
    T at(const void *base, size_t offset)
    {
        T v;
        std::memcpy(&v, static_cast<const uint8_t *>(base) + offset, sizeof(v));
        return v;
    }

    // A script value: type at +1, contents at +8.
    Value read_value(const void *v)
    {
        Value out;
        if (v == nullptr)
            return out;
        const uint8_t type = at<uint8_t>(v, 1);
        if (type < 1 || type > 3)
            return out;
        out.type = static_cast<Value::Type>(type);
        out.bits = type == 1 ? at<uint8_t>(v, 8) : at<uint32_t>(v, 8);
        return out;
    }

    uint8_t *g_base = nullptr;
    void **g_slot = nullptr;        // as found at install, so uninstall puts back exactly that
    void *g_game_fn = nullptr;
    uint64_t pc_clock() { return GetTickCount64(); }
    uint64_t (*g_clock)() = &pc_clock;
    std::mutex g_stop_mutex;
    pitmod::CrewStop g_stop;
    pitmod::CrewStop::Car g_this_car;
    pitmod::RearShare g_learned;
    bool g_has_learned = false;
    bool g_button = false, g_button_known = false;
    std::atomic<bool> g_faulted{false};
    bool g_installed = false, g_was_in_box = false;
    CrewLog g_log;

    constexpr uint64_t kToldBeforeMs = 1000;

    // For tick(): how the crew's last request was made. Its object is in a fixed place in the game.
    constexpr uint64_t kSilentMs = 100, kPlayingMs = 500;
    void *g_object = nullptr;
    alignas(8) uint8_t g_self[16] = {};
    std::atomic<uint32_t> g_thread{0};
    std::atomic<uint64_t> g_called_at{0}, g_playing_until{0};
    bool g_told_thread = false;
    // v0.35.0 (crew_stop.h, wait_for_go): only if tick() was seen in the crew's own thread, because then the mod can ask for the crew's
    // "stop done" itself. Else the crew's own one is never kept back.
    bool g_wait_go = true;
    std::atomic<bool> g_tick_ok{false};
    // What the mod did itself in this stop, for the pictures.
    std::atomic<uint32_t> g_mod_tyres{0};
    std::atomic<float> g_mod_lift{-1.0f};       // -1 = the crew has the jack
    std::atomic<bool> g_mod_done{false};

    std::atomic<CallFn> g_original{nullptr};

    // v1.1.0 (repair_control.h), all under g_stop_mutex.
    pitmod::repair::Settings g_repair;
    uint64_t g_repair_until = 0;                // 0 = not allowed: the game decides
    pitmod::repair::Stop g_repair_stop;

    std::atomic<bool> g_others_on{false};       // also off after an error; the player's own crew is not affected
    pitmod::OtherCrews g_others;

    // v0.37.0 (fuel_count.h): the crew's own fuel count, found in the crew's thread and ended there after a press.
    bool g_crew_finish = true;                  // the setting; under g_stop_mutex
    pitmod::FuelCount g_count;                  // only in the crew's thread
    bool g_count_off = false;                   // memory around the crew's values could not be read: not looked at again in this stop
    struct CountTold
    {
        bool found = false, written = false, missing = false, failed = false, ended = false, late = false;
    } g_count_told;
    alignas(16) uint8_t g_window[pitmod::FuelCount::kSize];

    // The readable part of the memory around the crew's fuel value; false if there is none.
    bool copy_window(uintptr_t at, uintptr_t *from, size_t *size)
    {
        MEMORY_BASIC_INFORMATION mi{};
        if (VirtualQuery(reinterpret_cast<const void *>(at), &mi, sizeof(mi)) != sizeof(mi) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) == 0 || (mi.Protect & PAGE_GUARD) != 0)
            return false;
        const uintptr_t lo = reinterpret_cast<uintptr_t>(mi.BaseAddress), hi = lo + mi.RegionSize;
        const uintptr_t a = std::max(at - pitmod::FuelCount::kBelow, lo), b = std::min(at + pitmod::FuelCount::kAbove, hi);
        if (b <= a)
            return false;
        __try
        {
            std::memcpy(g_window, reinterpret_cast<const void *>(a), b - a);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
        *from = a;
        *size = b - a;
        return true;
    }

    // Ends the count: only a number of the script's own (type 3) that still holds what it should.
    bool write_count(uintptr_t at, float expected, float value)
    {
        __try
        {
            auto *p = reinterpret_cast<uint8_t *>(at);
            float now;
            std::memcpy(&now, p, 4);
            if (p[-7] != 3 || !std::isfinite(now) || std::fabs(now - expected) > 0.5f + 0.01f * std::fabs(expected))
                return false;
            std::memcpy(p, &value, 4);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    // One fuel step of the player's crew, before it goes to the game (its own litres). After a press, with the setting on, the count
    // is ended here, in the crew's own thread.
    void count_step(void **values, float litres)
    {
        if (g_count_off)
            return;
        const auto at = reinterpret_cast<uintptr_t>(values[1]);
        uintptr_t from = 0;
        size_t size = 0;
        if (at == 0 || !copy_window(at, &from, &size))
        {
            g_count_off = true;
            g_log.note("Pit button: the crew's values can't be read, its fuel count is not looked for (the mod ends a stop as before)");
            return;
        }
        g_count.step(at, from, g_window, size, litres);
        bool end = false;
        {
            std::lock_guard<std::mutex> lock(g_stop_mutex);
            end = g_crew_finish && g_stop.pressed() && !g_stop.released() && !g_stop.crew_ends() && !g_stop.count_failed();
        }
        if (!end || g_count_told.written)
            return;
        const float value = g_count.end_value();
        if (!g_count.found() || !std::isfinite(value))
        {
            if (!g_count_told.missing)
            {
                g_count_told.missing = true;
                g_log.note("Pit button: the crew's fuel count was not found (" + g_count.describe() + "), the mod ends the stop as before");
            }
            return;
        }
        g_count_told.written = true;
        if (!write_count(g_count.address(), g_count.expected(), value))
        {
            g_log.note("Pit button: the crew's fuel count could not be ended (" + g_count.describe() + "), the mod ends the stop as before");
            return;
        }
        {
            std::lock_guard<std::mutex> lock(g_stop_mutex);
            g_stop.count_ended();
        }
        char s[96];
        std::snprintf(s, sizeof(s), " set to %.2f: the crew finishes the stop (hose off, go sign)", value);
        g_log.note("Pit button: ended the crew's fuel count (" + g_count.describe() + ")," + s);
    }

    // What became of it, once each.
    void count_news()
    {
        bool failed, ended, late;
        float clock;
        {
            std::lock_guard<std::mutex> lock(g_stop_mutex);
            failed = g_stop.count_failed();
            ended = g_stop.crew_ended();
            late = g_stop.crew_late();
            clock = g_stop.clock();
        }
        char s[160];
        if (failed && !g_count_told.failed)
        {
            g_count_told.failed = true;
            g_log.note("Pit button: the crew went on fuelling after its count was ended, the mod ends the stop as before");
        }
        if (ended && !g_count_told.ended)
        {
            g_count_told.ended = true;
            std::snprintf(s, sizeof(s), "Pit button: the crew ended the stop itself (hose off, go sign), %.2f s after the stop began", clock);
            g_log.note(s);
        }
        if (late && !g_count_told.late)
        {
            g_count_told.late = true;
            std::snprintf(s, sizeof(s), "Pit button: the crew did not end the stop within %.0f s, the mod ends it", pitmod::CrewStop::kCrewEndMs / 1000.0);
            g_log.note(s);
        }
#if PITMOD_DEV
        if (!g_count_told.found && (g_count.found() || g_count.given_up()))
        {
            g_count_told.found = true;      // also in stops without a press: shows whether it would work
            g_log.note("Crew fuel count: " + g_count.describe());
        }
#endif
    }

    // The values are read before the call, because the game may reuse them for the answer.
    bool read_in(int request, void **args, Call *c)
    {
        __try
        {
            const void *self = args[0];
            if (request < 0 || request >= kRequests || self == nullptr || at<uint8_t>(self, 1) != 7)
                return false;
            const void *crew = at<const void *>(self, 8);
            const void *car = at<const void *>(reinterpret_cast<void *(*)()>(g_base + A().drivers_fn)(), 0xF40);
            if (crew == nullptr || car == nullptr || at<int>(crew, 0) != at<int>(car, 0x1528))
                return false;
            c->request = request;
            c->count = value_count(request);
            for (int i = 0; i < c->count; ++i)
                c->in[i] = read_value(args[1 + i]);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            pitmod::build_guard::fault(pitmod::build_guard::Feature::crew);
            g_faulted = true;
            return false;
        }
    }

    // Another car's crew: its number and the one value we note.
    bool read_other(int request, void **args, int *crew, Value *in)
    {
        __try
        {
            const void *self = args[0];
            if (self == nullptr || at<uint8_t>(self, 1) != 7 || at<const void *>(self, 8) == nullptr)
                return false;
            *crew = at<int>(at<const void *>(self, 8), 0);
            if (value_count(request) > 0)
                *in = read_value(args[1]);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            pitmod::build_guard::fault(pitmod::build_guard::Feature::other_crews);
            g_others_on = false;
            return false;
        }
    }
    bool read_answer(const void *result, Value *out)
    {
        __try
        {
            *out = read_value(result);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            pitmod::build_guard::fault(pitmod::build_guard::Feature::other_crews);
            g_others_on = false;
            return false;
        }
    }

    bool read_out(const void *result, Call *c)
    {
        __try
        {
            c->out = read_value(result);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            pitmod::build_guard::fault(pitmod::build_guard::Feature::crew);
            g_faulted = true;
            return false;
        }
    }

    float number(const Value &v)
    {
        float f = 0;
        if (v.type == Value::Type::number)
            std::memcpy(&f, &v.bits, sizeof(f));
        return f;
    }

    Value whole(int i) { return {Value::Type::integer, static_cast<uint32_t>(i)}; }
    Value number(float f)
    {
        Value v{Value::Type::number, 0};
        std::memcpy(&v.bits, &f, sizeof(f));
        return v;
    }

    // A request of our own, the way the crew's script makes it: same object, same function. Returns the answer, if there is one.
    Value ask(void *object, void **args, int request, Value a = {}, Value b = {})
    {
        alignas(8) uint8_t v[2][16] = {}, result[16] = {};
        for (int i = 0; i < 2; ++i)
        {
            const Value &from = i == 0 ? a : b;
            v[i][1] = static_cast<uint8_t>(from.type);
            std::memcpy(v[i] + 8, &from.bits, sizeof(from.bits));
        }
        void *values[4] = {args[0], v[0], v[1], nullptr};
        g_original.load(std::memory_order_acquire)(object, request, result, values);
        return read_value(result);
    }

    // The game's "yes" becomes the "no" it writes itself for an undamaged car (0x49E974: type 1 at +1, one byte at +8).
    bool write_no(void *result)
    {
        __try
        {
            auto *r = static_cast<uint8_t *>(result);
            if (r[0] == 1 || r[1] != 1)
                return false;
            r[8] = 0;
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    // v1.1.0: the player's crew was told yes to #4 (aero damage) or #14 (suspension of a wheel). The damage comes from the game's own
    // #17 / #21, which only read it and which the crew asks next anyway.
    void repair_answer(void *object, void **values, void *result, Call *c)
    {
        namespace rp = pitmod::repair;
        rp::Settings s;
        {
            std::lock_guard<std::mutex> lock(g_stop_mutex);
            if (!g_repair.changes_answers() || c->ms >= g_repair_until)
                return;
            s = g_repair;
        }
        const bool aero = c->request == 4;
        const int wheel = !aero && c->in[0].type == Value::Type::integer && c->in[0].bits < 4 ? static_cast<int>(c->in[0].bits) : -1;
        if (!aero && wheel < 0)
            return;
        const Value v = aero ? ask(object, values, 17) : ask(object, values, 21, whole(wheel));
        const float damage = number(v);
        const bool known = v.type == Value::Type::number && std::isfinite(damage) && damage > 0;
        rp::Decision d = aero ? rp::aero(s, damage, known) : rp::suspension(s, wheel, damage, known);
        if (d.skip && !write_no(result))
        {
            d.skip = false;
            d.text += ", BUT the answer could not be changed: the game decides";
        }
        if (d.skip)
            c->out.bits = 0;
        g_log.note(d.text);
        std::lock_guard<std::mutex> lock(g_stop_mutex);
        if (aero)
        {
            g_repair_stop.aero_asked = true;
            g_repair_stop.aero_skipped = d.skip;
            g_repair_stop.aero = damage;
        }
        else
        {
            const unsigned bit = 1u << wheel;
            g_repair_stop.wheels_asked |= bit;
            g_repair_stop.wheels_skipped = d.skip ? g_repair_stop.wheels_skipped | bit : g_repair_stop.wheels_skipped & ~bit;
            g_repair_stop.suspension[wheel] = damage;
        }
    }

    // A body part has come off (#13): not changed, only noted, because the crew may then repair the body although #4 was no.
    void parts_off()
    {
        {
            std::lock_guard<std::mutex> lock(g_stop_mutex);
            if (!g_repair_stop.aero_skipped || g_repair_stop.parts_off)
                return;
            g_repair_stop.parts_off = true;
        }
        g_log.note("Repair control: a body part has come off (#13 yes, not changed): the crew may still repair the body");
    }

    // Two tyres (front: 0 and 1, rear: 2 and 3), with the requests, values and order the crew uses for them (tests H to J). First the
    // compound of both: if an answer is not what it should be, nothing is done and the crew has to do it. *kind 0: any, filled in.
    bool fit_tyres(void *object, void **args, int first, int *kind, float left, float right)
    {
        const int kWheels[] = {first, first + 1};
        Value compound[2];
        for (int i = 0; i < 2; ++i)
        {
            compound[i] = ask(object, args, 2, whole(kWheels[i]));
            const int c = compound[i].type == Value::Type::integer ? static_cast<int>(compound[i].bits) : 0;
            if (*kind == 0 && (c == 1 || c == 2 || c == 4 || c == 8 || c == 16 || c == 32))
                *kind = c;
            if (c == 0 || c != *kind)
                return false;
        }
        for (int i = 0; i < 2; ++i)
        {
            ask(object, args, 32, whole(kWheels[i]), compound[i]);
            Value pressure = ask(object, args, 25, whole(kWheels[i]), number(i == 0 ? left : right));   // correction in kPa
            if (pressure.type != Value::Type::number)
                pressure = number(0.0f);
            ask(object, args, 31, whole(kWheels[i]), pressure);
            ++g_mod_tyres;
            char s[128];
            std::snprintf(s, sizeof(s), "Pit button: FITTED tyre %d (#32 compound %d, #31 %.3f)", kWheels[i], static_cast<int>(compound[i].bits), number(pressure));
            g_log.note(s);
        }
        return true;
    }

    // What CrewStop wants to ask for by itself.
    void carry_out(void *object, void **values, const pitmod::CrewStop::Extra &e)
    {
        if (e.front_tyres)
        {
            int kind = 0;
            const bool ok = fit_tyres(object, values, 0, &kind, e.front_share, e.front_right);
            std::lock_guard<std::mutex> lock(g_stop_mutex);
            g_stop.front_fitted(ok, kind);
            char s[96];
            std::snprintf(s, sizeof(s), "Pit button: front tyres %s, %.2f s after the stop began", ok ? "done by the mod" : "left to the crew", g_stop.clock());
            g_log.note(s);
        }
        if (e.rear_tyres)
        {
            int kind = e.rear_compound;
            const bool ok = fit_tyres(object, values, 2, &kind, e.rear_share, e.rear_right);
            if (!ok)
                g_log.note("Pit button: the rear tyres could not be fitted, the crew has to do it");
            std::lock_guard<std::mutex> lock(g_stop_mutex);
            g_stop.rear_fitted(ok);
            char s[96];
            std::snprintf(s, sizeof(s), "Pit button: rear tyres %s, %.2f s after the stop began", ok ? "done by the mod" : "left to the crew", g_stop.clock());
            g_log.note(s);
        }
        if (e.lift)
        {
            ask(object, values, 30, number(e.lift_to));
            g_mod_lift = e.lift_to;
            if (e.lift_to <= 0)
                g_log.note("Pit button: the car is down (#30 -> 0)");
        }
        if (e.done)
        {
            ask(object, values, 29);
            g_mod_done = true;
            float added = 0, kept_out = 0;
            {
                std::lock_guard<std::mutex> lock(g_stop_mutex);
                added = g_stop.added();
                kept_out = g_stop.kept_out();
            }
            char s[128];
            std::snprintf(s, sizeof(s), "Pit button: STOP DONE sent (#29), %.2f L went in, %.2f L kept out so far", added, kept_out);
            g_log.note(s);
        }
    }

    std::string text(const Value &v)
    {
        char s[32] = "-";
        float f;
        std::memcpy(&f, &v.bits, sizeof(f));
        switch (v.type)
        {
        case Value::Type::none: break;
        case Value::Type::boolean: std::snprintf(s, sizeof(s), "%s", v.bits != 0 ? "yes" : "no"); break;
        case Value::Type::integer: std::snprintf(s, sizeof(s), "%d", static_cast<int>(v.bits)); break;
        case Value::Type::number: std::snprintf(s, sizeof(s), "%.3f", f); break;
        }
        return s;
    }

    bool same(const Call &a, const Call &b, bool *only_numbers)
    {
        bool equal = true;
        *only_numbers = true;
        const auto check = [&](const Value &x, const Value &y) {
            if (x == y)
                return;
            equal = false;
            if (x.type != Value::Type::number || y.type != Value::Type::number)
                *only_numbers = false;
        };
        for (int i = 0; i < 3; ++i)
            check(a.in[i], b.in[i]);
        check(a.out, b.out);
        return equal;
    }
}

uint64_t pitmod::crew_log::hooked_call(void *object, int request, void *result, void **values)
{
    Call c;
    const bool mine = !g_faulted && read_in(request, values, &c);
    const CallFn original = g_original.load(std::memory_order_acquire);
    if (!mine)
    {
        int crew = -1;
        Value in, out;
        const bool note = g_others_on && !g_faulted && OtherCrews::wanted(request) && read_other(request, values, &crew, &in);
        const uint64_t r = original(object, request, result, values);
        // Only #3 and #0 have an answer.
        if (note && ((request != 3 && request != 0) || read_answer(result, &out)))
            g_others.add(crew, g_clock(), request, in.type == Value::Type::integer ? static_cast<int>(in.bits) : -1, number(in),
                out.type == Value::Type::integer ? static_cast<float>(static_cast<int>(out.bits)) : number(out));
        return r;
    }

    c.ms = g_clock();
    CrewStop::Request q;
    q.ms = c.ms;
    q.number = request;
    if (c.count > 0 && c.in[0].type == Value::Type::integer)
        q.wheel = static_cast<int>(c.in[0].bits);
    q.value = number(c.in[0]);
    if (request == 25 && c.count > 1)
        q.share = number(c.in[1]);
    if (request == 24)
    {
        g_count.reset();                    // the first question of every stop
        g_count_told = {};
        g_count_off = false;
        std::lock_guard<std::mutex> lock(g_stop_mutex);
        g_repair_stop = {};
    }
    else if (request == 36)
        count_step(values, q.value);
    float pass_on = q.value;
    bool keep_back = false;
    {
        std::lock_guard<std::mutex> lock(g_stop_mutex);
        g_stop.wait_for_go(g_wait_go && g_tick_ok);
        pass_on = g_stop.before(q);
        keep_back = g_stop.keep_back(q);
    }
    if (keep_back)
    {
        char s[128];
        if (request == 29)
            std::snprintf(s, sizeof(s), "Pit button: kept the crew's \"stop done\" (#29) from the game: too soon, the crew alone waits longer");
        else
            std::snprintf(s, sizeof(s), "Pit button: kept the crew's #%d for tyre %d from the game, it is already on", request, q.wheel);
        g_log.note(s);
        return 0;   // these requests have no answer
    }
    g_object = object;
    std::memcpy(g_self, values[0], sizeof(g_self));
    g_thread = GetCurrentThreadId();
    g_called_at = c.ms;
    uint64_t r;
    if (pass_on != q.value)
    {
        // The crew's own value is left alone: the game gets a copy with the other number.
        uint8_t v[16] = {};
        v[1] = 3;
        std::memcpy(v + 8, &pass_on, sizeof(pass_on));
        void *changed[4] = {values[0], v, nullptr, nullptr};
        r = original(object, request, result, changed);
        std::memcpy(&c.in[0].bits, &pass_on, sizeof(pass_on));
    }
    else
        r = original(object, request, result, values);
    if (!read_out(result, &c))
        return r;
    if (c.out.type == Value::Type::boolean && c.out.bits != 0)
    {
        if (request == 4 || request == 14)
            repair_answer(object, values, result, &c);
        else if (request == 13)
            parts_off();
    }
    g_log.add(c);
    if (request == 0)
        g_count.target(number(c.out));      // what the crew will count to

    q.yes = c.out.type == Value::Type::boolean && c.out.bits != 0;
    q.answer = c.out.type == Value::Type::integer ? static_cast<int>(c.out.bits) : -1;
    CrewStop::Extra e;
    {
        std::lock_guard<std::mutex> lock(g_stop_mutex);
        e = g_stop.after(q);
        if (e.learned)
        {
            g_learned = e.share;
            g_has_learned = true;
        }
    }
    carry_out(object, values, e);
    count_news();
    return r;
}

void pitmod::crew_log::listen_to_others(bool on)
{
    if (on == g_others_on)
        return;
    g_others.reset();
    g_others_on = on;
}

std::vector<pitmod::OtherCrews::Stop> pitmod::crew_log::take_other_stops() { return g_others.take(); }

void pitmod::crew_log::set_playing(uint64_t now_ms, bool yes) { g_playing_until = yes ? now_ms + kPlayingMs : 0; }

void pitmod::crew_log::tick(uint64_t now_ms)
{
    if (!g_tick_ok && g_thread != 0 && GetCurrentThreadId() == g_thread)
        g_tick_ok = true;
    if (g_original.load(std::memory_order_acquire) == nullptr || g_faulted || g_object == nullptr || now_ms >= g_playing_until || now_ms < g_called_at + kSilentMs)
        return;
    {
        std::lock_guard<std::mutex> lock(g_stop_mutex);
        if (!g_stop.working())
        {
            g_stop.tick(now_ms);            // only its clock goes on
            g_told_thread = false;
            return;
        }
    }
    const uint32_t thread = GetCurrentThreadId();
    if (!g_told_thread)
    {
        g_told_thread = true;
        char s[128];
        std::snprintf(s, sizeof(s), "Pit button: the crew is silent, the mod %s (crew's thread %u, pit menu's thread %u)",
            thread == g_thread ? "goes on with the stop" : "can't go on, the crew does it", g_thread.load(), thread);
        g_log.note(s);
    }
    Call c;
    void *values[4] = {g_self, nullptr, nullptr, nullptr};
    if (thread != g_thread || !read_in(29, values, &c))     // 29 has no values: this only checks that it is still the player's crew
        return;
    CrewStop::Extra e;
    {
        std::lock_guard<std::mutex> lock(g_stop_mutex);
        e = g_stop.tick(now_ms);
    }
    carry_out(g_object, values, e);
    count_news();
}

CrewLog &pitmod::crew_log::use_for_test(uint8_t *image, CallFn original, uint64_t (*clock)())
{
    g_clock = clock != nullptr ? clock : &pc_clock;
    g_stop = CrewStop{};
    g_this_car = {};
    g_has_learned = false;
    g_mod_tyres = 0;
    g_mod_lift = -1.0f;
    g_mod_done = false;
    g_object = nullptr;
    g_playing_until = 0;
    g_tick_ok = false;
    g_wait_go = true;
    g_crew_finish = true;
    g_count.reset();
    g_count_off = false;
    g_count_told = {};
    g_repair = {};
    g_repair_until = 0;
    g_repair_stop = {};
    g_button = g_button_known = true;
    g_base = image;
    g_original = original;
    g_faulted = false;
    return g_log;
}

int pitmod::crew_log::value_count(int request)
{
    switch (request)
    {
    case 1: case 2: case 14: case 15: case 21: case 22: case 23: case 26: case 27: case 30: case 34: case 35: case 36: return 1;
    case 25: case 31: case 32: return 2;
    case 33: return 3;
    default: return 0;
    }
}

void CrewLog::line(std::string s)
{
    if (m_written >= kMaxLines)
        return;
    if (++m_written == kMaxLines)
        s = "Crew: too many lines, the rest of this session is not written";
    m_lines.push_back(std::move(s));
}

void CrewLog::note(std::string s)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_lines.push_back(std::move(s));
}

void CrewLog::add(const Call &c)
{
    if (c.request < 0 || c.request >= kRequests)
        return;
    std::lock_guard<std::mutex> lock(m_mutex);
    const size_t wheel = c.count > 0 && c.in[0].type == Value::Type::integer && c.in[0].bits < 8 ? c.in[0].bits : 0;
    Seen &s = m_seen[c.request][wheel];
    bool only_numbers = false;
    const bool equal = s.used && same(s.last, c, &only_numbers);
    const bool pause = s.used && c.ms - s.last.ms >= kPauseMs;
    const bool was_used = s.used;
    if (s.calls == 0)
        s.first = c.ms;
    ++s.calls;
    s.last = c;
    const bool write = !s.used || pause || (!equal && (!only_numbers || c.ms - s.written_at >= kSlowMs));
    if (!write)
    {
        ++s.since;
        return;
    }
    char head[96];
    const double t = m_in_box && c.ms >= m_box_at ? static_cast<double>(c.ms - m_box_at) / 1000.0 : -1.0;
    if (t >= 0)
        std::snprintf(head, sizeof(head), "Crew: %6.2f s  #%d (", t, c.request);
    else
        std::snprintf(head, sizeof(head), "Crew: not in the box  #%d (", c.request);
    std::string out = head;
    for (int i = 0; i < c.count; ++i)
        out += (i > 0 ? ", " : "") + text(c.in[i]);
    out += ") -> " + text(c.out);
    if (s.since > 0)
        out += "  [" + std::to_string(s.since) + " not written]";
#if PITMOD_DEV
    if (m_damage_on && damage::repair_request(c.request))
    {
        if (was_used && !pause && !equal && only_numbers)
            out += "  Repair progress?";
        out += "  | Damage: " + damage::text(m_damage);
    }
#else
    (void)was_used;
#endif
    line(std::move(out));
    s.used = true;
    s.since = 0;
    s.written_at = c.ms;
}

#if PITMOD_DEV
void CrewLog::set_damage(const damage::Values &v, bool on)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_damage = v;
    m_damage_on = on;
}
#endif

std::vector<std::string> CrewLog::take()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> out;
    out.swap(m_lines);
    return out;
}

void CrewLog::stopped(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_in_box = true;
    m_box_at = now_ms;
    for (auto &r : m_seen)
        for (Seen &s : r)
            s.calls = 0;
    line("Crew: the car stopped in the box");
}

void CrewLog::left(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    char s[128];
    std::snprintf(s, sizeof(s), "Crew: the car left the box after %.2f s", static_cast<double>(now_ms - m_box_at) / 1000.0);
    line(s);
    for (int r = 0; r < kRequests; ++r)
        for (int w = 0; w < 8; ++w)
        {
            const Seen &e = m_seen[r][w];
            if (e.calls == 0)
                continue;
            const auto since = [&](uint64_t ms) { return (static_cast<double>(ms) - static_cast<double>(m_box_at)) / 1000.0; };
            std::snprintf(s, sizeof(s), "Crew: total #%d/%d: %u times, from %.2f to %.2f s", r, w, e.calls, since(e.first), since(e.last.ms));
            line(s);
        }
    m_in_box = false;
}

void CrewLog::reset()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto &r : m_seen)
        for (Seen &s : r)
            s = Seen{};
    m_lines.clear();
    m_written = 0;
    m_in_box = false;
}

CrewLog::Facts CrewLog::facts()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Facts f;
    if (!m_in_box)
        return f;
    for (const Seen &s : m_seen[31])
        f.tyres += s.calls;
    f.fuel_calls = m_seen[36][0].calls;
    f.fuel_ms = m_seen[36][0].last.ms;
    if (m_seen[30][0].calls > 0)
        f.lift = number(m_seen[30][0].last.in[0]);
    f.done = m_seen[29][0].calls > 0;
    // Asked once, right at the start: that can be just before stopped(), so by its time, not by its count.
    const Seen &told = m_seen[0][0];
    if (told.used && told.last.ms + kToldBeforeMs >= m_box_at && told.last.out.type == Value::Type::number)
        f.fuel_told = number(told.last.out);
    return f;
}

pitmod::crew_log::StopFacts pitmod::crew_log::stop_facts()
{
    StopFacts f;
    static_cast<CrewLog::Facts &>(f) = g_log.facts();
    f.mod_tyres = g_mod_tyres;
    if (g_mod_lift >= 0)
        f.lift = g_mod_lift;
    f.done = f.done || g_mod_done;
    return f;
}

bool pitmod::crew_log::verify(const uint8_t *image, size_t image_size, uint64_t ptr_base, const char **why)
{
    *why = "not the game version this was made for";
    const pitmod::game_build::Addresses &a = A();
    if (!a.known() || a.crew_slot + 8 > image_size)
        return false;
    for (const pitmod::game_build::Check &c : a.crew_checks)
        if (c.size == 0 || c.rva + c.size > image_size || !pitmod::build_guard::same_bytes(image + c.rva, c.bytes, c.size))
            return false;
    const uint64_t original = ptr_base + a.crew_fn;   // the pointer must still hold the game's own function
    if (!pitmod::build_guard::same_bytes(image + a.crew_slot, &original, sizeof(original)))
    {
        *why = "the crew's function is not where it should be (changed by something else?)";
        return false;
    }
    *why = "";
    return true;
}

namespace
{
    // FNV-1a of a piece of game code; 0 if it can't be read.
    uint64_t code_hash(const uint8_t *image, size_t from, size_t to)
    {
        __try
        {
            uint64_t h = 0xcbf29ce484222325ull;
            for (size_t i = from; i < to; ++i)
                h = (h ^ image[i]) * 0x100000001b3ull;
            return h;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return 0;
        }
    }
}

bool pitmod::crew_log::verify_button(const uint8_t *image, size_t image_size)
{
    if (!A().known())
        return false;
    for (const pitmod::game_build::Range &c : A().button_code)
    {
        if (c.to <= c.from || c.to > image_size || code_hash(image, c.from, c.to) != c.hash)
            return false;
    }
    return true;
}

int pitmod::crew_log::game_mode()
{
    if (!g_installed || !g_button_known)
        return 0;
    __try
    {
        return at<int>(g_base, A().game_mode);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        pitmod::build_guard::fault(pitmod::build_guard::Feature::pit_button);
        return 0;
    }
}

bool pitmod::crew_log::button_known() { return g_button_known; }

void pitmod::crew_log::set_button(bool on)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    g_button = on;
}

void pitmod::crew_log::set_wait_for_go(bool on)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    g_wait_go = on;
}

void pitmod::crew_log::set_crew_finish(bool on)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    g_crew_finish = on;
}

void pitmod::crew_log::set_repair_control(uint64_t now_ms, const repair::Settings &s, bool allowed)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    g_repair = s;
    g_repair_until = allowed && s.changes_answers() ? now_ms + kRepairMs : 0;
}

bool pitmod::crew_log::take_repair_stop(repair::Stop *s)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    if (!g_repair_stop.any())
        return false;
    *s = g_repair_stop;
    g_repair_stop = {};
    return true;
}

void pitmod::crew_log::set_car(const CrewStop::Car &car)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    g_this_car = car;
    g_stop.set_car(car);
}

bool pitmod::crew_log::take_learned(RearShare *share)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    if (!g_has_learned)
        return false;
    g_has_learned = false;
    *share = g_learned;
    return true;
}

#if PITMOD_DEV
bool pitmod::crew_log::take_measured(CrewStop::Measured *m)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    return g_stop.take_measured(m);
}
#endif

void pitmod::crew_log::request_without_tyres(bool yes)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    g_stop.request_without_tyres(yes);
}

const char *pitmod::crew_log::press(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    if (!g_button)
        return "switched off";
    if (!g_button_known)
        return "not possible with this game version";
    if (g_faulted)
        return "switched off after an error";
    return g_stop.press(now_ms);
}

ButtonState pitmod::crew_log::button_state(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    ButtonState s;
    s.can_press = g_button && g_button_known && !g_faulted && g_stop.can_press(now_ms);
    s.pressed = g_stop.pressed();
    s.released = g_stop.released();
    s.crew_ended = g_stop.crew_ended();
    s.finishing = g_stop.finishing();
    s.never = g_stop.never();
    s.holding = g_stop.holding();
    s.rear_problem = g_stop.waits_for_rear() ? g_stop.rear_problem() : "";
    s.added = g_stop.added();
    s.left_s = g_stop.left_s();
    s.repair_box = g_stop.repair_box();
    s.repair_pressed = g_stop.repair_pressed();
    s.repair_message = g_stop.repair_message(now_ms);
    s.repair_s = g_stop.repair_s(now_ms);
    return s;
}

void pitmod::crew_log::repair_tick(uint64_t now_ms, bool playing)
{
    std::lock_guard<std::mutex> lock(g_stop_mutex);
    g_stop.repair_tick(now_ms, playing);
}

std::string pitmod::crew_log::button_text(const ButtonState &s)
{
    // v0.48.0: the fuel bar shows REPAIRING itself (FuelBar::set_repair); this text is for the log and the hint line under it.
    if (s.repair_box && !s.can_press)
        return s.repair_pressed ? "Repairing, repair not finished, the crew finishes" : "Repairing";
    if (s.can_press)
        return "Pit button: stop the fuel and go";
    if (!s.pressed)
        return "";
    if (s.released || s.crew_ended)
        return "GO!";
    char text[64];
    const int left = std::max(1, static_cast<int>(std::ceil(s.left_s)));
    if (*s.holding == '\0')
    {
        if (s.finishing && s.left_s <= 0)
            return "Fuel stopped, the crew finishes";
        std::snprintf(text, sizeof(text), s.left_s > 0 ? "Fuel stopped, %d s left" : "Fuel stopped", left);
        return text;
    }
    if (s.never || std::strcmp(s.holding, "tyres") != 0)
        return "Fuel stopped, the crew finishes";
    if (s.left_s < 0)
        return "Fuel stopped, changing tyres";
    std::snprintf(text, sizeof(text), "Fuel stopped, changing tyres, %d s left", left);
    return text;
}

bool pitmod::crew_log::install(const char **why)
{
    *why = "";
    if (g_installed)
        return true;
    if (!pitmod::build_guard::allows(pitmod::build_guard::Feature::crew))
    {
        *why = "not available on this game version (build guard)";
        return false;
    }
    auto *base = reinterpret_cast<uint8_t *>(GetModuleHandleW(nullptr));
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
    if (!verify(base, nt->OptionalHeader.SizeOfImage, reinterpret_cast<uint64_t>(base), why))
        return false;
    g_base = base;
    g_log.reset();
    g_was_in_box = false;
    g_button_known = pitmod::build_guard::allows(pitmod::build_guard::Feature::pit_button) && verify_button(base, nt->OptionalHeader.SizeOfImage);
    {
        std::lock_guard<std::mutex> lock(g_stop_mutex);
        g_stop = CrewStop{};
        g_stop.set_car(g_this_car);
        g_has_learned = false;
    }
    g_slot = reinterpret_cast<void **>(base + A().crew_slot);
    g_game_fn = base + A().crew_fn;
    g_original.store(reinterpret_cast<CallFn>(g_game_fn), std::memory_order_release);
    g_installed = game_tyre::swap_slot(g_slot, g_game_fn, reinterpret_cast<void *>(&hooked_call));
    if (!g_installed)
        *why = "could not connect to the pit crew";
    return g_installed;
}

void pitmod::crew_log::uninstall()
{
    g_playing_until = 0;
    if (!g_installed)
        return;
    game_tyre::swap_slot(g_slot, reinterpret_cast<void *>(&hooked_call), g_game_fn);
    g_installed = false;
}

bool pitmod::crew_log::installed() { return g_installed; }

#if PITMOD_DEV
void pitmod::crew_log::set_damage(const damage::Values &v, bool on) { g_log.set_damage(v, on); }
#endif

void pitmod::crew_log::update(uint64_t now_ms, bool in_box)
{
    if (!g_installed)
        return;
    if (in_box && !g_was_in_box)
    {
        g_log.stopped(now_ms);
        g_mod_tyres = 0;
        g_mod_lift = -1.0f;
        g_mod_done = false;
    }
    else if (!in_box && g_was_in_box)
        g_log.left(now_ms);
    g_was_in_box = in_box;
    for (const std::string &s : g_log.take())
    {
#if !PITMOD_DEV
        if (!s.starts_with("Pit button:") && !s.starts_with("Repair control:"))
            continue;                  // the release keeps what the pit button and the repair control did; every call of the crew only goes to the dev log
#endif
        log::line("%s", s.c_str());
    }
    static bool told = false;
    if (g_faulted && !told)
    {
        told = true;
        log::line("Crew: a value could not be read, listening stopped until the game is started again");
    }
}
