#include "self_check.h"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

using pitmod::game_build::Addresses;
using pitmod::game_build::Check;
using pitmod::game_build::Range;
using pitmod::self_check::Checker;
using pitmod::self_check::Feature;
using pitmod::self_check::FeatureResult;
using pitmod::self_check::Image;

namespace
{
    int filter(unsigned long code)
    {
        return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR || code == STATUS_GUARD_PAGE_VIOLATION
            ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
    }

    bool guarded_copy(const uint8_t *from, void *to, size_t n)
    {
        __try
        {
            std::memcpy(to, from, n);
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    bool guarded_fnv(const uint8_t *from, size_t n, uint64_t *out)
    {
        __try
        {
            uint64_t h = 0xcbf29ce484222325ull;
            for (size_t i = 0; i < n; ++i)
                h = (h ^ from[i]) * 0x100000001b3ull;
            *out = h;
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    // One pass over [from, to) of the code; a pattern may run on to `limit`. False if the memory could not be read.
    bool guarded_scan(const uint8_t *image, uint32_t from, uint32_t to, uint32_t limit, Checker::Pattern *pats, size_t n, const uint64_t *bitmap)
    {
        __try
        {
            for (uint32_t at = from; at < to && at + 1 < limit; ++at)
            {
                const uint32_t key = image[at] | (static_cast<uint32_t>(image[at + 1]) << 8);
                if ((bitmap[key >> 6] & (1ull << (key & 63))) == 0)
                    continue;
                for (size_t k = 0; k < n; ++k)
                {
                    Checker::Pattern &p = pats[k];
                    if (p.bytes[0] != image[at] || p.bytes[1] != image[at + 1] || at + p.size > limit || std::memcmp(image + at, p.bytes, p.size) != 0)
                        continue;
                    if (p.hits++ == 0)
                        p.first = at;
                }
            }
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    struct Img
    {
        const Image &m;
        bool read(uint64_t rva, void *out, size_t n) const
        {
            return m.p != nullptr && rva <= m.size && n <= m.size - rva && guarded_copy(m.p + rva, out, n);
        }
        template <class T>
        bool get(uint64_t rva, T *v) const { return read(rva, v, sizeof(T)); }
        bool same(uint64_t rva, const uint8_t *bytes, size_t n) const
        {
            uint8_t buf[64];
            return n > 0 && n <= sizeof(buf) && read(rva, buf, n) && std::memcmp(buf, bytes, n) == 0;
        }
        bool hash(uint64_t from, uint64_t to, uint64_t *h) const
        {
            return m.p != nullptr && from < to && to <= m.size && guarded_fnv(m.p + from, static_cast<size_t>(to - from), h);
        }
    };

    struct Layout
    {
        bool ok = false;
        std::vector<Checker::Span> code, data;
        uint32_t pdata = 0, pdata_count = 0, imports = 0;
    };

    Layout layout_of(const Img &im)
    {
        Layout l;
        uint32_t nt = 0, sig = 0;
        uint16_t sections = 0, opt_size = 0, magic = 0;
        if (!im.get(0x3C, &nt) || !im.get(nt, &sig) || sig != 0x4550 || !im.get(nt + 6, &sections) || !im.get(nt + 20, &opt_size) || !im.get(nt + 24, &magic) || magic != 0x20B)
            return l;
        const uint32_t opt = nt + 24;
        uint32_t dir[2] = {};
        if (im.read(opt + 112 + 8 * IMAGE_DIRECTORY_ENTRY_EXCEPTION, dir, sizeof(dir)))
        {
            l.pdata = dir[0];
            l.pdata_count = dir[1] / 12;
        }
        if (im.read(opt + 112 + 8 * IMAGE_DIRECTORY_ENTRY_IMPORT, dir, sizeof(dir)))
            l.imports = dir[0];
        for (uint32_t i = 0; i < sections; ++i)
        {
            uint32_t s[10] = {};
            if (!im.read(opt + opt_size + 40ull * i, s, 40))
                return l;
            const uint32_t vsize = s[2], va = s[3], raw = s[4], flags = s[9];
            // Code: the bytes the file has. Data: the whole section, also the part the loader fills with zeros (where most objects live).
            const uint32_t code_size = raw != 0 ? std::min(vsize, raw) : 0;
            const uint64_t data_size = std::min<uint64_t>(std::max(vsize, raw), im.m.size - std::min<uint64_t>(va, im.m.size));
            if ((flags & IMAGE_SCN_MEM_EXECUTE) && code_size != 0 && va + static_cast<uint64_t>(code_size) <= im.m.size)
                l.code.push_back({va, va + code_size});
            else if (!(flags & IMAGE_SCN_MEM_EXECUTE) && (flags & IMAGE_SCN_MEM_READ) && (flags & IMAGE_SCN_CNT_INITIALIZED_DATA) && data_size != 0)
                l.data.push_back({va, static_cast<uint32_t>(va + data_size)});
        }
        l.ok = !l.code.empty();
        return l;
    }

    bool in(const std::vector<Checker::Span> &spans, uint64_t rva, uint64_t n)
    {
        for (const Checker::Span &s : spans)
            if (rva >= s.from && rva + n <= s.to)
                return true;
        return false;
    }

    // The .pdata entry that starts exactly at rva: its end.
    bool function_at(const Img &im, const Layout &l, uint32_t rva, uint32_t *end)
    {
        uint32_t lo = 0, hi = l.pdata_count;
        while (lo < hi)
        {
            const uint32_t mid = lo + (hi - lo) / 2;
            uint32_t e[2] = {};
            if (!im.read(l.pdata + 12ull * mid, e, sizeof(e)))
                return false;
            if (e[0] == rva)
            {
                *end = e[1];
                return e[1] > e[0];
            }
            if (e[0] < rva)
                lo = mid + 1;
            else
                hi = mid;
        }
        return false;
    }

    bool imports_xinput_get_state(const Img &im, const Layout &l)
    {
        if (l.imports == 0)
            return false;
        for (uint32_t d = l.imports;; d += 20)
        {
            uint32_t desc[5] = {};
            char name[16] = {};
            if (!im.read(d, desc, sizeof(desc)) || desc[3] == 0)
                return false;
            if (!im.read(desc[3], name, sizeof(name) - 1) || _strnicmp(name, "xinput", 6) != 0 || desc[0] == 0)
                continue;
            for (uint32_t t = desc[0];; t += 8)
            {
                uint64_t thunk = 0;
                char fn[16] = {};
                if (!im.get(t, &thunk) || thunk == 0)
                    break;
                if ((thunk >> 63) == 0 && im.read(static_cast<uint32_t>(thunk) + 2, fn, 15) && std::strcmp(fn, "XInputGetState") == 0)
                    return true;
            }
        }
    }

    // The 22 checks of a table: crew 0..3, pit menu 4..10, saved setups 11..14, read-only 15..21.
    constexpr int kChecks = 22;
    template <class A>
    auto &check_of(A &a, int i)
    {
        return i < 4 ? a.crew_checks[i] : i < 11 ? a.tyre_checks[i - 4] : i < 15 ? a.saved_checks[i - 11] : a.probe_checks[i - 15];
    }
    constexpr int kRanges = 7;

    struct Loc
    {
        bool ok = false;
        int64_t d = 0;
    };

    struct Base
    {
        const Addresses *a = nullptr;
        Loc loc[kChecks];
        bool range_same[kRanges] = {};
        int score = 0;
        bool same_layout = false;        // every check and code hash in place: the data was very likely left where it was too
    };

    const Checker::Pattern *pattern_for(const std::vector<Checker::Pattern> &pats, const Check &c)
    {
        for (const Checker::Pattern &p : pats)
            if (p.size == c.size && std::memcmp(p.bytes, c.bytes, c.size) == 0)
                return &p;
        return nullptr;
    }

    void locate(const Img &im, Base *b, const std::vector<Checker::Pattern> *scan)
    {
        const Addresses &a = *b->a;
        for (int i = 0; i < kChecks; ++i)
        {
            const Check &c = check_of(a, i);
            Loc &l = b->loc[i];
            l = Loc{};
            if (c.size == 0)
                continue;
            if (im.same(c.rva, c.bytes, c.size))
                l = {true, 0};
            else if (scan != nullptr && c.size >= 16)
                if (const Checker::Pattern *p = pattern_for(*scan, c); p != nullptr && p->hits == 1)
                    l = {true, static_cast<int64_t>(p->first) - static_cast<int64_t>(c.rva)};
        }
        // Not found alone (too short, or more than once): try where the others moved to. A short one only next to one that was found.
        Loc found[kChecks];
        std::copy(std::begin(b->loc), std::end(b->loc), std::begin(found));
        for (int i = 0; i < kChecks; ++i)
        {
            const Check &c = check_of(a, i);
            if (found[i].ok || c.size == 0)
                continue;
            int matches = 0;
            int64_t at = 0;
            std::vector<int64_t> tried;
            for (int j = 0; j < kChecks; ++j)
            {
                const int64_t d = found[j].d;
                const int64_t dist = static_cast<int64_t>(check_of(a, j).rva) - static_cast<int64_t>(c.rva);
                if (!found[j].ok || d == 0 || std::find(tried.begin(), tried.end(), d) != tried.end() || (c.size < 16 && (dist > 0x1000 || dist < -0x1000)))
                    continue;
                tried.push_back(d);
                if (im.same(static_cast<uint64_t>(c.rva + d), c.bytes, c.size))
                {
                    ++matches;
                    at = d;
                }
            }
            if (matches == 1)
                b->loc[i] = {true, at};
        }
        b->score = 0;
        bool all = true;
        for (const Loc &l : b->loc)
        {
            b->score += l.ok && l.d == 0;
            all = all && l.ok && l.d == 0;
        }
        for (int r = 0; r < kRanges; ++r)
        {
            uint64_t h = 0;
            b->range_same[r] = im.hash(a.button_code[r].from, a.button_code[r].to, &h) && h == a.button_code[r].hash;
            b->score += b->range_same[r];
            all = all && b->range_same[r];
        }
        b->same_layout = all;
    }

    // One feature against one known build.
    struct Eval
    {
        const Img &im;
        const Layout &l;
        const Base &b;
        Addresses out;
        bool moved = false;
        char why[200] = "";

        Eval(const Img &i, const Layout &lay, const Base &base) : im(i), l(lay), b(base), out(*base.a) {}

        bool fail(const char *fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            std::vsnprintf(why, sizeof(why), fmt, args);
            va_end(args);
            return false;
        }

        bool checks(int from, int to)
        {
            for (int i = from; i < to; ++i)
            {
                const Check &c = check_of(*b.a, i);
                if (!b.loc[i].ok)
                    return fail("the code at 0x%X (%s) is not in this game version, or not just once", c.rva, b.a->build);
                moved = moved || b.loc[i].d != 0;
                check_of(out, i).rva = static_cast<uint32_t>(c.rva + b.loc[i].d);
            }
            return true;
        }

        // A function or code address of the table that is one of the checks: it moved with it.
        uint32_t moved_field(uint32_t field, int from, int to) const
        {
            for (int i = from; i < to; ++i)
                if (check_of(*b.a, i).rva == field && b.loc[i].ok)
                    return static_cast<uint32_t>(field + b.loc[i].d);
            return field;
        }

        bool range(int r, int64_t *d)
        {
            const Range &want = b.a->button_code[r];
            *d = 0;
            if (b.range_same[r])
                return true;
            int matches = 0;
            std::vector<int64_t> tried;
            for (const Loc &l2 : b.loc)
            {
                uint64_t h = 0;
                if (!l2.ok || l2.d == 0 || std::find(tried.begin(), tried.end(), l2.d) != tried.end())
                    continue;
                tried.push_back(l2.d);
                if (im.hash(want.from + l2.d, want.to + l2.d, &h) && h == want.hash)
                {
                    ++matches;
                    *d = l2.d;
                }
            }
            if (matches != 1)
                return fail("the code 0x%X..0x%X of %s is not byte-identical in this game version", want.from, want.to, b.a->build);
            moved = true;
            out.button_code[r].from = static_cast<uint32_t>(want.from + *d);
            out.button_code[r].to = static_cast<uint32_t>(want.to + *d);
            return true;
        }

        bool fn(uint32_t rva, uint64_t want, const char *what)
        {
            uint32_t end = 0;
            uint64_t h = 0;
            if (want == 0)
                return fail("%s has no code hash of the %s, so it can't vouch for it", b.a->build, what);
            if (!function_at(im, l, rva, &end))
                return fail("no function starts at 0x%X (the %s)", rva, what);
            if (!im.hash(rva, end, &h) || h != want)
                return fail("the %s (0x%X) is not byte-identical to %s", what, rva, b.a->build);
            return true;
        }

        // The pointer the game calls the hooked function through.
        bool slot(uint32_t *slot_out, uint32_t slot, uint32_t fn_rva, const char *what)
        {
            const uint64_t want = im.m.ptr_base + fn_rva;
            uint64_t v = 0;
            if (im.get(slot, &v) && v == want)
            {
                *slot_out = slot;
                return true;
            }
            int hits = 0;
            for (const Checker::Span &s : l.data)
                for (uint64_t at = (s.from + 7) & ~7ull; at + 8 <= s.to && hits < 2; at += 8)
                    if (im.get(at, &v) && v == want)
                    {
                        ++hits;
                        *slot_out = static_cast<uint32_t>(at);
                    }
            if (hits != 1)
                return fail("the game's pointer to the %s was %s", what, hits == 0 ? "not found" : "found more than once");
            moved = true;
            return true;
        }

        // "lea rax, [object]" at rva: the object.
        bool lea(uint32_t rva, uint32_t *object)
        {
            int32_t disp = 0;
            uint8_t op[3] = {};
            if (!im.read(rva, op, 3) || op[0] != 0x48 || op[1] != 0x8D || op[2] != 0x05 || !im.get(rva + 3, &disp))
                return fail("no lea at 0x%X", rva);
            const int64_t at = static_cast<int64_t>(rva) + 7 + disp;
            if (at <= 0 || !in(l.data, static_cast<uint64_t>(at), 8))
                return fail("the lea at 0x%X does not point into the game's data", rva);
            *object = static_cast<uint32_t>(at);
            return true;
        }
    };

    bool crew(Eval &e)
    {
        const Addresses &a = *e.b.a;
        int64_t d = 0;
        if (!e.checks(0, 4) || !e.range(0, &d))
            return false;
        e.out.crew_fn = e.moved_field(a.crew_fn, 0, 4);
        e.out.drivers_fn = e.moved_field(a.drivers_fn, 0, 4);
        return e.fn(e.out.crew_fn, a.fn.crew, "crew's function") && e.fn(e.out.drivers_fn, a.fn.drivers, "drivers function") &&
               e.slot(&e.out.crew_slot, a.crew_slot, e.out.crew_fn, "crew's function");
    }

    bool pit_button(Eval &e)
    {
        if (!crew(e))
            return false;
        int64_t d4 = 0;
        for (int r = 1; r < kRanges; ++r)
        {
            int64_t d = 0;
            if (!e.range(r, &d))
                return false;
            if (r == 4)
                d4 = d;
        }
        // Byte-identical code that moved by d still reaches its data rip-relative, so the session object moved by d too.
        e.out.game_mode = static_cast<uint32_t>(e.b.a->game_mode + d4);
        return true;
    }

    bool tyre_set(Eval &e)
    {
        const Addresses &a = *e.b.a;
        if (!e.checks(4, 11))
            return false;
        Addresses &o = e.out;
        o.update_fn = e.moved_field(a.update_fn, 4, 11);
        o.step_fn = e.moved_field(a.step_fn, 4, 11);
        o.fuel_step_fn = e.moved_field(a.fuel_step_fn, 4, 11);
        o.mask_fn = e.moved_field(a.mask_fn, 4, 11);
        o.drivers_fn = e.moved_field(a.drivers_fn, 4, 11);
        o.strategy_fn = e.moved_field(a.strategy_fn, 4, 11);
        o.entry_fn = e.moved_field(a.entry_fn, 4, 11);
        return e.fn(o.update_fn, a.fn.update, "pit menu's update") && e.fn(o.step_fn, a.fn.step, "tyre step function") &&
               e.fn(o.fuel_step_fn, a.fn.fuel_step, "fuel step function") && e.fn(o.mask_fn, a.fn.mask, "tyre mask function") &&
               e.fn(o.drivers_fn, a.fn.drivers, "drivers function") && e.fn(o.strategy_fn, a.fn.strategy, "strategy function") &&
               e.fn(o.entry_fn, a.fn.entry, "pit entry function") && e.slot(&o.update_slot, a.update_slot, o.update_fn, "pit menu's update");
    }

    bool saved_setups(Eval &e)
    {
        const Addresses &a = *e.b.a;
        if (!tyre_set(e) || !e.checks(11, 15))
            return false;
        Addresses &o = e.out;
        o.profiles_fn = e.moved_field(a.profiles_fn, 11, 15);
        o.remove_fn = e.moved_field(a.remove_fn, 11, 15);
        o.save_fn = e.moved_field(a.save_fn, 11, 15);
        o.pass_on_fn = e.moved_field(a.pass_on_fn, 11, 15);
        // saved_list is in the bytes of the remove and save checks (the count at +0x48), so it is confirmed with them.
        return e.fn(o.profiles_fn, a.fn.profiles, "profiles function") && e.fn(o.remove_fn, a.fn.remove, "remove-setup function") &&
               e.fn(o.save_fn, a.fn.save, "save-setup function") && e.fn(o.pass_on_fn, a.fn.pass_on, "setup pass-on function");
    }

    bool game_reads(Eval &e)
    {
        const Addresses &a = *e.b.a;
        if (!e.checks(15, 22))
            return false;
        Addresses &o = e.out;
        o.env_lea = e.moved_field(a.env_lea, 15, 22);
        o.drivers_lea = e.moved_field(a.drivers_lea, 15, 22);
        o.strategies_lea = e.moved_field(a.strategies_lea, 15, 22);
        // car_model and car_fuel are struct offsets: checked on live data (fuel 0 to the tank, build_guard::live).
        return e.lea(o.env_lea, &o.env) && e.lea(o.drivers_lea, &o.drivers) && e.lea(o.strategies_lea, &o.strategies);
    }

    bool tyre_names(Eval &e)
    {
        if (!e.b.same_layout)
            return e.fail("the game's code moved or changed, so the tyre name pointers can't be trusted");
        if (!in(e.l.data, e.b.a->family_ptr, 8) || !in(e.l.data, e.b.a->table_ptr, 8))
            return e.fail("the tyre name pointers are not in the game's data");
        return true;   // the names themselves are checked on live data (they must match the compounds of the car)
    }

    constexpr Feature kOrder[] = {Feature::crew, Feature::pit_button, Feature::other_crews, Feature::tyre_set, Feature::saved_setups,
        Feature::game_reads, Feature::tyre_names};

    bool run_feature(Feature f, Eval &e)
    {
        switch (f)
        {
        case Feature::crew:
        case Feature::other_crews: return crew(e);
        case Feature::pit_button: return pit_button(e);
        case Feature::tyre_set: return tyre_set(e);
        case Feature::saved_setups: return saved_setups(e);
        case Feature::game_reads: return game_reads(e);
        case Feature::tyre_names: return tyre_names(e);
        default: return false;
        }
    }

    bool hooks(Feature f)
    {
        return f == Feature::crew || f == Feature::other_crews || f == Feature::pit_button || f == Feature::tyre_set || f == Feature::saved_setups;
    }

    void apply(Feature f, const Addresses &o, Addresses *t)
    {
        switch (f)
        {
        case Feature::pit_button:
            std::copy(std::begin(o.button_code), std::end(o.button_code), std::begin(t->button_code));
            t->game_mode = o.game_mode;
            [[fallthrough]];
        case Feature::crew:
        case Feature::other_crews:
            t->crew_slot = o.crew_slot;
            t->crew_fn = o.crew_fn;
            t->drivers_fn = o.drivers_fn;
            t->button_code[0] = o.button_code[0];
            std::copy(std::begin(o.crew_checks), std::end(o.crew_checks), std::begin(t->crew_checks));
            break;
        case Feature::saved_setups:
            t->profiles_fn = o.profiles_fn;
            t->remove_fn = o.remove_fn;
            t->save_fn = o.save_fn;
            t->pass_on_fn = o.pass_on_fn;
            t->saved_list = o.saved_list;
            std::copy(std::begin(o.saved_checks), std::end(o.saved_checks), std::begin(t->saved_checks));
            [[fallthrough]];
        case Feature::tyre_set:
            t->update_slot = o.update_slot;
            t->update_fn = o.update_fn;
            t->step_fn = o.step_fn;
            t->mask_fn = o.mask_fn;
            t->fuel_step_fn = o.fuel_step_fn;
            t->strategy_fn = o.strategy_fn;
            t->entry_fn = o.entry_fn;
            t->drivers_fn = o.drivers_fn;
            std::copy(std::begin(o.tyre_checks), std::end(o.tyre_checks), std::begin(t->tyre_checks));
            break;
        case Feature::game_reads:
            t->env = o.env;
            t->drivers = o.drivers;
            t->strategies = o.strategies;
            t->env_lea = o.env_lea;
            t->drivers_lea = o.drivers_lea;
            t->strategies_lea = o.strategies_lea;
            std::copy(std::begin(o.probe_checks), std::end(o.probe_checks), std::begin(t->probe_checks));
            t->car_model = o.car_model;
            t->car_fuel = o.car_fuel;
            t->weather = o.weather;
            break;
        case Feature::tyre_names:
            t->family_ptr = o.family_ptr;
            t->table_ptr = o.table_ptr;
            break;
        default:
            break;
        }
    }

    // A feature that failed: its checks emptied too, so the byte check before every hook fails as well (belt and braces).
    void empty(Feature f, Addresses *t)
    {
        if (f == Feature::crew)
            for (Check &c : t->crew_checks)
                c.size = 0;
        if (f == Feature::tyre_set)
            for (Check &c : t->tyre_checks)
                c.size = 0;
        if (f == Feature::saved_setups)
            for (Check &c : t->saved_checks)
                c.size = 0;
        if (f == Feature::game_reads)
            for (Check &c : t->probe_checks)
                c.size = 0;
        if (f == Feature::pit_button)
            for (Range &r : t->button_code)
                r.to = 0;
        if (f == Feature::tyre_names)
            t->family_ptr = t->table_ptr = 0;
    }
}

void Checker::start(const Image &image, const Addresses *const *bases, size_t n)
{
    m_result = Result{};
    m_image = image;
    m_bases.clear();
    m_patterns.clear();
    m_code.clear();
    m_data.clear();
    m_span = m_at = 0;
    for (size_t i = 0; i < n; ++i)
        if (bases[i] != nullptr && bases[i]->known())
            m_bases.push_back(bases[i]);
    const Img im{m_image};
    const Layout l = layout_of(im);
    m_code = l.code;
    m_data = l.data;
    evaluate(false);
    if (m_bases.empty() || !l.ok)
        return;
    bool all = true;
    for (Feature f : kOrder)
        all = all && m_result.f[static_cast<int>(f)].pass;
    if (all)
        return;
    // Look for the checks that were not in place, each 24-byte one in the whole code, in pieces (step).
    for (const Addresses *a : m_bases)
        for (int i = 0; i < kChecks; ++i)
        {
            const Check &c = check_of(*a, i);
            if (c.size >= 16 && !im.same(c.rva, c.bytes, c.size) && pattern_for(m_patterns, c) == nullptr)
                m_patterns.push_back({c.bytes, c.size, 0, 0});
        }
    if (!m_patterns.empty())
        m_result.done = false;
}

bool Checker::step(size_t budget)
{
    if (m_result.done)
        return true;
    static_assert(sizeof(uint64_t) == 8);
    std::vector<uint64_t> bitmap(1024, 0);
    for (const Pattern &p : m_patterns)
    {
        const uint32_t key = p.bytes[0] | (static_cast<uint32_t>(p.bytes[1]) << 8);
        bitmap[key >> 6] |= 1ull << (key & 63);
    }
    while (budget > 0 && m_span < m_code.size())
    {
        const Span &s = m_code[m_span];
        const uint32_t from = s.from + static_cast<uint32_t>(m_at);
        const uint32_t to = static_cast<uint32_t>(std::min<uint64_t>(s.to, static_cast<uint64_t>(from) + budget));
        if (!guarded_scan(m_image.p, from, to, s.to, m_patterns.data(), m_patterns.size(), bitmap.data()))
            for (Pattern &p : m_patterns)
                p.hits = 2;                   // part of the code could not be read: nothing counts as found once
        budget -= std::min<size_t>(budget, to - from);
        m_at += to - from;
        if (to >= s.to)
        {
            ++m_span;
            m_at = 0;
        }
    }
    if (m_span >= m_code.size())
        evaluate(true);
    return m_result.done;
}

void Checker::evaluate(bool scanned)
{
    const Img im{m_image};
    const Layout l = layout_of(im);
    Result &r = m_result;
    r = Result{};
    r.done = true;
    r.scanned = scanned;
    if (m_bases.empty() || !l.ok)
    {
        for (FeatureResult &f : r.f)
            std::snprintf(f.why, sizeof(f.why), "%s", m_bases.empty() ? "no known game build to compare with" : "the game's file layout could not be read");
        return;
    }
    std::vector<Base> bases(m_bases.size());
    for (size_t i = 0; i < bases.size(); ++i)
    {
        bases[i].a = m_bases[i];
        locate(im, &bases[i], scanned ? &m_patterns : nullptr);
    }
    // Nearest first; with the same score the newer build (later in the list).
    std::vector<size_t> order(bases.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = order.size() - 1 - i;
    std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return bases[x].score > bases[y].score; });
    r.nearest = bases[order[0]].a;
    r.table = *r.nearest;
    for (int i = 0; i < kChecks; ++i)
    {
        r.located[i] = bases[order[0]].loc[i].ok;
        r.delta[i] = bases[order[0]].loc[i].d;
        r.found_by_search += r.located[i] && r.delta[i] != 0;
    }

    for (Feature f : kOrder)
    {
        FeatureResult &out = r.f[static_cast<int>(f)];
        for (size_t k = 0; k < order.size(); ++k)
        {
            Eval e(im, l, bases[order[k]]);
            const bool ok = run_feature(f, e);
            if (!ok && k == 0)
            {
                out.base = e.b.a;
                std::snprintf(out.why, sizeof(out.why), "%s", e.why);
            }
            if (!ok)
                continue;
            // The crew and the pit menu both call the drivers function: they must agree on where it is.
            const FeatureResult &c = r.f[static_cast<int>(Feature::crew)];
            if ((f == Feature::tyre_set || f == Feature::saved_setups) && c.pass && r.table.drivers_fn != e.out.drivers_fn)
            {
                out.base = e.b.a;
                std::snprintf(out.why, sizeof(out.why), "the crew and the pit menu checks found the drivers function in two places");
                break;
            }
            out.pass = true;
            out.moved = e.moved;
            out.base = e.b.a;
            if (hooks(f))
                std::snprintf(out.why, sizeof(out.why), "hooked code byte-identical to %s%s", e.b.a->build, e.moved ? ", found moved by its bytes" : "");
            else
                std::snprintf(out.why, sizeof(out.why), "same code as %s%s", e.b.a->build, e.moved ? ", found moved by its bytes" : ", same place");
            apply(f, e.out, &r.table);
            ++r.passed;
            break;
        }
    }
    for (Feature f : kOrder)
        if (!r.f[static_cast<int>(f)].pass)
            empty(f, &r.table);

    // Not game code: DirectInput's own vtables and the game's XInput import (found by name, as in a known build).
    FeatureResult &in_hooks = r.f[static_cast<int>(Feature::input_hooks)];
    in_hooks.pass = true;
    std::snprintf(in_hooks.why, sizeof(in_hooks.why), "not game code (DirectInput%s)", imports_xinput_get_state(im, l) ? " and the game's XInput import" : " only, no XInput import");
    ++r.passed;
    std::snprintf(r.f[static_cast<int>(Feature::memory_hunt)].why, sizeof(r.f[0].why), "only on known game versions");
}

Image pitmod::self_check::running_game()
{
    Image i;
    const auto *base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
    uint32_t nt = 0, size = 0;
    if (base == nullptr || !guarded_copy(base + 0x3C, &nt, 4) || !guarded_copy(base + nt + 24 + 56, &size, 4))
        return i;
    i.p = base;
    i.size = size;
    i.ptr_base = reinterpret_cast<uint64_t>(base);
    return i;
}
